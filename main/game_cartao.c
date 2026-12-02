/*
 * Aventuras do cartão: a interface do motor de jogos (motor.c), igual à da
 * Festa de Vale de Cegonhas, mas sem desenhos: o ecrã mostra o texto.
 *
 *   Enter ou seta direita (Fn+/)   menu das acções
 *   no menu: setas cima/baixo escolhem, Enter ou seta direita confirma,
 *            seta esquerda ou ` volta
 *   fora do menu: setas cima/baixo (; .) passam o texto no ecrã
 *   Tab ajuda       ` guardar e sair (continua depois)
 *
 * O jogo grava-se no cartão depois de cada acção, em
 * /sd/jogos/.gravados/<caminho do jogo>.sav.
 *
 * Pacotes: se o jogo tem imagens (PNG, png.c), o ecrã mostra a imagem da
 * sala em cima (240x64) e o texto por baixo, como na Vale de Cegonhas; o
 * menu ganha "Descrever a imagem". Os sons em ficheiro (WAV ou MP3) tocam no
 * leitor de música (player_play_effect): os efeitos uma vez, o som de fundo
 * em ciclo.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "advsnd.h"
#include "board.h"
#include "display.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "games.h"
#include "motor.h"
#include "player.h"
#include "png.h"
#include "esp_log.h"
#include "sfx.h"
#include "tts.h"
#include "ui.h"

#define TEXT_CAP 3000
#define SAVE_DIR SD_MOUNT "/jogos/.gravados"

static motor_t *s_m;
static char *s_text;
static size_t s_len;
static int s_scroll;
static bool s_first;
static char s_save[200];
static bool s_images;        /* o jogo tem imagens: área de 64 pontos em cima */
static char s_amb[200];      /* som de fundo em ficheiro que está a tocar */
static char s_bad_img[200];  /* imagem que já se disse que não abre */
static const char *TAG = "jogo";

#define IMG_H 64
#define TEXT_Y (s_images ? UI_TOP + IMG_H + 2 : UI_TOP)

/* A imagem que está no ecrã, guardada com 16 cores (2 pontos por byte):
 * depois de cada acção a imagem volta a desenhar-se, e assim não se
 * descomprime outra vez o PNG. A cópia (7,5 KB) reserva-se ao abrir o jogo,
 * antes da música de fundo, que gasta uns 42 KB enquanto toca. */
#define CACHE_ROWS 8 /* reservada aos bocados de 8 linhas (960 bytes), para não
                      * partir os blocos grandes de que o MP3 precisa */
#define CACHE_PARTS (IMG_H / CACHE_ROWS)
static uint8_t *s_cparts[CACHE_PARTS];
static bool s_cache;         /* a cópia está reservada */
static uint16_t s_cpal[16];
static int s_cpn, s_cw, s_ch;
static bool s_cok;           /* a cópia está completa e serve */
static char s_cpath[200];    /* de que imagem é a cópia */

/* ---------------- texto e voz ---------------- */

static void say(void *ctx, const char *t)
{
	(void)ctx;
	size_t n = strlen(t);
	if (s_len + n + 2 < TEXT_CAP) {
		if (s_len)
			s_text[s_len++] = ' ';
		memcpy(s_text + s_len, t, n + 1);
		s_len += n;
	}
	tts_say(t, s_first);
	s_first = false;
}

static void sound(void *ctx, const char *name)
{
	(void)ctx;
	if (strchr(name, '/')) {
		/* ficheiro do jogo: o efeito substitui o som de fundo, que volta
		 * depois (ambient_tick) */
		s_amb[0] = 0;
		if (!player_play_effect(name, false))
			ESP_LOGW(TAG, "som não toca: %s", name);
	} else {
		advsnd_play(name);
	}
}

/* Som de fundo: os nomes do aparelho tocam de vez em quando (ambient_tick);
 * um ficheiro toca em ciclo enquanto se estiver na sala. */
