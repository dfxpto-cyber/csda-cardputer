/*
 * A Festa de Vale de Cegonhas: interface do jogo de aventura (aventura.c).
 *
 * Para quem vê e para quem não vê: em cima, o desenho do sítio (com uma
 * descrição falada, no menu); em baixo, o texto que a voz lê.
 *
 * Teclas:
 *   Enter ou seta direita (Fn+/)   menu das acções
 *   no menu: setas cima/baixo (Fn+; Fn+.) escolhem, Enter ou seta direita
 *            confirma, seta esquerda (Fn+,) ou ` volta
 *   fora do menu: setas cima/baixo passam o texto no ecrã
 *   Tab ajuda       ` guardar e sair (continua depois)
 * O jogo grava-se depois de cada acção. Quem perde recomeça do início.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "aventura.h"
#include "display.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "games.h"
#include "nvs.h"
#include "scenes.h"
#include "sfx.h"
#include "tts.h"
#include "ui.h"

#define TEXT_CAP 3000
#define TEXT_Y (UI_TOP + SCENE_H + 2)

static adv_state_t s_g;
static char *s_text;   /* o que foi dito na última acção (ecrã e Repetir) */
static size_t s_len;
static int s_scroll;   /* primeira linha de texto mostrada */

/* ---------------- gravação ---------------- */

static bool load(void)
{
	nvs_handle_t h;
	size_t n = sizeof(s_g);
	bool ok = false;
	if (nvs_open("jogos", NVS_READONLY, &h) == ESP_OK) {
		ok = nvs_get_blob(h, "aventura", &s_g, &n) == ESP_OK && n == sizeof(s_g) && adv_valid(&s_g);
		nvs_close(h);
	}
	return ok;
}

static void save(bool erase)
{
	nvs_handle_t h;
	if (nvs_open("jogos", NVS_READWRITE, &h) == ESP_OK) {
		if (erase)
			nvs_erase_key(h, "aventura");
		else
			nvs_set_blob(h, "aventura", &s_g, sizeof(s_g));
		nvs_commit(h);
		nvs_close(h);
	}
}

/* ---------------- sons ---------------- */

static void notes(const uint16_t *hz, const uint16_t *ms, int n, sfx_wave_t w, int vol)
{
	for (int i = 0; i < n; i++) {
		if (hz[i])
			sfx_play(w, hz[i], hz[i], ms[i], vol);
		else
			sfx_pause(ms[i]);
	}
}

/* Um vira inventado: compasso ternário, a rodar, em sol maior. */
static void vira(int vol)
{
	static const uint16_t hz[] = { 392, 494, 587, 494, 392, 494, 587, 659, 587, 494, 440, 494, 392, 0, 587, 392 };
	static const uint16_t ms[] = { 240, 120, 240, 120, 240, 120, 240, 120, 240, 120, 240, 120, 360, 60, 120, 480 };
	notes(hz, ms, 16, SFX_SQUARE, vol);
}

static void sound(void *ctx, int s)
{
	(void)ctx;
	switch (s) {
	case SND_PONTOS: {
		static const uint16_t hz[] = { 784, 988, 1319 }, ms[] = { 70, 70, 140 };
		notes(hz, ms, 3, SFX_SINE, 45);
		break;
	}
	case SND_MORTE:
		sfx_play(SFX_SQUARE, 392, 370, 300, 40);
		sfx_play(SFX_SQUARE, 349, 330, 300, 40);
		sfx_play(SFX_SQUARE, 294, 120, 900, 45);
		break;
	case SND_VITORIA: {
		static const uint16_t hz[] = { 587, 740, 880, 1175, 0, 880, 1175 }, ms[] = { 150, 150, 150, 300, 80, 150, 600 };
		notes(hz, ms, 7, SFX_SINE, 50);
		break;
	}
	case SND_PASSOS:
		for (int i = 0; i < 3; i++) {
			sfx_play(SFX_NOISE, 900, 500, 45, 18);
			sfx_pause(170);
		}
		break;
	case SND_PORTA:
		sfx_play(SFX_SQUARE, 330, 220, 260, 12);
		sfx_play(SFX_NOISE, 300, 120, 90, 30);
		break;
	case SND_JUKEBOX:
		sfx_play(SFX_NOISE, 3000, 3000, 40, 20); /* a moeda */
		sfx_play(SFX_SINE, 1500, 1500, 60, 30);
		sfx_pause(250);
		/* a jukebox toca o vira */
		__attribute__((fallthrough));
	case SND_CORRIDINHO:
		vira(28);
		break;
	case SND_SINO:
		for (int i = 0; i < 4; i++) {
			sfx_play(SFX_SINE, 523, 520, 500, 55 - i * 10);
			sfx_play(SFX_SINE, 1046, 1040, 150, 15);
			sfx_pause(150);
		}
		break;
	case SND_AGUA:
		sfx_play(SFX_NOISE, 2500, 600, 450, 30);
		break;
	case SND_CABRA:
		for (int i = 0; i < 6; i++)
			sfx_play(SFX_SQUARE, i % 2 ? 560 : 620, i % 2 ? 540 : 600, 60, 30);
		break;
	case SND_BEIJO:
		sfx_play(SFX_NOISE, 4000, 4000, 25, 25);
		sfx_play(SFX_SINE, 1400, 1900, 50, 25);
		break;
	}
}

