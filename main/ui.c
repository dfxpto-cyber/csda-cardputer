#include "ui.h"
#include "player.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "audio.h"
#include "board.h"
#include "display.h"
#include "settings.h"
#include "stickykeys.h"
#include "tts.h"

#define COL_BAR_BG RGB565(0, 40, 120)
#define BAT_EVERY_MS 30000

static char s_title[48] = "";
static char s_extra[24] = "";   /* contador "2/5" na barra de estado */
static char s_where[160] = "";
static int s_bat = -1;          /* última percentagem lida */
static TickType_t s_bat_at;
static int s_bat_warned = 100;  /* último limiar avisado (10 ou 5) */
static bool s_home_pending;     /* Opt+` dentro de um diálogo */

static const char *GLOBAL_HELP =
	"Comandos globais, com a tecla Opt: "
	"Opt V, voz ligada ou desligada. "
	"Opt parênteses rectos, volume. "
	"Opt menos e Opt igual, velocidade da voz. "
	"Opt Enter, onde estou. "
	"Opt B, bateria. "
	"Opt Z, letra grande. "
	"Opt L, ecrã ligado ou desligado. "
	"Opt acento grave, ecrã inicial. "
	"Opt Tab, ajuda deste ecrã. "
	"Opt P, Opt vírgula e Opt barra, reprodução de música. "
	"O botão lateral cala a voz. "
	"As teclas Opt, Control, Alt, Fn e Shift ficam presas: carregue nelas e depois na outra tecla. "
	"Shift duas vezes fixa as maiúsculas, Fn duas vezes fixa a função; outra vez solta.";

void ui_init(void)
{
	s_bat = board_battery_percent();
	s_bat_at = xTaskGetTickCount();
}

void ui_bump(void)
{
	audio_beep(440, 60);
}

/* ---------------- barra de estado ---------------- */

/* Teclas presas: minúsculas = só a próxima tecla; maiúsculas = fixa. */
static uint8_t s_drawn_latched, s_drawn_locked;

static void mods_text(char *out, size_t cap)
{
	static const struct { uint8_t bit; const char *lo, *hi; } N[] = {
		{ MOD_SHIFT, "Shift", "SHIFT" }, { MOD_FN, "Fn", "FN" }, { MOD_CTRL, "Ctrl", "CTRL" },
		{ MOD_ALT, "Alt", "ALT" }, { MOD_OPT, "Opt", "OPT" },
	};
	uint8_t la, lo;
	keyboard_sticky_state(&la, &lo);
	s_drawn_latched = la;
	s_drawn_locked = lo;
	out[0] = 0;
	for (size_t i = 0; i < sizeof(N) / sizeof(N[0]); i++) {
		const char *n = (lo & N[i].bit) ? N[i].hi : (la & N[i].bit) ? N[i].lo : NULL;
		if (n) {
			strncat(out, n, cap - strlen(out) - 1);
			strncat(out, " ", cap - strlen(out) - 1);
		}
	}
}

void ui_status_draw(void)
{
	char right[64], mods[40];
	mods_text(mods, sizeof(mods));
	snprintf(right, sizeof(right), "%s%s%s%s", mods, s_extra, s_extra[0] ? " " : "",
	         tts_get_enabled() ? "" : "MUDO ");
	char bat[16] = "";
	if (s_bat >= 0)
		snprintf(bat, sizeof(bat), "%d%%", s_bat);
	strncat(right, bat, sizeof(right) - strlen(right) - 1);
	int rw = display_text_len(right) * 8;
	if (rw > 200) rw = 200; /* o título fica sempre com algum espaço */
	display_text(0, 0, 240 - rw - 4, s_title, COL_FG, COL_BAR_BG, 1);
	display_text(240 - rw - 4, 0, rw + 4, right, COL_FG, COL_BAR_BG, 1);
	display_fill(0, UI_BAR_H, 240, UI_TOP - UI_BAR_H, COL_BG);
}