static void ambient_update(bool tick)
{
	char a[200];
	bool has = motor_ambient(s_m, a, sizeof(a));
	bool file = has && strchr(a, '/');
	if (file) {
		if (strcmp(a, s_amb) && player_state() == PL_STOPPED) {
			if (player_play_effect(a, true))
				snprintf(s_amb, sizeof(s_amb), "%s", a);
		} else if (strcmp(a, s_amb) && s_amb[0]) {
			player_stop(); /* outra sala, outro som de fundo */
			s_amb[0] = 0;
			if (player_play_effect(a, true))
				snprintf(s_amb, sizeof(s_amb), "%s", a);
		}
		return;
	}
	if (s_amb[0]) {
		player_stop();
		s_amb[0] = 0;
	}
	if (tick && has && tts_idle() && sfx_idle() && player_state() == PL_STOPPED)
		advsnd_ambient(a);
}

static const motor_io_t IO = { say, sound, NULL };

static void begin(void)
{
	s_len = 0;
	s_text[0] = 0;
	s_first = true;
	s_scroll = 0;
}

/* ---------------- ecrã ---------------- */

static int wrap(const char *t, int cols, const char **starts, int max)
{
	int n = 0;
	while (*t && n < max) {
		while (*t == ' ') t++;
		if (!*t) break;
		starts[n++] = t;
		const char *p = t, *last_space = NULL;
		int c = 0;
		while (*p && c < cols) {
			if (*p == ' ') last_space = p;
			p++;
			while ((*p & 0xC0) == 0x80) p++;
			c++;
		}
		if (*p && *p != ' ' && last_space)
			p = last_space;
		t = p;
	}
	return n;
}

static int text_rows(void)
{
	int r = (135 - TEXT_Y) / (16 * display_get_scale());
	return r > 0 ? r : 1;
}

typedef struct {
	int x0, y0, *ow, *oh;
} imgctx_t;

static bool img_row(void *ctx, int y, const uint16_t *px, int w)
{
	imgctx_t *c = ctx;
	if (y == 0) {
		c->x0 = (240 - *c->ow) / 2;
		c->y0 = UI_TOP + (IMG_H - *c->oh) / 2;
		s_cpn = 0;
		s_cw = w;
		s_ch = *c->oh;
	}
	display_rgb565_row(c->x0, c->y0 + y, w, px);
	/* guarda a linha na cópia, enquanto houver só 16 cores */
	if (s_cache && s_cok && y < IMG_H && w <= 240) {
		uint8_t *row = s_cparts[y / CACHE_ROWS] + (size_t)(y % CACHE_ROWS) * (240 / 2);
		for (int x = 0; x < w && s_cok; x++) {
			int i = 0;
			while (i < s_cpn && s_cpal[i] != px[x])
				i++;
			if (i == s_cpn) {
				if (s_cpn == 16) {
					s_cok = false; /* mais de 16 cores: sem cópia */
					break;
				}
				s_cpal[s_cpn++] = px[x];
			}
			if (x & 1)
				row[x >> 1] = (uint8_t)((row[x >> 1] & 0xF0) | i);
			else
				row[x >> 1] = (uint8_t)(i << 4);
		}
	}
	return true;
}

/* desenha a cópia guardada; false se não houver cópia desta imagem */
static bool draw_cached(const char *path)
{
	if (!s_cache || !s_cok || strcmp(path, s_cpath))
		return false;
	uint16_t line[240];
	int x0 = (240 - s_cw) / 2, y0 = UI_TOP + (IMG_H - s_ch) / 2;
	for (int y = 0; y < s_ch; y++) {
		const uint8_t *row = s_cparts[y / CACHE_ROWS] + (size_t)(y % CACHE_ROWS) * (240 / 2);
		for (int x = 0; x < s_cw; x++)
			line[x] = s_cpal[(x & 1) ? (row[x >> 1] & 0x0F) : (row[x >> 1] >> 4)];
		display_rgb565_row(x0, y0 + y, s_cw, line);
	}
	return true;
}