/* Som de fundo da sala, de vez em quando, baixinho. */
static void ambient(void)
{
	uint32_t r = esp_random();
	switch (adv_room(&s_g)) {
	case 0: /* paragem: grilos */
	case 6: /* horta */
		for (int i = 0; i < 3; i++) {
			sfx_play(SFX_SINE, 4200, 4200, 30, 8);
			sfx_pause(40);
		}
		if (adv_room(&s_g) == 6 && r % 4 == 0)
			sound(NULL, SND_CABRA);
		break;
	case 1: /* largo: a fonte */
		sfx_play(SFX_NOISE, 1800, 1500, 700, 6);
		break;
	case 2: /* café: copos */
		sfx_play(SFX_SINE, 2600, 2600, 30, 12);
		sfx_pause(120);
		sfx_play(SFX_SINE, 3100, 3100, 30, 10);
		break;
	case 3: /* casa de banho: pinga */
		sfx_play(SFX_SINE, 1300, 800, 40, 14);
		break;
	case 4: /* mercearia: a campainha da porta */
		if (r % 3 == 0)
			sfx_play(SFX_SINE, 1800, 1800, 120, 10);
		break;
	case 5: /* igreja: o eco do silêncio */
		sfx_play(SFX_SINE, 110, 110, 900, 8);
		break;
	case 7: /* ribeira */
		sfx_play(SFX_NOISE, 1200, 900, 900, 8);
		break;
	case 8: /* alambique: borbulha */
		for (int i = 0; i < 3; i++) {
			int f = 220 + (int)(r >> (i * 4) & 0xFF);
			sfx_play(SFX_SINE, f, f + 80, 40, 12);
			sfx_pause(90);
		}
		break;
	case 9: /* arraial */
		if (adv_vira_playing(&s_g)) {
			vira(10);
		} else {
			static const uint16_t hz[] = { 392, 440, 392, 349, 330 }, ms[] = { 400, 200, 400, 400, 700 };
			notes(hz, ms, 5, SFX_SINE, 10); /* o bolero arrastado */
		}
		break;
	}
}

/* ---------------- ecrã ---------------- */

/* Linhas de texto que cabem na largura (corte nos espaços, UTF-8). */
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
			while ((*p & 0xC0) == 0x80) p++; /* resto do carácter */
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
	return (135 - TEXT_Y) / (16 * display_get_scale());
}

static void draw_text(void)
{
	int scale = display_get_scale(), cols = 240 / (8 * scale), rows = text_rows();
	const char *st[200];
	int n = wrap(s_text, cols, st, 200);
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
}

static void draw_scene(void)
{
	int room = adv_room(&s_g), v = adv_scene_variant(&s_g);
	const uint8_t *img = SCENES[room][v] ? SCENES[room][v] : SCENES[room][0];
	display_image_rle4(0, UI_TOP, SCENE_W, SCENE_H, SCENE_PAL, img);
	display_fill(0, UI_TOP + SCENE_H, 240, TEXT_Y - UI_TOP - SCENE_H, COL_BG);
}

static void show(void)
{
	ui_set_title(adv_room_name(&s_g));
	ui_set_where("%s. %d pontos de 100.", adv_room_name(&s_g), s_g.score);
	ui_clear();
	draw_scene();
	draw_text();
}

/* ---------------- texto ---------------- */

static bool s_first;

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

