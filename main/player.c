/* Leitor de música em fundo (player.h). */
#include "player.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "audio.h"
#include "audiosrc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

static const char *TAG = "musica";

#define CHUNK 576
#define STACK 4096 /* usa uns 2 KB (medido: sobram 3 KB de 5) */

static SemaphoreHandle_t s_mx;
static TaskHandle_t s_task;
static char **s_list;
static int s_count, s_index;
static volatile pl_state_t s_state;
static atomic_uint s_changes;
static bool s_shuffle;
/* 0: música; 1: efeito de um jogo, toca uma vez; 2: som de fundo de um
 * jogo, em ciclo. Os efeitos não mexem no "onde ia" da Música. */
static volatile int s_fx;
static pl_repeat_t s_repeat;
/* pedidos à tarefa */
static volatile bool s_req_stop, s_req_pause;
static volatile int s_req_goto = -1;      /* índice a tocar */
static volatile bool s_req_seek;
static volatile uint32_t s_req_seek_ms;
static volatile int32_t s_req_seek_rel;
static volatile bool s_seek_rel;
static volatile uint32_t s_start_ms;
/* informação para a interface */
static pl_info_t s_info;
static const char *s_err;
static char s_errbuf[96];

static void lock(void) { xSemaphoreTake(s_mx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mx); }

static void save_last(const char *path, uint32_t ms)
{
	if (s_fx)
		return;
	nvs_handle_t h;
	if (nvs_open("musica", NVS_READWRITE, &h) == ESP_OK) {
		nvs_set_str(h, "path", path);
		nvs_set_u32(h, "pos", ms);
		nvs_commit(h);
		nvs_close(h);
	}
}

bool player_last(char *path, int cap, uint32_t *pos_ms)
{
	nvs_handle_t h;
	bool ok = false;
	if (nvs_open("musica", NVS_READONLY, &h) == ESP_OK) {
		size_t n = (size_t)cap;
		ok = nvs_get_str(h, "path", path, &n) == ESP_OK;
		if (nvs_get_u32(h, "pos", pos_ms) != ESP_OK)
			*pos_ms = 0;
		nvs_close(h);
	}
	return ok;
}

static void free_list(void)
{
	for (int i = 0; i < s_count; i++)
		free(s_list[i]);
	free(s_list);
	s_list = NULL;
	s_count = 0;
}

/* Índice seguinte conforme o modo; -1 no fim da lista. */
static int next_index(int cur, bool user)
{
	if (s_fx == 1)
		return -1;
	if (s_fx == 2)
		return cur;
	if (s_repeat == PL_REPEAT_ONE && !user)
		return cur;
	if (s_shuffle && s_count > 1) {
		int n;
		do n = (int)(esp_random() % (uint32_t)s_count); while (n == cur);
		return n;
	}
	if (cur + 1 < s_count)
		return cur + 1;
	return (s_repeat != PL_REPEAT_NONE || user) ? 0 : -1;
}