static int decode_image(const char *path)
{
	int ow = 0, oh = 0;
	imgctx_t c = { 0, 0, &ow, &oh };
	s_cok = s_cache;
	s_cpath[0] = 0;
	int r = png_decode(path, 240, IMG_H, img_row, &c, &ow, &oh);
	if (r == PNG_OK && s_cok)
		snprintf(s_cpath, sizeof(s_cpath), "%s", path);
	else
		s_cok = false;
	return r;
}

static void draw_image(void)
{
	if (!s_images)
		return;
	display_fill(0, UI_TOP, 240, IMG_H + 2, COL_BG);
	char path[200];
	if (!motor_image(s_m, path, sizeof(path)))
		return;
	if (draw_cached(path))
		return;
	int r = decode_image(path);
	if (r == PNG_ERR_MEMORY && player_state() != PL_STOPPED) {
		/* a música de fundo ocupa a memória: pára-se, desenha-se a imagem,
		 * e a música recomeça logo a seguir (ambient_update) */
		ESP_LOGI(TAG, "sem memória para a imagem com música: pára a música e tenta outra vez");
		player_stop();
		s_amb[0] = 0;
		display_fill(0, UI_TOP, 240, IMG_H + 2, COL_BG);
		r = decode_image(path);
	}
#ifdef CSDA_QEMU
	ESP_LOGI(TAG, "imagem %s: %d (heap livre %u B, maior bloco %u B)", path, r,
	         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
	         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
#endif
	if (r != PNG_OK && strcmp(path, s_bad_img)) {
		/* diz uma vez por imagem, para o autor saber */
		snprintf(s_bad_img, sizeof(s_bad_img), "%s", path);
		const char *b = strrchr(path, '/');
		char t[300];
		snprintf(t, sizeof(t), "A imagem %s não aparece: %s.", b ? b + 1 : path, png_error_text(r));
		ESP_LOGW(TAG, "%s (heap livre %u B, maior bloco %u B)", t,
		         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
		         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
		tts_say(t, false);
	}
}

static void draw_text(void)
{
	int scale = display_get_scale(), cols = 240 / (8 * scale), rows = text_rows();
	const char **st = malloc(300 * sizeof(char *));
	if (!st)
		return;
	int n = wrap(s_text, cols, st, 300);
	if (s_scroll > n - rows) s_scroll = n - rows;
	if (s_scroll < 0) s_scroll = 0;
	char line[128];
	for (int r = 0; r < rows; r++) {
		int i = s_scroll + r;
		line[0] = 0;
		if (i < n) {
			const char *e = i + 1 < n ? st[i + 1] : st[i] + strlen(st[i]);
			size_t k = (size_t)(e - st[i]);
			if (k >= sizeof(line)) k = sizeof(line) - 1;
			memcpy(line, st[i], k);
			line[k] = 0;
		}
		display_text(0, TEXT_Y + r * 16 * scale, 240, line, COL_FG, COL_BG, scale);
	}
	free(st);
}

static void show(void)
{
	char room[96];
	motor_room_name(s_m, room, sizeof(room));
	ui_set_title(room);
	if (motor_max_score(s_m))
		ui_set_where("%s. %d pontos de %d.", room, motor_score(s_m), motor_max_score(s_m));
	else
		ui_set_where("%s.", room);
	ui_clear();
	draw_image();
	draw_text();
}

/* ---------------- listas ---------------- */

static void opt_label(const ui_list_t *l, int i, char *buf, size_t cap)
{
	const mopt_t *o = l->ctx;
	snprintf(buf, cap, "%s", o[i].name);
}

static const char *HELP_LIST =
	"Setas para cima e para baixo, ou ponto e vírgula e ponto: anterior e seguinte. "
	"Enter ou seta para a direita: escolher. Seta para a esquerda ou acento grave: voltar.";

/* devolve o id escolhido, -1 para voltar, -2 ecrã inicial */
static int choose(const char *title, mopt_t *o, int n)
{
	ui_list_t l = {
		.title = title, .count = n, .label = opt_label, .ctx = o, .say_title = true, .help = HELP_LIST,
	};
	int sel = ui_list_run(&l, 0);
	if (sel == UI_GO_HOME)
		return -2;
	if (sel < 0)
		return -1;
	return o[sel].id;
}

static const char *HELP =
	"Aventura do cartão. Enter, ou a seta para a direita, abre o menu das acções. No menu, as setas para "
	"cima e para baixo escolhem, Enter ou a seta para a direita confirma, e a seta para a esquerda volta "
	"atrás. Fora do menu, as setas para cima e para baixo passam o texto no ecrã. No menu há também Repetir "
	"e Pontuação. Acento grave guarda o jogo e sai.";

static int do_verb(mverb_t v)
{
	mopt_t *o = malloc(2 * MOTOR_MAX_OPTS * sizeof(mopt_t));
	if (!o)
		return -1;
	mopt_t *o2 = o + MOTOR_MAX_OPTS;
	int res = -1;
	int n = motor_options(s_m, v, o, MOTOR_MAX_OPTS);
	if (n == 0) {
		tts_say(v == MV_MOCHILA || v == MV_USAR || v == MV_DAR ? "A mochila está vazia."
		        : v == MV_FALAR ? "Não há ninguém aqui com quem falar."
		        : v == MV_TENTAR ? "Não há nada de especial para tentar aqui."
		        : v == MV_IR ? "Não há saídas daqui."
		                     : "Não há nada para isso aqui.", true);
		goto out;
	}
	int a, b;
	for (;;) {
		a = choose(motor_verb_name(v), o, n);
		if (a < 0) {
			res = a;
			goto out;
		}
		b = -1;
		int m = motor_options2(s_m, v, a, o2, MOTOR_MAX_OPTS);
		if (m == 0)
			break;
		const char *an = "";
		for (int i = 0; i < n; i++)
			if (o[i].id == a) an = o[i].name;
		char t2[96];
		if (v == MV_FALAR)
			snprintf(t2, sizeof(t2), "Falar com %.40s sobre", an);
		else
			snprintf(t2, sizeof(t2), "%s %.40s %s", motor_verb_name(v), an, v == MV_USAR ? "em" : "a");
		b = choose(t2, o2, m);
		if (b == -2) {
			res = -2;
			goto out;
		}
		if (b >= 0)
			break;
	}
	begin();
	res = motor_act(s_m, v, a, b, &IO);
	show();
out:
	free(o);
	return res;
}

enum { M_REPETIR = 100, M_IMAGEM, M_PONTOS, M_AJUDA, M_SAIR };

static int menu(void)
{
	mopt_t o[MV_COUNT + 5];
	int n = 0;
	static const mverb_t ORDER[] = { MV_OLHAR, MV_FALAR, MV_APANHAR, MV_USAR, MV_DAR, MV_IR, MV_TENTAR, MV_MOCHILA };
	for (size_t i = 0; i < sizeof(ORDER) / sizeof(ORDER[0]); i++) {
		if (!motor_verb_used(s_m, ORDER[i]))
			continue;
		o[n].id = ORDER[i];
		snprintf(o[n].name, sizeof(o[n].name), "%s", motor_verb_name(ORDER[i]));
		n++;
	}
	static const struct { int id; const char *name; } X[] = {
		{ M_REPETIR, "Repetir" }, { M_IMAGEM, "Descrever a imagem" }, { M_PONTOS, "Pontuação" },
		{ M_AJUDA, "Ajuda" }, { M_SAIR, "Guardar e sair" },
	};
	for (size_t i = 0; i < sizeof(X) / sizeof(X[0]); i++) {
		if (X[i].id == M_IMAGEM && !s_images)
			continue;
		o[n].id = X[i].id;
		snprintf(o[n].name, sizeof(o[n].name), "%s", X[i].name);
		n++;
	}
	return choose("Acções", o, n);
}

static void wait_speech(void)
{
	vTaskDelay(pdMS_TO_TICKS(200));
	for (int i = 0; i < 1500 && !tts_idle(); i++) {
		key_event_t k;
		if (ui_get_key(&k, pdMS_TO_TICKS(20)) && k.code != KEY_MODS) {
			tts_stop();
			break;
		}
	}
}

static void save(bool erase)
{
	if (erase) {
		unlink(s_save);
		return;
	}
	mkdir(SD_MOUNT "/jogos", 0775);
	mkdir(SAVE_DIR, 0775);
	motor_save(s_m, s_save);
}

static bool play(void)
{
	TickType_t next_amb = xTaskGetTickCount() + pdMS_TO_TICKS(6000);
	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, pdMS_TO_TICKS(250))) {
			if (xTaskGetTickCount() >= next_amb) {
				ambient_update(true);
				next_amb = xTaskGetTickCount() + pdMS_TO_TICKS(6000 + esp_random() % 6000);
			}
			continue;
		}
		ui_result_t g = ui_key(&k, HELP, true);
		if (g == UI_HOME) {
			save(false);
			return false;
		}
		if (g == UI_REDRAW) {
			show();
			continue;
		}
		if (g != UI_NONE || (k.mods & (MOD_CTRL | MOD_ALT)))
			continue;
		uint16_t c = k.base;
		if (c == ';' || c == '.') {
			int before = s_scroll;
			s_scroll += c == '.' ? 1 : -1;
			draw_text();
			if (s_scroll == before || s_scroll < 0)
				ui_bump();
			continue;
		}
		if (c == '`') {
			save(false);
			tts_say("Jogo guardado. Continuas onde ficaste.", true);
			return true;
		}
		if (c != KEY_ENTER && c != '/')
			continue;
		int m = menu();
		if (m == -2) {
			save(false);
			return false;
		}
		if (m < 0) {
			show();
			continue;
		}
		int r;
		if (m < M_REPETIR) {
			r = do_verb((mverb_t)m);
		} else {
			switch (m) {
			case M_REPETIR: tts_say(s_len ? s_text : "Nada para repetir.", true); break;
			case M_IMAGEM:
				begin();
				if (!motor_describe_image(s_m, &IO))
					say(NULL, "Aqui não há imagem.");
				break;
			case M_PONTOS: begin(); motor_say_score(s_m, &IO); break;
			case M_AJUDA: tts_say(HELP, true); break;
			case M_SAIR:
				save(false);
				tts_say("Jogo guardado. Continuas onde ficaste.", true);
				return true;
			}
			show();
			continue;
		}
		if (r == -2) {
			save(false);
			return false;
		}
		if (r >= 0 && (r & (MOTOR_MORREU | MOTOR_GANHOU))) {
			save(true);
			wait_speech();
			return true;
		}
		if (r < 0)
			show();
		else
			save(false);
		ambient_update(false);
	}
}

