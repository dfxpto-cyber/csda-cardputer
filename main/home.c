/*
 * Ecrã inicial: carrossel com as aplicações.
 *   ; ou vírgula     aplicação anterior
 *   . ou barra       aplicação seguinte
 *   Enter            abrir
 *   1 a 9            abrir directamente
 *   letra            salta para a aplicação com essa inicial
 */
#include "home.h"
#include "app_remote.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "apps.h"
#include "display.h"
#include "icons.h"
#include "tts.h"
#include "ui.h"

#define COL_SIDE RGB565(110, 110, 110)

typedef struct {
	const char *name;
	const uint8_t *icon;
	char key;               /* inicial para saltar */
	void (*run)(void);      /* NULL: ainda não disponível */
} app_t;

static void soon(void);

static const app_t APPS[] = {
	{ "Documentos", ICON_DOCUMENTOS, 'd', app_documents },
	{ "Música", ICON_MUSICA, 'm', app_music },
	{ "Calculadora", ICON_CALCULADORA, 'c', app_calc },
	{ "Notas de texto", ICON_NOTAS_TEXTO, 'n', app_notes },
	{ "Notas áudio", ICON_NOTAS_AUDIO, 'a', app_voice_notes },
	/* Beacons (só na compilação privada): último item da lista do Comando */
	{ "Comando", ICON_COMANDO, 'c', app_remote },
	{ "Ficheiros", ICON_TRANSFER, 'f', app_files },
	{ "Jogos", ICON_JOGOS, 'j', app_games },
	{ "Definições", ICON_DEFINICOES, 'e', app_settings },
};
#define N_APPS ((int)(sizeof(APPS) / sizeof(APPS[0])))

static int s_sel;

static const char *HELP =
	"Ecrã inicial. Ponto e vírgula e ponto, ou vírgula e barra: aplicação anterior e seguinte. "
	"Enter abre. As teclas 1 a 9 abrem cada aplicação directamente. "
	"Uma letra salta para a aplicação com essa inicial. Tab: esta ajuda.";

static void draw(void)
{
	ui_set_title("Ecrã inicial");
	char extra[48];
	snprintf(extra, sizeof(extra), "%d. %s", s_sel + 1, APPS[s_sel].name);
	ui_set_where("%s, %d de %d.", APPS[s_sel].name, s_sel + 1, N_APPS);

	int big = display_get_scale(), y_icon = UI_TOP + 2;
	ui_clear();
	/* vizinhas pequenas dos lados, escolhida grande ao centro */
	if (s_sel > 0)
		display_bitmap(20, y_icon + 16, ICON_SIZE, ICON_SIZE, APPS[s_sel - 1].icon, 2, COL_SIDE, COL_BG);
	if (s_sel < N_APPS - 1)
		display_bitmap(240 - 20 - 32, y_icon + 16, ICON_SIZE, ICON_SIZE, APPS[s_sel + 1].icon, 2,
		               COL_SIDE, COL_BG);
	display_bitmap(120 - 32, y_icon, ICON_SIZE, ICON_SIZE, APPS[s_sel].icon, 1, COL_HI_BG, COL_BG);

	/* nome por baixo, centrado (com o número que o abre) */
	int y_label = y_icon + ICON_SIZE + 4;
	int w = display_text_len(extra) * 8 * big;
	if (w > 240) {
		snprintf(extra, sizeof(extra), "%s", APPS[s_sel].name);
		w = display_text_len(extra) * 8 * big;
	}
	if (w > 240) w = 240;
	display_text((240 - w) / 2, y_label, w, extra, COL_FG, COL_BG, big);
}

static void say(bool interrupt)
{
	tts_sayf(interrupt, "%s, %d de %d.", APPS[s_sel].name, s_sel + 1, N_APPS);
}

static void open_app(int i)
{
	s_sel = i;
	if (APPS[i].run)
		APPS[i].run();
	else
		soon();
	ui_take_home_request(); /* chegou ao ecrã inicial */
	/* ao voltar, seja por Opt+` ou por voltar atrás */
	draw();
	say(true);
}

void home_run(bool announce)
{
	draw();
	if (announce)
		say(false);
	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		ui_result_t g = ui_key(&k, HELP, true);
		if (g == UI_HOME) {
			ui_take_home_request();
			draw();
			tts_say("Ecrã inicial.", true);
			say(false);
			continue;
		}
		if (g == UI_REDRAW) {
			draw();
			continue;
		}
		if (g == UI_HANDLED || (k.mods & (MOD_CTRL | MOD_ALT)))
			continue;

		int old = s_sel;
		uint16_t c = k.base;
		if (c == ';' || c == ',') {
			if (s_sel > 0) s_sel--; else ui_bump();
		} else if (c == '.' || c == '/') {
			if (s_sel < N_APPS - 1) s_sel++; else ui_bump();
		} else if (c == KEY_ENTER) {
			open_app(s_sel);
			continue;
		} else if (c >= '1' && c < '1' + N_APPS) {
			open_app(c - '1');
			continue;
		} else if (c == '`' || c == KEY_BACKSPACE) {
			tts_say("Ecrã inicial.", true);
			say(false);
			continue;
		} else if (c < 128 && isalpha(c)) {
			bool found = false;
			for (int i = 1; i <= N_APPS && !found; i++) {
				int j = (s_sel + i) % N_APPS;
				if (APPS[j].key == tolower(c)) {
					s_sel = j;
					found = true;
				}
			}
			if (!found)
				ui_bump();
			else if (s_sel == old)
				say(true);
		} else {
			continue;
		}
		if (s_sel != old) {
			draw();
			say(true);
		}
	}
}

/* Aplicações das próximas fases. */
static void soon(void)
{
	const app_t *a = &APPS[s_sel];
	ui_set_title(a->name);
	ui_clear();
	int big = display_get_scale();
	display_bitmap(120 - 32, UI_TOP + 2, ICON_SIZE, ICON_SIZE, a->icon, 1, COL_FG, COL_BG);
	const char *t = "Em breve";
	int w = display_text_len(t) * 8 * big;
	display_text((240 - w) / 2, UI_TOP + ICON_SIZE + 6, w, t, COL_FG, COL_BG, big);
	ui_set_where("Ainda não disponível.");
	tts_sayf(true, "%s: ainda não disponível nesta versão. Acento grave para voltar.", a->name);
	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		ui_result_t g = ui_key(&k, "Esta aplicação ainda não está disponível. Acento grave ou apagar: voltar.",
		                       true);
		if (g == UI_HOME)
			return;
		if (g != UI_NONE)
			continue;
		if (k.base == '`' || k.base == KEY_BACKSPACE || k.base == ',' || k.base == KEY_ENTER)
			return;
	}
}