static const adv_io_t IO = { say, sound, NULL };

static void begin(void)
{
	s_len = 0;
	s_text[0] = 0;
	s_first = true;
	s_scroll = 0;
}

/* ---------------- listas ---------------- */

typedef struct {
	adv_opt_t *o;
} optlist_t;

static void opt_label(const ui_list_t *l, int i, char *buf, size_t cap)
{
	const optlist_t *ol = l->ctx;
	snprintf(buf, cap, "%s", ol->o[i].name);
}

static const char *HELP_LIST =
	"Setas para cima e para baixo, ou ponto e vírgula e ponto: anterior e seguinte. "
	"Enter ou seta para a direita: escolher. Seta para a esquerda ou acento grave: voltar.";

/* Lista de opções; devolve o id escolhido, -1 para voltar, -2 ecrã inicial. */
static int choose(const char *title, adv_opt_t *o, int n)
{
	optlist_t ol = { o };
	ui_list_t l = {
		.title = title, .count = n, .label = opt_label, .ctx = &ol, .say_title = true,
		.help = HELP_LIST,
	};
	int sel = ui_list_run(&l, 0);
	if (sel == UI_GO_HOME)
		return -2;
	if (sel < 0)
		return -1;
	return o[sel].id;
}

static const char *HELP =
	"A Festa de Vale de Cegonhas. Em cima, o desenho do sítio onde estás; em baixo, o texto. "
	"Enter, ou a seta para a direita, abre o menu das acções. No menu, as setas para cima e para baixo "
	"escolhem, Enter ou a seta para a direita confirma, e a seta para a esquerda volta atrás. "
	"Fora do menu, as setas para cima e para baixo passam o texto no ecrã. "
	"No menu há também Descrever a imagem, Repetir e Pontuação. Acento grave guarda o jogo e sai.";

/* Faz um verbo (com as listas). Devolve o resultado de adv_act, ou -1 se
 * se voltou atrás, -2 para o ecrã inicial. */
static int do_verb(adv_verb_t v)
{
	adv_opt_t o[ADV_MAX_OPTS], o2[ADV_MAX_OPTS];
	int n = adv_options(&s_g, v, o, ADV_MAX_OPTS);
	if (n == 0) {
		tts_say(v == V_MOCHILA || v == V_USAR || v == V_DAR ? "A mochila está vazia."
		        : v == V_FALAR ? "Não há ninguém aqui com quem falar."
		        : v == V_TENTAR ? "Não há nada de especial para tentar aqui."
		                        : "Não há nada para isso aqui.", true);
		return -1;
	}
	char title[64];
	snprintf(title, sizeof(title), "%s", adv_verb_name(v));
	int a, b;
	for (;;) {
		a = choose(title, o, n);
		if (a < 0)
			return a;
		b = -1;
		int m = adv_options2(&s_g, v, a, o2, ADV_MAX_OPTS);
		if (m == 0)
			break;
		const char *an = "";
		for (int i = 0; i < n; i++)
			if (o[i].id == a) an = o[i].name;
		char t2[64];
		if (v == V_FALAR)
			snprintf(t2, sizeof(t2), "Falar com %.40s sobre", an);
		else
			snprintf(t2, sizeof(t2), "%s %.40s %s", adv_verb_name(v), an, v == V_USAR ? "em" : "a");
		b = choose(t2, o2, m);
		if (b == -2)
			return -2;
		if (b >= 0)
			break;
		/* seta para a esquerda: volta à primeira lista */
	}
	begin();
	int r = adv_act(&s_g, v, a, b, &IO);
	show();
	return r;
}

static const adv_verb_t MENU_VERBS[] = { V_OLHAR, V_FALAR, V_APANHAR, V_USAR, V_DAR, V_IR, V_TENTAR, V_MOCHILA };
enum { M_IMAGEM = 100, M_REPETIR, M_PONTOS, M_AJUDA, M_SAIR };