static void start_new(void)
{
	int n = motor_characters(s_m), c = 0;
	if (n > 1) {
		mopt_t o[3];
		static const char *const D3[3] = { "masculino", "feminino", "género neutro" };
		for (int i = 0; i < n; i++) {
			char nm[64];
			motor_character_name(s_m, i, nm, sizeof(nm));
			o[i].id = i;
			if (n == 3)
				snprintf(o[i].name, sizeof(o[i].name), "%s, %s", nm, D3[i]);
			else
				snprintf(o[i].name, sizeof(o[i].name), "%s", nm);
		}
		c = choose("Personagem", o, n);
		if (c < 0)
			c = 0;
	}
	motor_new(s_m, c);
	begin();
	motor_intro(s_m, &IO);
	say(NULL, "Enter, ou a seta para a direita, abre o menu das acções. Tab explica tudo.");
	motor_look(s_m, &IO);
	show();
	save(false);
}

/* Mostra e diz um erro do ficheiro do jogo, e espera por uma tecla. */
static void show_error(const char *err)
{
	char t[400];
	snprintf(t, sizeof(t), "Este jogo tem um erro e não pode abrir. %s", err);
	ui_set_title("Erro no jogo");
	ui_clear();
	ui_wrapped(t, 0);
	tts_say(t, true);
	key_event_t k;
	while (ui_get_key(&k, portMAX_DELAY) && k.code == KEY_MODS) { }
}