void ui_set_title(const char *title)
{
	snprintf(s_title, sizeof(s_title), "%s", title ? title : "");
	s_extra[0] = 0;
	s_where[0] = 0;
	ui_status_draw();
}

const char *ui_get_title(void)
{
	return s_title;
}

static void set_counter(int i, int n)
{
	if (n > 0)
		snprintf(s_extra, sizeof(s_extra), "%d/%d", i + 1, n);
	else
		s_extra[0] = 0;
}

void ui_set_where(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(s_where, sizeof(s_where), fmt, ap);
	va_end(ap);
}

/* ---------------- área de conteúdo ---------------- */

int ui_rows(void)
{
	return (135 - UI_TOP) / (16 * display_get_scale());
}

int ui_cols(void)
{
	return 240 / (8 * display_get_scale());
}

int ui_row_y(int row)
{
	return UI_TOP + row * 16 * display_get_scale();
}

void ui_clear(void)
{
	display_fill(0, UI_TOP, 240, 135 - UI_TOP, COL_BG);
}

void ui_row(int row, const char *text, bool selected)
{
	if (row < 0 || row >= ui_rows())
		return;
	display_text(0, ui_row_y(row), 240, text, selected ? COL_HI_FG : COL_FG,
	             selected ? COL_HI_BG : COL_BG, display_get_scale());
}

static int wrapped(const char *t, int row, bool selected)
{
	int cols = ui_cols(), rows = ui_rows(), used = 0;
	char line[128];
	while (row < rows) {
		while (*t == ' ' || *t == '\n') t++;
		/* contar caracteres UTF-8 até `cols`, cortar no último espaço */
		const char *p = t, *cut = NULL;
		int n = 0;
		while (*p && *p != '\n' && n < cols) {
			if (*p == ' ') cut = p;
			p++;
			while ((*p & 0xC0) == 0x80) p++;
			n++;
		}
		if (*p && *p != '\n' && cut && cut > t) p = cut;
		size_t len = p - t;
		if (len >= sizeof(line)) len = sizeof(line) - 1;
		memcpy(line, t, len);
		line[len] = 0;
		if (len) used++;
		ui_row(row++, line, selected && len);
		t = p;
	}
	return used;
}

int ui_wrapped(const char *t, int row)
{
	return wrapped(t, row, false);
}

void ui_message(const char *text, bool interrupt)
{
	ui_clear();
	ui_wrapped(text, 0);
	tts_say(text, interrupt);
}

/* ---------------- comandos globais ---------------- */

static void say_battery(void)
{
	int p = board_battery_percent(), mv = board_battery_mv();
	s_bat = p;
	ui_status_draw();
	if (p < 0)
		tts_say("Bateria desconhecida.", true);
	else
		tts_sayf(true, "Bateria %d por cento, %d vírgula %02d volts.", p, mv / 1000, (mv % 1000) / 10);
}

static void say_help(const char *help)
{
	tts_say(help && *help ? help : "Não há ajuda para este ecrã.", true);
	tts_say("Opt H: comandos globais.", false);
}

