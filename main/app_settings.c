/*
 * Definições.
 *   ; e .            item anterior / seguinte
 *   vírgula e barra  diminuir / aumentar o valor (ou trocar, nos de sim/não)
 *   Enter            trocar (sim/não) ou executar (bateria, memória, testes)
 *   ` ou Backspace   voltar
 */
#include "apps.h"
#include <stdio.h>
#include <string.h>
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "audio.h"
#include "board.h"
#include "display.h"
#include "keyboard.h"
#include "settings.h"
#include "tts.h"
#include "ui.h"

enum {
	IT_RATE, IT_PITCH, IT_VOLUME, IT_SCALE, IT_BRIGHT, IT_BOOTSND, IT_STICKY, IT_ECHO,
	IT_BATTERY, IT_MEMORY, IT_SCREEN, IT_KEYS, IT_RESET, IT_ABOUT, IT_COUNT
};

static const char *HELP =
	"Definições. Ponto e vírgula e ponto: item anterior e seguinte. "
	"Vírgula e barra: diminuir e aumentar o valor. "
	"Enter: trocar ou executar. Acento grave: voltar. "
	"As alterações ficam guardadas.";

static void label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	switch (i) {
	case IT_RATE: snprintf(b, cap, "Velocidade da voz: %d", tts_get_rate()); break;
	case IT_PITCH: snprintf(b, cap, "Tom da voz: %d", tts_get_pitch()); break;
	case IT_VOLUME: snprintf(b, cap, "Volume: %d", audio_get_gain()); break;
	case IT_SCALE: snprintf(b, cap, "Letra: %s", display_get_scale() == 2 ? "grande" : "normal"); break;
	case IT_BRIGHT:
		if (display_get_brightness() == 0)
			snprintf(b, cap, "Brilho do ecrã: desligado");
		else
			snprintf(b, cap, "Brilho do ecrã: %d%%", display_get_brightness());
		break;
	case IT_BOOTSND: snprintf(b, cap, "Som ao ligar: %s", settings_boot_sound() ? "sim" : "não"); break;
	case IT_STICKY: snprintf(b, cap, "Teclas presas: %s", keyboard_get_sticky() ? "sim" : "não"); break;
	case IT_ECHO: {
		static const char *E[] = { "nada", "caracteres", "palavras", "caracteres e palavras" };
		snprintf(b, cap, "Eco ao escrever: %s", E[settings_echo()]);
		break;
	}
	case IT_BATTERY: {
		int p = board_battery_percent();
		if (p < 0) snprintf(b, cap, "Bateria: desconhecida");
		else snprintf(b, cap, "Bateria: %d%%", p);
		break;
	}
	case IT_MEMORY: snprintf(b, cap, "Memória livre"); break;
	case IT_SCREEN: snprintf(b, cap, "Teste do ecrã"); break;
	case IT_KEYS: snprintf(b, cap, "Teste do teclado"); break;
	case IT_RESET: snprintf(b, cap, "Repor definições de origem"); break;
	case IT_ABOUT: snprintf(b, cap, "Sobre"); break;
	default: b[0] = 0;
	}
}

static int clamp(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

/* Muda o valor do item; dir = -1 ou +1. Devolve false se já estava no limite. */
static bool change(int item, int dir)
{
	int before, after;
	switch (item) {
	case IT_RATE:
		before = tts_get_rate();
		tts_set_rate(clamp(before + 25 * dir, 80, 450));
		after = tts_get_rate();
		break;
	case IT_PITCH:
		before = tts_get_pitch();
		tts_set_pitch(clamp(before + 10 * dir, 0, 100));
		after = tts_get_pitch();
		break;
	case IT_VOLUME:
		before = audio_get_gain();
		audio_set_gain(clamp(before + 25 * dir, 25, 400));
		after = audio_get_gain();
		break;
	case IT_SCALE:
		before = display_get_scale();
		display_set_scale(before == 1 ? 2 : 1);
		ui_clear();
		after = display_get_scale();
		break;
	case IT_BRIGHT:
		before = display_get_brightness();
		after = before == 0 && dir > 0 ? 10 : clamp(before + 10 * dir, 10, 100);
		display_set_brightness(after);
		break;
	case IT_BOOTSND:
		before = settings_boot_sound();
		settings_set_boot_sound(!before);
		after = !before;
		break;
	case IT_ECHO:
		before = settings_echo();
		settings_set_echo((before + (dir > 0 ? 1 : 3)) % 4);
		after = settings_echo();
		break;
	case IT_STICKY:
		before = keyboard_get_sticky();
		keyboard_set_sticky(!before);
		after = !before;
		break;
	default:
		return false;
	}
	if (before == after)
		return false;
	settings_save();
	return true;
}

static void say_memory(void)
{
	unsigned fr = heap_caps_get_free_size(MALLOC_CAP_8BIT) / 1024;
	unsigned big = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT) / 1024;
	unsigned min = heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT) / 1024;
	char t[160];
	snprintf(t, sizeof(t), "Memória livre: %u quilobytes. Maior bloco: %u. Mínimo desde que ligou: %u.",
	         fr, big, min);
	ui_message(t, true);
}

