/*
 * Notas áudio: gravações do microfone na pasta "notas-audio" do cartão
 * (WAV IMA ADPCM, 16 kHz, 8 KB por segundo).
 *
 * Lista: o primeiro item grava uma nota nova (G também); Enter ouve;
 * Fn+Backspace apaga (confirmar com S); ` volta.
 * A gravar: qualquer tecla termina. Enquanto grava não há voz nem bips
 * (o microfone e o altifalante partilham um pino).
 * A ouvir: Espaço pausa, / e , avançam e recuam 5 s, p posição, ` pára.
 */
#include "apps.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "audio.h"
#include "board.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "player.h"
#include "recorder.h"
#include "sdcard.h"
#include "tts.h"
#include "ui.h"

#define VOICE_DIR SD_MOUNT "/notas-audio"
#define MAX_REC 200

typedef struct {
	char file[24];
	int num;
	uint32_t ms;
} rec_t;

static rec_t *s_rec;
static int s_n;

static int cmp_desc(const void *a, const void *b)
{
	return ((const rec_t *)b)->num - ((const rec_t *)a)->num;
}

static void load_list(void)
{
	if (!s_rec)
		s_rec = calloc(MAX_REC, sizeof(rec_t));
	s_n = 0;
	if (!s_rec)
		return;
	mkdir(VOICE_DIR, 0775);
	DIR *d = opendir(VOICE_DIR);
	if (!d)
		return;
	struct dirent *e;
	while ((e = readdir(d)) && s_n < MAX_REC) {
		int num;
		if (sscanf(e->d_name, "gravacao-%d.wav", &num) != 1)
			continue;
		rec_t *r = &s_rec[s_n];
		snprintf(r->file, sizeof(r->file), "%.23s", e->d_name);
		r->num = num;
		char path[64];
		struct stat st;
		snprintf(path, sizeof(path), "%s/%s", VOICE_DIR, r->file);
		/* 60 bytes de cabeçalho e blocos de 256 bytes com 505 amostras */
		r->ms = stat(path, &st) == 0 && st.st_size > 60
			? (uint32_t)((uint64_t)(st.st_size - 60) / 256 * 505 * 1000 / REC_RATE) : 0;
		s_n++;
	}
	closedir(d);
	qsort(s_rec, (size_t)s_n, sizeof(rec_t), cmp_desc);
}

static void secs_words(uint32_t ms, char *out, size_t cap)
{
	uint32_t s = (ms + 500) / 1000, m = s / 60;
	s %= 60;
	if (m)
		snprintf(out, cap, "%lu %s e %lu %s", (unsigned long)m, m == 1 ? "minuto" : "minutos",
		         (unsigned long)s, s == 1 ? "segundo" : "segundos");
	else
		snprintf(out, cap, "%lu %s", (unsigned long)s, s == 1 ? "segundo" : "segundos");
}

/* ---------------- gravar ---------------- */

static bool card_has_room(void)
{
	uint64_t total = 0, free_b = 0;
	if (esp_vfs_fat_info(SD_MOUNT, &total, &free_b) != ESP_OK)
		return true;
	return free_b > 1024 * 1024;
}