static ui_result_t opt_key(const key_event_t *k, const char *help)
{
	switch (k->base) {
	case 'v':
		if (tts_get_enabled()) {
			tts_set_enabled(false);
			tts_say_always("Voz desligada.", true);
		} else {
			tts_set_enabled(true);
			tts_say("Voz ligada.", true);
		}
		ui_status_draw();
		return UI_HANDLED;
	case '[':
	case ']':
		audio_set_gain(audio_get_gain() + (k->base == ']' ? 25 : -25));
		settings_save();
		tts_sayf(true, "Volume %d.", audio_get_gain());
		return UI_HANDLED;
	case '-':
	case '=':
		tts_set_rate(tts_get_rate() + (k->base == '=' ? 25 : -25));
		settings_save();
		tts_sayf(true, "Velocidade %d.", tts_get_rate());
		return UI_HANDLED;
	case KEY_ENTER:
		if (s_where[0])
			tts_sayf(true, "%s. %s", s_title, s_where);
		else
			tts_sayf(true, "%s.", s_title);
		return UI_HANDLED;
	case 'b':
		say_battery();
		return UI_HANDLED;
	case 'z':
		display_set_scale(display_get_scale() == 1 ? 2 : 1);
		settings_save();
		tts_say(display_get_scale() == 2 ? "Letra grande." : "Letra normal.", true);
		return UI_REDRAW;
	case 'l':
		display_set_brightness(display_get_brightness() > 0 ? DEF_BRIGHT : 0);
		settings_save();
		tts_say(display_get_brightness() > 0 ? "Ecrã ligado." : "Ecrã desligado.", true);
		return UI_HANDLED;
	case '`':
		tts_stop();
		s_home_pending = true; /* para todos os níveis saírem até ao ecrã inicial */
		return UI_HOME;
	case KEY_TAB:
		say_help(help);
		return UI_HANDLED;
	case 'h':
		tts_say(GLOBAL_HELP, true);
		return UI_HANDLED;
	case 'p':
	case ',':
	case '/':
		if (player_state() == PL_STOPPED) {
			tts_say("Nada a tocar.", true);
		} else if (k->base == 'p') {
			bool was = player_state() == PL_PLAYING;
			player_toggle();
			tts_say(was ? "Música em pausa." : "A tocar.", true);
		} else if (k->base == '/') {
			player_next();
			tts_say("Faixa seguinte.", true);
		} else {
			player_prev();
			tts_say("Faixa anterior.", true);
		}
		return UI_HANDLED;
	}
	ui_bump(); /* combinação com Opt sem função: não passa à aplicação */
	return UI_HANDLED;
}

ui_result_t ui_key(const key_event_t *k, const char *help, bool nav)
{
	if (k->mods & MOD_OPT)
		return opt_key(k, help);
	if (k->code == KEY_G0) {
		/* botão lateral: cala a voz; se não há voz, pausa ou retoma a música */
		if (!tts_idle() || player_state() == PL_STOPPED) {
			tts_stop();
		} else {
			bool was = player_state() == PL_PLAYING;
			player_toggle();
			tts_say(was ? "Música em pausa." : "A tocar.", true);
		}
		return UI_HANDLED;
	}
	if (!nav || (k->mods & (MOD_CTRL | MOD_ALT | MOD_FN)))
		return UI_NONE;
	switch (k->base) {
	case '[':
	case ']':
	case '-':
	case '=':
	case KEY_TAB:
		return opt_key(k, help);
	}
	return UI_NONE;
}

static void battery_tick(void)
{
	TickType_t now = xTaskGetTickCount();
	if (now - s_bat_at < pdMS_TO_TICKS(BAT_EVERY_MS))
		return;
	s_bat_at = now;
	int p = board_battery_percent();
	if (p != s_bat) {
		s_bat = p;
		ui_status_draw();
	}
	if (p < 0)
		return;
	if (p >= 20) {
		s_bat_warned = 100;
	} else if ((p <= 10 && s_bat_warned > 10) || (p <= 5 && s_bat_warned > 5)) {
		s_bat_warned = p <= 5 ? 5 : 10;
		audio_beep(330, 120);
		tts_sayf(false, "Bateria fraca, %d por cento.", p);
	}
}

/* Som de cada tecla presa: tom próprio de cada modificador; a subir quando
 * prende, três notas quando fica fixa, a descer quando se solta. */
static void mods_feedback(uint8_t bit, int state)
{
	int f = bit == MOD_SHIFT ? 784 : bit == MOD_FN ? 659 : bit == MOD_CTRL ? 523 :
	        bit == MOD_ALT ? 440 : 988;
	if (state == STICKY_LATCHED) {
		audio_beep(f, 35);
		audio_beep(f * 5 / 4, 35);
	} else if (state == STICKY_LOCKED) {
		audio_beep(f, 35);
		audio_beep(f * 5 / 4, 35);
		audio_beep(f * 3 / 2, 50);
		tts_say(bit == MOD_SHIFT ? "Maiúsculas fixas." : "Função fixa.", true);
	} else {
		audio_beep(f * 5 / 4, 35);
		audio_beep(f, 35);
		/* só se diz o fim de uma tecla que estava fixa (a barra ainda a mostra) */
		if ((bit == MOD_SHIFT || bit == MOD_FN) && (s_drawn_locked & bit))
			tts_say(bit == MOD_SHIFT ? "Maiúsculas desligadas." : "Função desligada.", true);
	}
	ui_status_draw();
}