static void say_about(void)
{
	const esp_app_desc_t *d = esp_app_get_description();
	char t[200];
	snprintf(t, sizeof(t),
	         "Canivete Suíço Digital Acessível para o Cardputer, versão %s. "
	         "Voz eSpeak NG em português europeu. Software livre, licença GPL versão 3.",
	         d->version);
	ui_message(t, true);
}

/* Retroiluminação no máximo e o ecrã inteiro de cada cor, com o nome dito,
 * para alguém confirmar se acende e se as cores estão certas. */
static void screen_test(void)
{
	static const struct { uint16_t c; const char *name; } COLS[] = {
		{ RGB565(255, 255, 255), "Branco." }, { RGB565(255, 0, 0), "Vermelho." },
		{ RGB565(0, 255, 0), "Verde." }, { RGB565(0, 0, 255), "Azul." },
	};
	tts_say("Teste do ecrã, luz no máximo.", true);
	display_backlight_full(true);
	for (size_t i = 0; i < sizeof(COLS) / sizeof(COLS[0]); i++) {
		display_fill(0, 0, 240, 135, COLS[i].c);
		tts_say(COLS[i].name, false);
		vTaskDelay(pdMS_TO_TICKS(2000));
	}
	/* moldura e texto: mostra se a imagem está centrada e direita */
	display_fill(0, 0, 240, 135, COL_BG);
	display_fill(0, 0, 240, 3, COL_HI_BG);
	display_fill(0, 132, 240, 3, COL_HI_BG);
	display_fill(0, 0, 3, 135, COL_HI_BG);
	display_fill(237, 0, 3, 135, COL_HI_BG);
	display_text(8, 8, 224, "Topo esquerdo", COL_FG, COL_BG, 1);
	display_text(8, 56, 224, "CSDA", COL_FG, COL_BG, 2);
	display_text(8, 112, 224, "Fundo", COL_FG, COL_BG, 1);
	tts_say("Moldura amarela e texto. Fim do teste.", false);
	vTaskDelay(pdMS_TO_TICKS(4000));
	display_backlight_full(false);
}

/* Nome falado de cada tecla, pela posição no teclado (linha 0 a 3). */
static const char *const KEY_NAMES[4][14] = {
	{ "acento grave", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "menos", "igual", "apagar" },
	{ "tab", "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "parêntese recto esquerdo",
	  "parêntese recto direito", "barra invertida" },
	{ "fn", "shift", "a", "s", "d", "f", "g", "h", "j", "k", "l", "ponto e vírgula", "apóstrofo", "enter" },
	{ "ctrl", "opt", "alt", "z", "x", "c", "v", "b", "n", "m", "vírgula", "ponto", "barra", "espaço" },
};

/* Teste do teclado: diz as teclas carregadas ao mesmo tempo. Serve para
 * saber que combinações o teclado lê bem (a escrita braille precisa de
 * várias teclas juntas, e o teclado é uma matriz sem díodos conhecidos). */