/* Devolve o número da gravação nova (0 se não gravou). */
static int record(void)
{
	if (!card_has_room()) {
		tts_say("O cartão está cheio.", true);
		return 0;
	}
	int num = 1;
	for (int i = 0; i < s_n; i++)
		if (s_rec[i].num >= num) num = s_rec[i].num + 1;
	char path[64];
	snprintf(path, sizeof(path), "%s/gravacao-%03d.wav", VOICE_DIR, num);

	ui_set_title("Gravar");
	ui_clear();
	ui_wrapped("Grave depois do sinal. Qualquer tecla termina.", 0);
	tts_say("Grave depois do sinal. Qualquer tecla termina.", true);
	for (int i = 0; i < 400 && !tts_idle(); i++)
		vTaskDelay(pdMS_TO_TICKS(20));
	key_event_t k;
	while (ui_get_key(&k, 0)) { } /* teclas carregadas durante o aviso */
	audio_beep(880, 150);
	vTaskDelay(pdMS_TO_TICKS(250));
	if (!rec_start(path)) {
		tts_say("Não foi possível gravar.", true);
		return 0;
	}
	ui_clear();
	TickType_t shown = 0;
	for (;;) {
		if (ui_get_key(&k, pdMS_TO_TICKS(100)) && k.code != KEY_MODS)
			break;
		if (!rec_running())
			break; /* erro de escrita */
		if (xTaskGetTickCount() - shown >= pdMS_TO_TICKS(250)) {
			shown = xTaskGetTickCount();
			uint32_t s = rec_ms() / 1000;
			char t[48], bar[24];
			int lv = rec_level() * 20 / 60; /* 60% já é forte */
			if (lv > 20) lv = 20;
			memset(bar, '#', (size_t)lv);
			memset(bar + lv, '.', (size_t)(20 - lv));
			bar[20] = 0;
			snprintf(t, sizeof(t), "A gravar %lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
			ui_row(0, t, true);
			ui_row(2, bar, false);
			ui_set_where("A gravar, %lu segundos.", (unsigned long)s);
		}
	}
	uint32_t ms = rec_stop();
	audio_beep(660, 80);
	audio_beep(990, 120);
	if (ms < 500) {
		unlink(path);
		tts_say(ms ? "Gravação muito curta: não ficou guardada." : "Erro ao gravar no cartão.", true);
		return 0;
	}
	char w[48];
	secs_words(ms, w, sizeof(w));
	tts_sayf(true, "Gravado: gravação %d, %s.", num, w);
	return num;
}

/* ---------------- ouvir ---------------- */

static const char *HELP_PLAY =
	"A ouvir. Espaço: pausa ou continuar. Barra e vírgula: avançar e recuar 5 segundos. "
	"P: posição. Acento grave: parar.";

static bool listen_inner(const rec_t *r)
{
	char path[64];
	snprintf(path, sizeof(path), "%s/%s", VOICE_DIR, r->file);
	char *one = path;
	if (!player_play(&one, 1, 0, 0)) {
		tts_say("Não foi possível ouvir esta gravação.", true);
		return true;
	}
	char t[32];
	snprintf(t, sizeof(t), "Gravação %d", r->num);
	ui_set_title(t);
	ui_clear();
	ui_wrapped(t, 0);
	uint32_t seen = player_changes();
	for (;;) {
		key_event_t k;
		bool got = ui_get_key(&k, pdMS_TO_TICKS(250));
		pl_info_t in;
		player_info(&in);
		if (player_changes() != seen) {
			seen = player_changes();
			if (in.state == PL_STOPPED) {
				tts_say("Fim da gravação.", true);
				return true;
			}
		}
		char line[40];
		snprintf(line, sizeof(line), "%s %lu:%02lu / %lu:%02lu", in.state == PL_PAUSED ? "||" : ">",
		         (unsigned long)(in.pos_ms / 60000), (unsigned long)(in.pos_ms / 1000 % 60),
		         (unsigned long)(in.dur_ms / 60000), (unsigned long)(in.dur_ms / 1000 % 60));
		ui_row(ui_rows() - 1, line, false);
		if (!got)
			continue;
		uint16_t c = k.base;
		if (k.code == KEY_G0 && !(k.mods & MOD_OPT)) {
			c = ' ';
		} else {
			ui_result_t g = ui_key(&k, HELP_PLAY, true);
			if (g == UI_HOME) {
				player_stop();
				return false;
			}
			if (g != UI_NONE || (k.mods & (MOD_CTRL | MOD_ALT)))
				continue;
		}
		if (c == ' ' || c == KEY_ENTER) {
			bool was = player_state() == PL_PLAYING;
			player_toggle();
			tts_say(was ? "Pausa." : "A ouvir.", true);
		} else if (c == '/' || c == ',') {
			player_seek(c == '/' ? 5000 : -5000);
		} else if (c == 'p') {
			char a[40], b[40];
			secs_words(in.pos_ms, a, sizeof(a));
			secs_words(in.dur_ms, b, sizeof(b));
			tts_sayf(true, "%s de %s.", a, b);
		} else if (c == '`' || c == KEY_BACKSPACE || c == 's') {
			player_stop();
			tts_say("Parado.", true);
			return true;
		}
	}
}

/* A lista de uma só gravação não deve repetir, mesmo que a Música esteja
 * em "repetir tudo": guarda-se o modo e repõe-se no fim. */
static bool listen(const rec_t *r)
{
	pl_repeat_t old = player_get_repeat();
	player_set_repeat(PL_REPEAT_NONE);
	bool go_on = listen_inner(r);
	player_set_repeat(old);
	return go_on;
}

/* ---------------- lista ---------------- */

static const char *HELP =
	"Notas áudio. Ponto e vírgula e ponto: anterior e seguinte. "
	"O primeiro item grava uma nota nova; G também. Enter: ouvir. Fn e apagar: apagar. "
	"As gravações ficam na pasta notas-audio do cartão. Acento grave: voltar.";

static void label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	if (i == 0) {
		snprintf(b, cap, "Nova gravação");
		return;
	}
	char w[40];
	secs_words(s_rec[i - 1].ms, w, sizeof(w));
	snprintf(b, cap, "Gravação %d, %s", s_rec[i - 1].num, w);
}

