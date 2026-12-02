/*
 * Música: MP3 (e WAV) da pasta "musica" do cartão, com subpastas (álbuns).
 *
 * Lista:
 *   ; e .          anterior / seguinte (Fn: de 10 em 10); letra salta
 *   Enter          pasta: abrir; música: tocar a pasta a partir dela
 *   ` Backspace    pasta de cima (na pasta principal: sair)
 * A tocar:
 *   Espaço, Enter  pausa / continuar          G0 também
 *   . e ;          faixa seguinte / anterior
 *   / e ,          avançar / recuar 10 s (Fn: 1 minuto)
 *   Fn+; e Fn+.    música mais alta / mais baixa (em relação à voz)
 *   p              posição       i  faixa, título e artista
 *   a              aleatório     r  repetir (não, tudo, faixa)
 *   s              parar         ` Backspace  voltar à lista (continua a tocar)
 * Em qualquer aplicação: Opt+P pausa, Opt+vírgula e Opt+barra mudam de faixa.
 */
#include "apps.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "audio.h"
#include "board.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "player.h"
#include "sdcard.h"
#include "tts.h"
#include "ui.h"

#define MUSIC_DIR SD_MOUNT "/musica"
#define MAX_ENTRIES 400

typedef struct {
	char **name;
	bool *dir;
	int count;
	char path[200];
	int special; /* 1 = primeiro item é "A tocar" ou "Continuar" */
	char special_label[128];
	char last[200];
	uint32_t last_ms;
} folder_t;

static bool is_audio(const char *n)
{
	const char *d = strrchr(n, '.');
	return d && (!strcasecmp(d, ".mp3") || !strcasecmp(d, ".wav"));
}

static void folder_free(folder_t *f)
{
	for (int i = 0; i < f->count; i++)
		free(f->name[i]);
	free(f->name);
	free(f->dir);
	f->name = NULL;
	f->dir = NULL;
	f->count = 0;
}


typedef struct {
	char *name;
	bool dir;
} ent_t;

static int cmp_ent(const void *a, const void *b)
{
	const ent_t *x = a, *y = b;
	if (x->dir != y->dir)
		return x->dir ? -1 : 1; /* pastas primeiro */
	return strcasecmp(x->name, y->name);
}

static void folder_load(folder_t *f)
{
	folder_free(f);
	DIR *d = opendir(f->path);
	if (!d)
		return;
	ent_t *e = NULL;
	int n = 0;
	struct dirent *de;
	while ((de = readdir(d)) != NULL && n < MAX_ENTRIES) {
		if (de->d_name[0] == '.')
			continue;
		bool dir = de->d_type == DT_DIR;
		if (!dir && !is_audio(de->d_name))
			continue;
		ent_t *ne = realloc(e, (size_t)(n + 1) * sizeof(ent_t));
		if (!ne)
			break;
		e = ne;
		if (!(e[n].name = strdup(de->d_name)))
			break;
		e[n].dir = dir;
		n++;
	}
	closedir(d);
	if (n > 1)
		qsort(e, (size_t)n, sizeof(ent_t), cmp_ent);
	f->name = malloc((size_t)(n ? n : 1) * sizeof(char *));
	f->dir = malloc((size_t)(n ? n : 1) * sizeof(bool));
	if (!f->name || !f->dir) {
		for (int i = 0; i < n; i++) free(e[i].name);
		free(e);
		free(f->name);
		free(f->dir);
		f->name = NULL;
		f->dir = NULL;
		return;
	}
	for (int i = 0; i < n; i++) {
		f->name[i] = e[i].name;
		f->dir[i] = e[i].dir;
	}
	f->count = n;
	free(e);
}

static void spoken(const char *name, char *out, size_t cap)
{
	snprintf(out, cap, "%s", name);
	char *dot = strrchr(out, '.');
	if (dot && dot != out) *dot = 0;
	for (char *c = out; *c; c++)
		if (*c == '_') *c = ' ';
}

/* "1 minuto e 20 segundos" */
static void time_words(uint32_t ms, char *out, size_t cap)
{
	uint32_t s = ms / 1000, h = s / 3600, m = s / 60 % 60;
	s %= 60;
	if (h)
		snprintf(out, cap, "%lu %s e %lu %s", (unsigned long)h, h == 1 ? "hora" : "horas",
		         (unsigned long)m, m == 1 ? "minuto" : "minutos");
	else if (m)
		snprintf(out, cap, "%lu %s e %lu %s", (unsigned long)m, m == 1 ? "minuto" : "minutos",
		         (unsigned long)s, s == 1 ? "segundo" : "segundos");
	else
		snprintf(out, cap, "%lu %s", (unsigned long)s, s == 1 ? "segundo" : "segundos");
}