static int menu(void)
{
	adv_opt_t o[14];
	int n = 0;
	for (size_t i = 0; i < sizeof(MENU_VERBS) / sizeof(MENU_VERBS[0]); i++) {
		o[n].id = MENU_VERBS[i];
		snprintf(o[n].name, sizeof(o[n].name), "%s", adv_verb_name(MENU_VERBS[i]));
		n++;
	}
	static const struct { int id; const char *name; } X[] = {
		{ M_IMAGEM, "Descrever a imagem" }, { M_REPETIR, "Repetir" }, { M_PONTOS, "Pontuação" },
		{ M_AJUDA, "Ajuda" }, { M_SAIR, "Guardar e sair" },
	};
	for (size_t i = 0; i < sizeof(X) / sizeof(X[0]); i++) {
		o[n].id = X[i].id;
		snprintf(o[n].name, sizeof(o[n].name), "%s", X[i].name);
		n++;
	}
	return choose("Acções", o, n);
}

/* Espera que a voz acabe (ou por uma tecla). */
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

/* Devolve false se o utilizador pediu o ecrã inicial. */
static bool play(void)
{
	TickType_t next_amb = xTaskGetTickCount() + pdMS_TO_TICKS(6000);
	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, pdMS_TO_TICKS(250))) {
			if (xTaskGetTickCount() >= next_amb) {
				if (tts_idle() && sfx_idle())
					ambient();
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
		int r = -1;
		if (c == ';' || c == '.') {
			/* setas: passar o texto (para quem lê no ecrã) */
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
		if (m < M_IMAGEM) {
			r = do_verb((adv_verb_t)m);
		} else {
			switch (m) {
			case M_IMAGEM: begin(); adv_describe_scene(&s_g, &IO); break;
			case M_REPETIR: tts_say(s_len ? s_text : "Nada para repetir.", true); break;
			case M_PONTOS: begin(); adv_score(&s_g, &IO); break;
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
		if (r >= 0 && (r & (ADV_MORREU | ADV_GANHOU))) {
			save(true);
			wait_speech();
			return true;
		}
		if (r < 0)
			show();
		else
			save(false);
	}
}

static void choose_character(void)
{
	adv_opt_t o[3];
	static const char *const D[3] = { "masculino", "feminino", "género neutro" };
	for (int i = 0; i < 3; i++) {
		o[i].id = i;
		snprintf(o[i].name, sizeof(o[i].name), "%s, %s", adv_player_name(i), D[i]);
	}
	int c = choose("Personagem", o, 3);
	adv_new(&s_g, c < 0 ? G_MASC : c);
	begin();
	adv_intro(&s_g, &IO);
	say(NULL, "Enter, ou a seta para a direita, abre o menu das acções. Tab explica tudo.");
	adv_look(&s_g, &IO);
	show();
	save(false);
}

void game_adventure(void)
{
	s_text = malloc(TEXT_CAP);
	if (!s_text) {
		tts_say("Memória insuficiente.", true);
		return;
	}
	s_text[0] = 0;
	s_len = 0;
	for (;;) {
		bool saved = load();
		adv_opt_t o[3];
		int n = 0;
		if (saved) {
			o[n].id = 0;
			snprintf(o[n++].name, sizeof(o[0].name), "Continuar como %s", adv_player_name(s_g.gender));
		}
		o[n].id = 1; snprintf(o[n++].name, sizeof(o[0].name), "Novo jogo");
		o[n].id = 2; snprintf(o[n++].name, sizeof(o[0].name), "Como se joga");
		int c = choose("A Festa de Vale de Cegonhas", o, n);
		if (c < 0)
			break;
		if (c == 2) {
			ui_set_title("Como se joga");
			ui_clear();
			ui_wrapped(HELP, 0);
			tts_say("Uma aventura atrevida numa aldeia de xisto de Trás-os-Montes, para jogar sem escrever, "
			        "a ouvir ou a ver. Cada acção escolhe-se em listas: primeiro o que fazer, depois com quê ou "
			        "com quem. Pode-se perder: aí, recomeça-se do início. Mas o jogo fica guardado a cada passo, "
			        "e podes sair e continuar depois.", true);
			tts_say(HELP, false);
			wait_speech();
			continue;
		}
		if (c == 1) {
			if (saved && !ui_confirm("Começar de novo? Perdes o jogo guardado."))
				continue;
			choose_character();
		} else {
			begin();
			char b[96];
			snprintf(b, sizeof(b), "Bem-vind%s de volta a Vale de Cegonhas.",
			         s_g.gender == G_MASC ? "o" : s_g.gender == G_FEM ? "a" : "e");
			say(NULL, b);
			adv_look(&s_g, &IO);
			show();
		}
		if (!play())
			break;
	}
	free(s_text);
	s_text = NULL;
}