static void keys_test(void)
{
	static const char *INTRO =
		"Teste do teclado. Carregue em várias teclas ao mesmo tempo: o aparelho diz as que lê. "
		"Para sair, carregue só no acento grave, ou no botão G0.";
	ui_set_title("Teste do teclado");
	ui_message(INTRO, true);
	keyboard_raw_mode(true);
	bool cur[4][14], last[4][14] = { 0 }, shown[4][14] = { 0 };
	int same = 0, idle = 0;
	bool only_grave = false;
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(20));
		if (keyboard_raw(cur)) /* botão G0 */
			break;
		int n = 0;
		for (int r = 0; r < 4; r++)
			for (int c = 0; c < 14; c++)
				n += cur[r][c];
		/* só o acento grave, e depois largado: sair */
		if (n == 1 && cur[0][0])
			only_grave = true;
		else if (n > 1)
			only_grave = false;
		if (n == 0) {
			if (only_grave)
				break;
			memset(last, 0, sizeof(last));
			memset(shown, 0, sizeof(shown));
			if (++idle > 60 * 50) /* um minuto sem nada: sai */
				break;
			continue;
		}
		idle = 0;
		/* as teclas têm de ficar iguais 120 ms antes de se dizerem */
		if (memcmp(cur, last, sizeof(cur))) {
			memcpy(last, cur, sizeof(cur));
			same = 0;
			continue;
		}
		if (++same != 6 || !memcmp(cur, shown, sizeof(cur)))
			continue;
		memcpy(shown, cur, sizeof(cur));
		if (n == 1 && cur[0][0])
			continue; /* o acento grave sozinho é para sair */
		char t[300];
		size_t len = (size_t)snprintf(t, sizeof(t), "%d %s: ", n, n == 1 ? "tecla" : "teclas");
		bool first = true;
		for (int r = 0; r < 4 && len < sizeof(t); r++)
			for (int c = 0; c < 14 && len < sizeof(t); c++)
				if (cur[r][c]) {
					len += (size_t)snprintf(t + len, sizeof(t) - len, "%s%s", first ? "" : ", ",
					                        KEY_NAMES[r][c]);
					first = false;
				}
		ui_message(t, true);
	}
	keyboard_raw_mode(false);
	vTaskDelay(pdMS_TO_TICKS(50));
	key_event_t k;
	while (keyboard_get(&k, 0)) /* nada do que se carregou fica para depois */
		;
	tts_say("Fim do teste do teclado.", true);
}

static list_key_t on_key(ui_list_t *l, int sel, const key_event_t *k)
{
	(void)l;
	if (k->mods & (MOD_OPT | MOD_CTRL | MOD_ALT))
		return LIST_IGNORED;
	bool is_value = sel <= IT_ECHO;
	bool toggle = sel == IT_SCALE || sel == IT_BOOTSND || sel == IT_STICKY || sel == IT_ECHO;

	if (is_value && (k->base == ',' || k->base == '/')) {
		if (!change(sel, k->base == '/' ? 1 : -1)) {
			ui_bump();
			return LIST_HANDLED;
		}
		return LIST_REFRESH;
	}
	/* nos itens de acção, a barra (seta direita) faz o mesmo que Enter */
	if (k->base != KEY_ENTER && !(k->base == '/' && !is_value))
		return LIST_IGNORED;

	if (toggle) {
		change(sel, 1);
		return LIST_REFRESH;
	}
	if (is_value) {
		tts_say("Vírgula e barra mudam o valor.", true);
		return LIST_HANDLED;
	}
	switch (sel) {
	case IT_BATTERY: {
		int p = board_battery_percent(), mv = board_battery_mv();
		if (p < 0) tts_say("Bateria desconhecida.", true);
		else tts_sayf(true, "Bateria %d por cento, %d vírgula %02d volts.", p, mv / 1000, (mv % 1000) / 10);
		return LIST_REDRAW;
	}
	case IT_MEMORY:
		say_memory();
		return LIST_HANDLED;
	case IT_SCREEN:
		screen_test();
		return LIST_REDRAW;
	case IT_KEYS:
		keys_test();
		return LIST_REDRAW;
	case IT_RESET:
		if (ui_confirm("Repor todas as definições de origem?")) {
			settings_reset();
			tts_say("Definições repostas.", true);
		}
		return LIST_REDRAW;
	case IT_ABOUT:
		say_about();
		return LIST_HANDLED;
	}
	return LIST_IGNORED;
}

void app_settings(void)
{
	ui_list_t l = {
		.title = "Definições", .help = HELP, .count = IT_COUNT,
		.label = label, .on_key = on_key, .say_title = true,
	};
	/* Enter e barra são tratados em on_key: a lista só volta para sair. */
	ui_list_run(&l, 0);
}