static list_key_t list_key(ui_list_t *l, int sel, const key_event_t *k)
{
	int *act = l->ctx;
	if (k->mods & (MOD_OPT | MOD_CTRL | MOD_ALT))
		return LIST_IGNORED;
	if (k->base == 'g' && !(k->mods & MOD_FN)) {
		*act = 0;
		return LIST_SELECT;
	}
	if (k->code == KEY_DEL && sel > 0) {
		char q[64];
		snprintf(q, sizeof(q), "Apagar a gravação %d?", s_rec[sel - 1].num);
		if (ui_confirm(q)) {
			char path[64];
			snprintf(path, sizeof(path), "%s/%s", VOICE_DIR, s_rec[sel - 1].file);
			tts_say(unlink(path) == 0 ? "Gravação apagada." : "Não foi possível apagar.", true);
			*act = -2;
			return LIST_SELECT;
		}
		return LIST_REDRAW;
	}
	return LIST_IGNORED;
}

void app_voice_notes(void)
{
	if (player_state() != PL_STOPPED) {
		player_stop();
		tts_say("Música parada.", true);
	}
	int sel = 0;
	for (;;) {
		if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
			ui_set_title("Notas áudio");
			ui_message("Cartão microSD não encontrado: as gravações ficam no cartão.", true);
			vTaskDelay(pdMS_TO_TICKS(2500));
			break;
		}
		load_list();
		if (!s_rec) {
			ui_message("Memória insuficiente.", true);
			break;
		}
		int act = -1;
		ui_list_t l = {
			.title = "Notas áudio", .help = HELP, .count = s_n + 1, .label = label,
			.on_key = list_key, .ctx = &act, .say_title = true,
		};
		if (sel > s_n) sel = s_n;
		sel = ui_list_run(&l, sel);
		if (sel < 0)
			break;
		if (act == -2) {
			if (sel > s_n - 1) sel = s_n - 1;
			if (sel < 0) sel = 0;
			continue;
		}
		if (act == 0)
			sel = 0;
		if (sel == 0) {
			if (record() > 0)
				sel = 1; /* a nova fica no topo */
		} else if (!listen(&s_rec[sel - 1])) {
			break;
		}
		if (ui_take_home_request())
			break;
	}
	free(s_rec);
	s_rec = NULL;
	s_n = 0;
}