static void task(void *arg)
{
	(void)arg;
	asrc_t *src = calloc(1, sizeof(asrc_t));
	int16_t *in = malloc(CHUNK * sizeof(int16_t));
	/* o buffer da reamostragem tem o tamanho que cada faixa precisa (de 8 kHz
	 * para 22 kHz é o triplo; os sons dos jogos, já a 22 kHz, só CHUNK) */
	int16_t *out = NULL;
	size_t out_cap = 0;
	resampler_t rs;
	int failures = 0;
	bool open = false, enabled = false;
	uint32_t saved_at = 0;
	if (!src || !in) {
		ESP_LOGE(TAG, "sem memória para tocar");
		goto done;
	}
	for (;;) {
		if (s_req_stop)
			break;
		/* mudar de faixa */
		if (s_req_goto >= 0 || !open) {
			int idx = s_req_goto >= 0 ? s_req_goto : s_index;
			s_req_goto = -1;
			if (open) {
				asrc_close(src);
				open = false;
			}
			lock();
			s_index = idx;
			const char *path = s_list[idx];
			unlock();
			if (!asrc_open(src, path)) {
				ESP_LOGW(TAG, "não abre: %s (heap livre %u B, maior bloco %u B)", path,
				         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
				         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
				lock();
				snprintf(s_errbuf, sizeof(s_errbuf), "%s", strrchr(path, '/') ? strrchr(path, '/') + 1 : path);
				s_err = s_errbuf;
				unlock();
				if (++failures >= s_count)
					break;
				int n = next_index(idx, true);
				if (n < 0)
					break;
				s_req_goto = n;
				continue;
			}
			failures = 0;
			open = true;
			size_t need = (size_t)CHUNK * ((AUDIO_RATE + src->rate - 1) / (src->rate ? src->rate : 1)) + 8;
			if (need > out_cap) {
				free(out);
				out = malloc(need * sizeof(int16_t));
				out_cap = out ? need : 0;
				if (!out) {
					ESP_LOGE(TAG, "sem memória para tocar");
					break;
				}
			}
			rs_init(&rs, src->rate, AUDIO_RATE);
			if (s_start_ms) {
				asrc_seek_ms(src, s_start_ms);
				s_start_ms = 0;
			}
			lock();
			s_info.index = idx;
			s_info.count = s_count;
			s_info.dur_ms = src->dur_ms;
			snprintf(s_info.title, sizeof(s_info.title), "%s", src->title);
			snprintf(s_info.artist, sizeof(s_info.artist), "%s", src->artist);
			snprintf(s_info.path, sizeof(s_info.path), "%s", path);
			unlock();
			atomic_fetch_add(&s_changes, 1);
			ESP_LOGI(TAG, "a tocar %s (%u Hz, %u ms), heap livre %u B", path, (unsigned)src->rate,
			         (unsigned)src->dur_ms, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
		}
		if (s_req_seek) {
			uint32_t pos = asrc_pos_ms(src), to;
			if (s_seek_rel) {
				int64_t t = (int64_t)pos + s_req_seek_rel;
				to = t < 0 ? 0 : (uint32_t)t;
			} else {
				to = s_req_seek_ms;
			}
			s_req_seek = false;
			if (src->dur_ms && to >= src->dur_ms) {
				/* passou do fim: faixa seguinte */
				int n = next_index(s_index, true);
				if (n < 0) break;
				s_req_goto = n;
				continue;
			}
			asrc_seek_ms(src, to);
			rs_init(&rs, src->rate, AUDIO_RATE);
			if (enabled) {
				audio_music_enable(false); /* deita fora o que estava na fila */
				enabled = false;
			}
		}
		if (s_req_pause) {
			if (enabled) {
				audio_music_enable(false);
				enabled = false;
			}
			if (s_state != PL_PAUSED) {
				s_state = PL_PAUSED;
				save_last(s_info.path, asrc_pos_ms(src));
			}
			ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
			continue;
		}
		if (!enabled) {
			if (!audio_music_enable(true)) {
				ESP_LOGE(TAG, "sem memória para a fila do som");
				break;
			}
			enabled = true;
			s_state = PL_PLAYING;
		}
		size_t n = asrc_read(src, in, CHUNK);
		if (n == 0) {
			/* fim da faixa */
			int nx = next_index(s_index, false);
			if (nx < 0) {
				save_last(s_info.path, 0);
				break;
			}
			if (nx == s_index && asrc_seek_ms(src, 0)) {
				/* a mesma faixa outra vez (som de fundo em ciclo): volta ao
				 * princípio sem fechar, para não reservar tudo de novo numa
				 * memória entretanto partida */
				rs_init(&rs, src->rate, AUDIO_RATE);
				continue;
			}
			s_req_goto = nx;
			continue;
		}
		size_t m = rs_process(&rs, in, n, out, out_cap);
		size_t w = 0;
		while (w < m && !s_req_stop && !s_req_pause && s_req_goto < 0 && !s_req_seek)
			w += audio_music_write(out + w, m - w, 50);
		uint32_t pos = asrc_pos_ms(src);
		lock();
		s_info.pos_ms = pos;
		unlock();
		if (pos - saved_at > 30000 || pos < saved_at) {
			save_last(s_info.path, pos);
			saved_at = pos;
		}
	}
	if (open)
		save_last(s_info.path, s_req_stop ? asrc_pos_ms(src) : 0);
done:
	if (enabled)
		audio_music_enable(false);
	/* fecha (ou, se nada abriu, liberta o que asrc_reserve_mp3 reservou) */
	asrc_close(src);
	free(src);
	free(in);
	free(out);
	ESP_LOGI(TAG, "parado; pilha: sobraram %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));
	lock();
	s_state = PL_STOPPED;
	s_info.state = PL_STOPPED;
	s_task = NULL;
	unlock();
	atomic_fetch_add(&s_changes, 1);
	vTaskDelete(NULL);
}

static void wake(void)
{
	if (s_task)
		xTaskNotifyGive(s_task);
}

static void wait_stopped(void)
{
	for (int i = 0; i < 100 && s_task; i++)
		vTaskDelay(pdMS_TO_TICKS(20));
}

static bool play_list(char *const *paths, int count, int index, uint32_t start_ms, int fx);

bool player_play(char *const *paths, int count, int index, uint32_t start_ms)
{
	return play_list(paths, count, index, start_ms, 0);
}

bool player_play_effect(const char *path, bool loop)
{
	char *p = (char *)path;
	return play_list(&p, 1, 0, 0, loop ? 2 : 1);
}

bool player_is_effect(void)
{
	return s_fx != 0 && s_state != PL_STOPPED;
}

static bool play_list(char *const *paths, int count, int index, uint32_t start_ms, int fx)
{
	if (!s_mx)
		s_mx = xSemaphoreCreateMutex();
	player_stop();
	s_fx = fx;
	if (count <= 0 || index < 0 || index >= count)
		return false;
	char **l = calloc((size_t)count, sizeof(char *));
	if (!l)
		return false;
	for (int i = 0; i < count; i++) {
		if (!(l[i] = strdup(paths[i]))) {
			for (int k = 0; k < i; k++) free(l[k]);
			free(l);
			return false;
		}
	}
	lock();
	free_list();
	s_list = l;
	s_count = count;
	s_index = index;
	memset(&s_info, 0, sizeof(s_info));
	s_err = NULL;
	unlock();
	s_req_stop = s_req_pause = s_req_seek = false;
	s_req_goto = -1;
	s_start_ms = start_ms;
	s_state = PL_PLAYING;
	/* o MP3 precisa de 16 KB seguidos: reservam-se antes da pilha da tarefa */
	{
		size_t L = strlen(l[index]);
		if (L > 4 && !strcasecmp(l[index] + L - 4, ".mp3"))
			asrc_reserve_mp3();
	}
	/* núcleo 0 (a voz está no 1), acima da interface */
	if (xTaskCreatePinnedToCore(task, "musica", STACK, NULL, 6, &s_task, 0) != pdPASS) {
		s_state = PL_STOPPED;
		s_task = NULL;
		return false;
	}
	return true;
}

void player_stop(void)
{
	if (!s_task)
		return;
	s_req_stop = true;
	wake();
	wait_stopped();
}

void player_pause(void)
{
	if (s_task) {
		s_req_pause = true;
		wake();
		for (int i = 0; i < 25 && s_state != PL_PAUSED && s_task; i++)
			vTaskDelay(pdMS_TO_TICKS(10));
	}
}

void player_resume(void)
{
	if (s_task) {
		s_req_pause = false;
		wake();
	}
}

void player_toggle(void)
{
	if (s_state == PL_PAUSED)
		player_resume();
	else if (s_state == PL_PLAYING)
		player_pause();
}

void player_next(void)
{
	if (!s_task)
		return;
	int n = next_index(s_index, true);
	if (n >= 0) {
		s_req_goto = n;
		s_req_pause = false;
		wake();
	}
}

void player_prev(void)
{
	if (!s_task)
		return;
	if (s_info.pos_ms > 3000 || s_count <= 1) {
		player_seek_to(0);
		return;
	}
	s_req_goto = s_index > 0 ? s_index - 1 : s_count - 1;
	s_req_pause = false;
	wake();
}

void player_seek(int32_t delta_ms)
{
	if (!s_task)
		return;
	s_req_seek_rel = delta_ms;
	s_seek_rel = true;
	s_req_seek = true;
	wake();
}

void player_seek_to(uint32_t ms)
{
	if (!s_task)
		return;
	s_req_seek_ms = ms;
	s_seek_rel = false;
	s_req_seek = true;
	wake();
}

pl_state_t player_state(void)
{
	return s_task ? s_state : PL_STOPPED;
}

void player_info(pl_info_t *i)
{
	if (!s_mx) {
		memset(i, 0, sizeof(*i));
		return;
	}
	lock();
	*i = s_info;
	i->state = player_state();
	unlock();
}

uint32_t player_changes(void)
{
	return atomic_load(&s_changes);
}

const char *player_take_error(void)
{
	if (!s_mx)
		return NULL;
	lock();
	const char *e = s_err;
	s_err = NULL;
	unlock();
	return e;
}

void player_set_shuffle(bool on) { s_shuffle = on; }
bool player_get_shuffle(void) { return s_shuffle; }
void player_set_repeat(pl_repeat_t r) { s_repeat = r; }
pl_repeat_t player_get_repeat(void) { return s_repeat; }