void game_card(const char *path)
{
	s_text = malloc(TEXT_CAP);
	char *err = malloc(300);
	if (!s_text || !err) {
		free(s_text);
		free(err);
		tts_say("Memória insuficiente.", true);
		return;
	}
	ui_message("A abrir o jogo...", true);
	s_m = motor_load(path, err, 300);
	if (!s_m) {
		show_error(err);
		free(err);
		free(s_text);
		s_text = NULL;
		return;
	}
	free(err);
	ESP_LOGI(TAG, "aberto: heap livre %u B, maior bloco %u B",
	         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
	         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
	/* nome da gravação: o caminho dentro de /jogos, com _ em vez de / */
	const char *rel = strncmp(path, SD_MOUNT "/jogos/", strlen(SD_MOUNT "/jogos/")) ? path
	                  : path + strlen(SD_MOUNT "/jogos/");
	snprintf(s_save, sizeof(s_save), "%s/%s.sav", SAVE_DIR, rel);
	for (char *q = s_save + strlen(SAVE_DIR) + 1; *q; q++)
		if (*q == '/') *q = '_';
	s_images = motor_has_images(s_m);
	s_amb[0] = s_bad_img[0] = 0;
	s_cache = s_images;
	for (int i = 0; i < CACHE_PARTS; i++)
		if (s_cache && !(s_cparts[i] = malloc(CACHE_ROWS * 240 / 2)))
			s_cache = false;
	s_cok = false;
	s_cpath[0] = 0;
	s_text[0] = 0;
	s_len = 0;
	char title[100];
	snprintf(title, sizeof(title), "%s", motor_title(s_m));
	for (;;) {
		bool saved = motor_restore(s_m, s_save);
		mopt_t o[4];
		int n = 0;
		if (saved) {
			char nm[64];
			motor_character_name(s_m, motor_character(s_m), nm, sizeof(nm));
			o[n].id = 0;
			snprintf(o[n++].name, sizeof(o[0].name), nm[0] ? "Continuar como %s" : "Continuar%s", nm);
		}
		o[n].id = 1; snprintf(o[n++].name, sizeof(o[0].name), "Novo jogo");
		o[n].id = 2; snprintf(o[n++].name, sizeof(o[0].name), "Sobre este jogo");
		o[n].id = 3; snprintf(o[n++].name, sizeof(o[0].name), "Como se joga");
		int c = choose(title, o, n);
		if (c < 0)
			break;
		if (c == 2 || c == 3) {
			begin();
			if (c == 2) {
				if (motor_author(s_m)[0]) {
					char a[160];
					snprintf(a, sizeof(a), "%s, de %s.", title, motor_author(s_m));
					say(NULL, a);
				}
				if (!motor_about(s_m, &IO) && !motor_author(s_m)[0])
					say(NULL, "Este jogo não tem apresentação.");
			} else {
				say(NULL, HELP);
			}
			ui_set_title(c == 2 ? "Sobre este jogo" : "Como se joga");
			ui_clear();
			draw_text();
			wait_speech();
			continue;
		}
		if (c == 1) {
			if (saved && !ui_confirm("Começar de novo? Perdes o jogo guardado."))
				continue;
			start_new();
		} else {
			begin();
			say(NULL, "Continuas onde ficaste.");
			motor_look(s_m, &IO);
			show();
		}
		ambient_update(false);
		bool again = play();
		if (player_is_effect())
			player_stop();
		s_amb[0] = 0;
		if (!again)
			break;
	}
	if (player_is_effect())
		player_stop();
	s_amb[0] = 0;
	motor_free(s_m);
	s_m = NULL;
	for (int i = 0; i < CACHE_PARTS; i++) {
		free(s_cparts[i]);
		s_cparts[i] = NULL;
	}
	s_cache = false;
	s_cok = false;
	free(s_text);
	s_text = NULL;
}