bool ui_get_key(key_event_t *k, TickType_t timeout)
{
	TickType_t start = xTaskGetTickCount();
	for (;;) {
		TickType_t slice = pdMS_TO_TICKS(1000);
		bool last = false;
		if (timeout != portMAX_DELAY) {
			TickType_t gone = xTaskGetTickCount() - start;
			if (gone >= timeout) {
				/* tempo esgotado (ou 0): ver só o que já está na fila */
				slice = 0;
				last = true;
			} else if (timeout - gone < slice) {
				slice = timeout - gone;
			}
		}
		if (keyboard_get(k, slice)) {
			if (k->code == KEY_MODS) {
				mods_feedback(k->row, k->col);
				continue;
			}
			uint8_t la, lo;
			keyboard_sticky_state(&la, &lo);
			if (la != s_drawn_latched || lo != s_drawn_locked)
				ui_status_draw(); /* a tecla gastou um modificador preso */
			return true;
		}
		if (last)
			return false;
		battery_tick();
	}
}

bool ui_take_home_request(void)
{
	bool h = s_home_pending;
	s_home_pending = false;
	return h;
}

bool ui_confirm(const char *question)
{
	ui_clear();
	snprintf(s_extra, sizeof(s_extra), "S/N");
	ui_status_draw();
	int used = ui_wrapped(question, 0);
	if (used < ui_rows())
		ui_row(used, "S: sim  N: não", true);
	tts_sayf(true, "%s S para sim, N para não.", question);
	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		ui_result_t r = ui_key(&k, "S para sim, N para não.", true);
		if (r == UI_HOME) {
			s_home_pending = true; /* a lista que abriu o diálogo sai também */
			return false;
		}
		if (r != UI_NONE)
			continue;
		if (k.base == 's') {
			return true;
		} else if (k.base == 'n' || k.base == '`' || k.base == KEY_BACKSPACE) {
			tts_say("Cancelado.", true);
			return false;
		}
		tts_sayf(true, "%s S para sim, N para não.", question);
	}
}

/* ---------------- lista falada ---------------- */

/* Primeira letra sem acento e em minúscula (para saltar por inicial). */
static int initial(const char *s)
{
	const unsigned char *u = (const unsigned char *)s;
	while (*u == ' ') u++;
	unsigned cp = u[0];
	if ((u[0] & 0xE0) == 0xC0 && u[1])
		cp = ((u[0] & 0x1F) << 6) | (u[1] & 0x3F);
	if (cp >= 0xC0 && cp <= 0xFF) {
		static const char fold[] = "aaaaaaaceeeeiiiidnooooo/ouuuuyps"; /* 0xC0-0xDF */
		cp = fold[(cp - 0xC0) & 0x1F];
	}
	return cp < 128 ? tolower((int)cp) : -1;
}

static void list_draw(ui_list_t *l, int sel)
{
	/* uma acção da lista (ex.: um teste) pode ter mudado o título */
	snprintf(s_title, sizeof(s_title), "%s", l->title);
	set_counter(sel, l->count);
	ui_status_draw();
	int rows = ui_rows(), top = sel - rows / 2;
	if (top > l->count - rows) top = l->count - rows;
	if (top < 0) top = 0;
	char buf[128];
	if (display_get_scale() == 2) {
		/* letra grande: só o item escolhido, inteiro, em várias linhas */
		l->label(l, sel, buf, sizeof(buf));
		wrapped(buf, 0, true);
		return;
	}
	for (int r = 0; r < rows; r++) {
		if (top + r < l->count) {
			l->label(l, top + r, buf, sizeof(buf));
			ui_row(r, buf, top + r == sel);
		} else {
			ui_row(r, "", false);
		}
	}
}