static void time_short(uint32_t ms, char *out, size_t cap)
{
	uint32_t s = ms / 1000;
	if (s >= 3600)
		snprintf(out, cap, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
	else
		snprintf(out, cap, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void track_name(const pl_info_t *in, char *out, size_t cap)
{
	if (in->title[0]) {
		snprintf(out, cap, "%s", in->title);
	} else {
		const char *b = strrchr(in->path, '/');
		spoken(b ? b + 1 : in->path, out, cap);
	}
}

/* ---------------- a tocar ---------------- */

static const char *HELP_PLAY =
	"A tocar. Espaço: pausa ou continuar. Ponto e ponto e vírgula: faixa seguinte e anterior. "
	"Barra e vírgula: avançar e recuar 10 segundos; com Fn, um minuto. "
	"Fn ponto e vírgula e Fn ponto: música mais alta e mais baixa. "
	"P: posição. I: informação. A: aleatório. R: repetir. S: parar. "
	"Acento grave: voltar à lista, a música continua.";

static void save_level(void)
{
	nvs_handle_t h;
	if (nvs_open("musica", NVS_READWRITE, &h) == ESP_OK) {
		nvs_set_u8(h, "nivel", (uint8_t)audio_music_get_level());
		nvs_commit(h);
		nvs_close(h);
	}
}

static void draw_play(const pl_info_t *in, bool full)
{
	char t[128], a[40], b[40];
	if (full) {
		ui_clear();
		track_name(in, t, sizeof(t));
		int r = ui_wrapped(t, 0);
		if (in->artist[0] && r < ui_rows() - 2)
			r += ui_wrapped(in->artist, r);
	}
	time_short(in->pos_ms, a, sizeof(a));
	time_short(in->dur_ms, b, sizeof(b));
	snprintf(t, sizeof(t), "%s %s / %s  %d/%d%s%s", in->state == PL_PAUSED ? "||" : ">", a, b,
	         in->index + 1, in->count, player_get_shuffle() ? " ALEAT" : "",
	         player_get_repeat() == PL_REPEAT_ONE ? " REP1" : player_get_repeat() == PL_REPEAT_ALL ? " REP" : "");
	ui_row(ui_rows() - 1, t, false);
	ui_set_where("%s de %s, faixa %d de %d.", a, b, in->index + 1, in->count);
}

static void announce(const pl_info_t *in, bool interrupt)
{
	char t[128];
	track_name(in, t, sizeof(t));
	if (in->artist[0])
		tts_sayf(interrupt, "%s, %s.", t, in->artist);
	else
		tts_sayf(interrupt, "%s.", t);
}

/* Devolve false se o utilizador pediu o ecrã inicial. */
static bool now_playing(void)
{
	pl_info_t in;
	uint32_t seen = player_changes();
	ui_set_title("A tocar");
	for (int i = 0; i < 30 && player_state() != PL_STOPPED; i++) {
		player_info(&in);
		if (in.path[0]) break;
		vTaskDelay(pdMS_TO_TICKS(20)); /* a faixa ainda está a abrir */
	}
	player_info(&in);
	if (in.state == PL_STOPPED) {
		const char *e = player_take_error();
		tts_sayf(true, e ? "Não foi possível tocar %s." : "Nada a tocar.", e ? e : "");
		return true;
	}
	draw_play(&in, true);
	announce(&in, true);
	TickType_t last = xTaskGetTickCount();
	for (;;) {
		key_event_t k;
		bool got = ui_get_key(&k, pdMS_TO_TICKS(250));
		if (player_changes() != seen) {
			seen = player_changes();
			player_info(&in);
			if (in.state == PL_STOPPED) {
				const char *e = player_take_error();
				tts_say(e ? "Não foi possível tocar esta música." : "Fim da lista.", true);
				return true;
			}
			draw_play(&in, true);
			announce(&in, true);
		}
		if (!got) {
			if (xTaskGetTickCount() - last >= pdMS_TO_TICKS(500)) {
				last = xTaskGetTickCount();
				player_info(&in);
				draw_play(&in, false);
			}
			continue;
		}
		uint16_t c = k.base;
		bool fn = k.mods & MOD_FN;
		if (k.code == KEY_G0 && !(k.mods & MOD_OPT)) {
			c = ' ';
		} else {
			ui_result_t g = ui_key(&k, HELP_PLAY, true);
			if (g == UI_HOME)
				return false;
			if (g == UI_REDRAW) {
				player_info(&in);
				draw_play(&in, true);
				continue;
			}
			if (g == UI_HANDLED || (k.mods & (MOD_CTRL | MOD_ALT)))
				continue;
		}
		if (c == ' ' || c == KEY_ENTER) {
			bool was = player_state() == PL_PLAYING;
			player_toggle();
			tts_say(was ? "Pausa." : "A tocar.", true);
		} else if (c == '.' && !fn) {
			player_next();
		} else if (c == ';' && !fn) {
			player_prev();
		} else if (c == '/' || c == ',') {
			int32_t d = (fn ? 60000 : 10000) * (c == '/' ? 1 : -1);
			player_seek(d);
			tts_say(c == '/' ? (fn ? "Mais um minuto." : "Mais 10 segundos.")
			                 : (fn ? "Menos um minuto." : "Menos 10 segundos."), true);
		} else if ((c == ';' || c == '.') && fn) {
			audio_music_level(audio_music_get_level() + (c == ';' ? 10 : -10));
			save_level();
			tts_sayf(true, "Música a %d por cento da voz.", audio_music_get_level());
		} else if (c == 'p') {
			char a[48], b[48];
			player_info(&in);
			time_words(in.pos_ms, a, sizeof(a));
			if (in.dur_ms) {
				time_words(in.dur_ms, b, sizeof(b));
				tts_sayf(true, "%s de %s.", a, b);
			} else {
				tts_sayf(true, "%s.", a);
			}
		} else if (c == 'i') {
			player_info(&in);
			tts_sayf(true, "Faixa %d de %d.", in.index + 1, in.count);
			announce(&in, false);
		} else if (c == 'a') {
			player_set_shuffle(!player_get_shuffle());
			tts_say(player_get_shuffle() ? "Aleatório." : "Por ordem.", true);
		} else if (c == 'r') {
			pl_repeat_t r = (pl_repeat_t)((player_get_repeat() + 1) % 3);
			player_set_repeat(r);
			tts_say(r == PL_REPEAT_NONE ? "Sem repetir." : r == PL_REPEAT_ALL ? "Repetir tudo." : "Repetir esta faixa.", true);
		} else if (c == 's') {
			player_stop();
			tts_say("Parado.", true);
			return true;
		} else if (c == '`' || c == KEY_BACKSPACE) {
			return true;
		} else {
			continue;
		}
		player_info(&in);
		draw_play(&in, false);
	}
}

/* ---------------- lista ---------------- */

static const char *HELP_LIST =
	"Música. Ponto e vírgula e ponto: anterior e seguinte. Uma letra salta pela inicial. "
	"Enter: abrir a pasta ou tocar a partir dessa música. "
	"Acento grave: pasta de cima ou sair. Na pasta musica do cartão.";

static void label(const ui_list_t *l, int i, char *buf, size_t cap)
{
	const folder_t *f = l->ctx;
	if (f->special) {
		if (i == 0) {
			snprintf(buf, cap, "%s", f->special_label);
			return;
		}
		i--;
	}
	char n[128];
	spoken(f->name[i], n, sizeof(n));
	if (f->dir[i])
		snprintf(buf, cap, "Pasta %s", n);
	else
		snprintf(buf, cap, "%s", n);
}

/* Lista de caminhos completos das músicas da pasta (sem as subpastas). */
static char **files_of(const folder_t *f, int *count, int want, int *index)
{
	char **p = malloc((size_t)(f->count ? f->count : 1) * sizeof(char *));
	int n = 0;
	*index = 0;
	if (!p)
		return NULL;
	for (int i = 0; i < f->count; i++) {
		if (f->dir[i])
			continue;
		if (i == want)
			*index = n;
		size_t len = strlen(f->path) + strlen(f->name[i]) + 2;
		if (!(p[n] = malloc(len)))
			break;
		snprintf(p[n], len, "%s/%s", f->path, f->name[i]);
		n++;
	}
	*count = n;
	return p;
}

static void free_paths(char **p, int n)
{
	for (int i = 0; i < n; i++) free(p[i]);
	free(p);
}

static void set_special(folder_t *f)
{
	f->special = 0;
	if (player_state() != PL_STOPPED) {
		pl_info_t in;
		char t[100];
		player_info(&in);
		track_name(&in, t, sizeof(t));
		snprintf(f->special_label, sizeof(f->special_label), "A tocar: %s", t);
		f->special = 1;
		return;
	}
	struct stat st;
	if (player_last(f->last, sizeof(f->last), &f->last_ms) && stat(f->last, &st) == 0) {
		char t[100];
		const char *b = strrchr(f->last, '/');
		spoken(b ? b + 1 : f->last, t, sizeof(t));
		snprintf(f->special_label, sizeof(f->special_label), "Continuar: %s", t);
		f->special = 1;
	}
}

/* Recomeça onde ficou: a pasta da última música, a partir dela. */
static bool resume_last(folder_t *f)
{
	folder_t tmp = { 0 };
	snprintf(tmp.path, sizeof(tmp.path), "%s", f->last);
	char *slash = strrchr(tmp.path, '/');
	if (!slash)
		return false;
	*slash = 0;
	folder_load(&tmp);
	int want = -1;
	for (int i = 0; i < tmp.count; i++)
		if (!tmp.dir[i] && !strcmp(tmp.name[i], slash + 1))
			want = i;
	bool ok = false;
	if (want >= 0) {
		int n, idx;
		char **p = files_of(&tmp, &n, want, &idx);
		if (p) {
			ok = player_play(p, n, idx, f->last_ms);
			free_paths(p, n);
		}
	}
	folder_free(&tmp);
	return ok;
}

void app_music(void)
{
	{
		nvs_handle_t h;
		uint8_t lv;
		if (nvs_open("musica", NVS_READONLY, &h) == ESP_OK) {
			if (nvs_get_u8(h, "nivel", &lv) == ESP_OK)
				audio_music_level(lv);
			nvs_close(h);
		}
	}
	if (!sdcard_mounted())
		sdcard_mount();
	if (!sdcard_mounted()) {
		ui_message("Cartão microSD não encontrado.", true);
		vTaskDelay(pdMS_TO_TICKS(2500));
		return;
	}
	mkdir(MUSIC_DIR, 0777);
	folder_t *f = calloc(1, sizeof(folder_t));
	if (!f)
		return;
	snprintf(f->path, sizeof(f->path), "%s", MUSIC_DIR);
	int sel = 0;
	for (;;) {
		folder_load(f);
		bool root = !strcmp(f->path, MUSIC_DIR);
		if (root)
			set_special(f);
		else
			f->special = 0;
		int total = f->count + f->special;
		if (total == 0) {
			ui_set_title("Música");
			ui_message("Não há músicas. Envie ficheiros MP3 para a pasta musica do cartão, "
			           "pelos Ficheiros, com a partilha por Wi-Fi, ou no computador. Acento grave para voltar.", true);
			key_event_t k;
			for (;;) {
				if (!ui_get_key(&k, portMAX_DELAY))
					continue;
				ui_result_t g = ui_key(&k, "Acento grave para voltar.", true);
				if (g == UI_HOME || (g == UI_NONE && (k.base == '`' || k.base == KEY_BACKSPACE)))
					break;
			}
			break;
		}
		const char *slash = strrchr(f->path, '/');
		ui_list_t l = {
			.title = root ? "Música" : slash + 1, .help = HELP_LIST, .count = total,
			.label = label, .ctx = f, .count_one = "item", .count_many = "itens",
		};
		if (sel >= total) sel = total - 1;
		sel = ui_list_run(&l, sel);
		if (sel == UI_GO_HOME)
			break;
		if (sel < 0) {
			if (root)
				break;
			/* pasta de cima, com a pasta de onde se veio escolhida */
			char from[128];
			snprintf(from, sizeof(from), "%s", slash + 1);
			*strrchr(f->path, '/') = 0;
			folder_load(f);
			sel = 0;
			for (int i = 0; i < f->count; i++)
				if (f->dir[i] && !strcmp(f->name[i], from))
					sel = i;
			if (!strcmp(f->path, MUSIC_DIR)) {
				set_special(f);
				sel += f->special;
			}
			continue;
		}
		if (f->special && sel == 0) {
			if (player_state() == PL_STOPPED && !resume_last(f)) {
				tts_say("Não foi possível continuar.", true);
				continue;
			}
			if (!now_playing())
				break;
			continue;
		}
		int i = sel - f->special;
		if (f->dir[i]) {
			size_t n = strlen(f->path);
			snprintf(f->path + n, sizeof(f->path) - n, "/%s", f->name[i]);
			sel = 0;
			continue;
		}
		int n, idx;
		char **p = files_of(f, &n, i, &idx);
		bool ok = p && player_play(p, n, idx, 0);
		if (p)
			free_paths(p, n);
		if (!ok) {
			tts_say("Não foi possível tocar.", true);
			continue;
		}
		if (!now_playing())
			break;
	}
	folder_free(f);
	free(f);
}