static void list_say_where(ui_list_t *l, int sel)
{
	char buf[128];
	l->label(l, sel, buf, sizeof(buf));
	ui_set_where("%s, %d de %d.", buf, sel + 1, l->count);
}

static void list_say(ui_list_t *l, int sel, bool interrupt, bool position)
{
	char buf[128];
	l->label(l, sel, buf, sizeof(buf));
	ui_set_where("%s, %d de %d.", buf, sel + 1, l->count);
	if (position)
		tts_sayf(interrupt, "%s, %d de %d.", buf, sel + 1, l->count);
	else
		tts_sayf(interrupt, "%s.", buf);
}

int ui_list_run(ui_list_t *l, int sel)
{
	ui_set_title(l->title);
	if (l->count <= 0) {
		ui_message("Lista vazia.", true);
		return UI_BACK;
	}
	if (sel < 0 || sel >= l->count)
		sel = 0;
	ui_clear();
	list_draw(l, sel);
	bool interrupt = true;
	if (l->say_title) {
		tts_sayf(true, "%s.", l->title);
		interrupt = false;
	}
	if (l->say_first && l->say_first[0]) {
		tts_say(l->say_first, interrupt);
		interrupt = false;
	}
	if (l->count_one) {
		tts_sayf(interrupt, "%d %s.", l->count, l->count == 1 ? l->count_one : l->count_many);
		interrupt = false;
	}
	list_say(l, sel, interrupt, true);

	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		if (l->on_key) {
			list_key_t r = l->on_key(l, sel, &k);
			if (ui_take_home_request())
				return UI_GO_HOME;
			if (r == LIST_HANDLED)
				continue;
			if (r == LIST_REFRESH) {
				list_draw(l, sel);
				list_say(l, sel, true, false);
				continue;
			}
			if (r == LIST_REDRAW) {
				ui_set_title(l->title);
				ui_clear();
				list_draw(l, sel);
				list_say_where(l, sel);
				continue;
			}
			if (r == LIST_SELECT)
				return sel;
			if (r == LIST_BACK)
				return UI_BACK;
		}
		ui_result_t g = ui_key(&k, l->help, true);
		if (g == UI_HOME)
			return UI_GO_HOME;
		if (g == UI_REDRAW) {
			ui_clear();
			list_draw(l, sel);
			continue;
		}
		if (g == UI_HANDLED)
			continue;
		if (k.mods & (MOD_CTRL | MOD_ALT))
			continue;

		/* setas (Fn+; e Fn+.): de 10 em 10 só nas listas compridas */
		int old = sel, step = (k.mods & MOD_FN) && l->count > 20 ? 10 : 1;
		uint16_t c = k.base;
		if (c == ';') {
			if (sel == 0) ui_bump();
			sel = sel - step < 0 ? 0 : sel - step;
		} else if (c == '.') {
			if (sel == l->count - 1) ui_bump();
			sel = sel + step >= l->count ? l->count - 1 : sel + step;
		} else if (c == KEY_ENTER || c == '/') {
			return sel;
		} else if (c == '`' || c == KEY_BACKSPACE || c == ',') {
			return UI_BACK;
		} else if (c < 128 && isalnum(c)) {
			char buf[128];
			bool found = false;
			for (int i = 1; i <= l->count && !found; i++) {
				int j = (sel + i) % l->count;
				l->label(l, j, buf, sizeof(buf));
				if (initial(buf) == tolower(c)) {
					sel = j;
					found = true;
				}
			}
			if (!found)
				ui_bump();
			else if (sel == old) /* só há este com essa inicial: repetir */
				list_say(l, sel, true, true);
		} else {
			continue;
		}
		if (sel != old) {
			list_draw(l, sel);
			list_say(l, sel, true, true);
		}
	}
}
