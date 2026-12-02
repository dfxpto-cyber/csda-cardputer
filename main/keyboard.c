/*
 * Teclado do Cardputer v1.1: o 74HC138 selecciona uma de 8 linhas (A0..A2)
 * e lêem-se 7 entradas com pull-up (activas a 0). Mapeamento igual ao da
 * biblioteca oficial M5Cardputer (IOMatrixKeyboardReader).
 */
#include "keyboard.h"
#include <string.h>
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_rom_sys.h"
#include "board.h"
#include "stickykeys.h"

typedef struct {
	uint16_t normal, shift, fn;
} keymap_t;

/* [linha][coluna], linha 0 = topo do teclado */
static const keymap_t KMAP[4][14] = {
	{ {'`', '~', KEY_ESC}, {'1', '!', KEY_F1}, {'2', '@', KEY_F2}, {'3', '#', KEY_F3},
	  {'4', '$', KEY_F4}, {'5', '%', KEY_F5}, {'6', '^', KEY_F6}, {'7', '&', KEY_F7},
	  {'8', '*', KEY_F8}, {'9', '(', KEY_F9}, {'0', ')', KEY_F10}, {'-', '_', KEY_F11},
	  {'=', '+', KEY_F12}, {KEY_BACKSPACE, KEY_BACKSPACE, KEY_DEL} },
	{ {KEY_TAB, KEY_TAB, 0}, {'q', 'Q', 0}, {'w', 'W', 0}, {'e', 'E', 0}, {'r', 'R', 0},
	  {'t', 'T', 0}, {'y', 'Y', 0}, {'u', 'U', 0}, {'i', 'I', 0}, {'o', 'O', 0},
	  {'p', 'P', 0}, {'[', '{', 0}, {']', '}', 0}, {'\\', '|', 0} },
	{ {0, 0, 0} /* Fn */, {0, 0, 0} /* Shift */, {'a', 'A', 0}, {'s', 'S', 0},
	  {'d', 'D', 0}, {'f', 'F', 0}, {'g', 'G', 0}, {'h', 'H', 0}, {'j', 'J', 0},
	  {'k', 'K', 0}, {'l', 'L', 0}, {';', ':', KEY_UP}, {'\'', '"', 0}, {KEY_ENTER, KEY_ENTER, 0} },
	{ {0, 0, 0} /* Ctrl */, {0, 0, 0} /* Opt */, {0, 0, 0} /* Alt */, {'z', 'Z', 0},
	  {'x', 'X', 0}, {'c', 'C', 0}, {'v', 'V', 0}, {'b', 'B', 0}, {'n', 'N', 0},
	  {'m', 'M', 0}, {',', '<', KEY_LEFT}, {'.', '>', KEY_DOWN}, {'/', '?', KEY_RIGHT}, {' ', ' ', 0} },
};

/* Colunas para cada entrada: {linhas 4-7, linhas 0-3} */
static const uint8_t XMAP[7][2] = { {0, 1}, {2, 3}, {4, 5}, {6, 7}, {8, 9}, {10, 11}, {12, 13} };
static const gpio_num_t IN_PINS[7] = KB_INPUT_PINS;

static QueueHandle_t s_q;
static sticky_t s_sticky;
static volatile bool s_sticky_on = true;
static volatile bool s_sticky_changed;

void keyboard_set_sticky(bool on)
{
	s_sticky_on = on;
	s_sticky_changed = true; /* aplicado pela tarefa do teclado */
}

bool keyboard_get_sticky(void)
{
	return s_sticky_on;
}

void keyboard_sticky_state(uint8_t *latched, uint8_t *locked)
{
	*latched = s_sticky.latched;
	*locked = s_sticky.locked;
}

#define REPEAT_DELAY_MS 450
#define REPEAT_RATE_MS  120

static bool is_mod(int r, int c, uint8_t *bit)
{
	if (r == 2 && c == 0) { *bit = MOD_FN; return true; }
	if (r == 2 && c == 1) { *bit = MOD_SHIFT; return true; }
	if (r == 3 && c == 0) { *bit = MOD_CTRL; return true; }
	if (r == 3 && c == 1) { *bit = MOD_OPT; return true; }
	if (r == 3 && c == 2) { *bit = MOD_ALT; return true; }
	return false;
}

static void scan(bool pressed[4][14])
{
	memset(pressed, 0, sizeof(bool) * 4 * 14);
	for (int i = 0; i < 8; i++) {
		gpio_set_level(PIN_KB_A0, i & 1);
		gpio_set_level(PIN_KB_A1, (i >> 1) & 1);
		gpio_set_level(PIN_KB_A2, (i >> 2) & 1);
		esp_rom_delay_us(5);
		for (int j = 0; j < 7; j++) {
			if (gpio_get_level(IN_PINS[j]) == 0) {
				int x = (i > 3) ? XMAP[j][0] : XMAP[j][1];
				int y = 3 - ((i > 3) ? (i - 4) : i);
				pressed[y][x] = true;
			}
		}
	}
}

static void emit(int r, int c, uint8_t mods, bool repeat)
{
	const keymap_t *k = &KMAP[r][c];
	key_event_t ev = { .base = k->normal, .mods = mods, .row = r, .col = c, .repeat = repeat };
	if ((mods & MOD_FN) && k->fn)
		ev.code = k->fn;
	else if (mods & MOD_SHIFT)
		ev.code = k->shift;
	else
		ev.code = k->normal;
	if (ev.code)
		xQueueSend(s_q, &ev, 0);
}

/* Modo de teste: a tarefa só copia o varrimento (sem eventos nem teclas
 * presas), para o teste do teclado das Definições. */
static volatile bool s_raw_mode;
static bool s_raw[4][14];
static volatile bool s_raw_g0;
static portMUX_TYPE s_raw_mux = portMUX_INITIALIZER_UNLOCKED;

void keyboard_raw_mode(bool on)
{
	s_raw_mode = on;
}

bool keyboard_raw(bool out[4][14])
{
	taskENTER_CRITICAL(&s_raw_mux);
	memcpy(out, s_raw, sizeof(s_raw));
	taskEXIT_CRITICAL(&s_raw_mux);
	return s_raw_g0;
}

static void kb_task(void *arg)
{
	(void)arg;
	static bool now[4][14], prev[4][14];
	TickType_t down_since = 0, last_rep = 0;
	int held_r = -1, held_c = -1;
	uint8_t held_mods = 0, phys_prev = 0;
	bool g0_prev = false;

	for (;;) {
		if (s_sticky_changed) {
			s_sticky_changed = false;
			sticky_enable(&s_sticky, s_sticky_on);
		}
		scan(now);
		uint8_t phys = 0, bit;
		if (s_raw_mode) {
			taskENTER_CRITICAL(&s_raw_mux);
			memcpy(s_raw, now, sizeof(s_raw));
			taskEXIT_CRITICAL(&s_raw_mux);
			s_raw_g0 = gpio_get_level(PIN_BTN_G0) == 0;
			/* ao voltar, nada fica "carregado" de antes */
			memcpy(prev, now, sizeof(now));
			phys_prev = 0;
			for (int r = 0; r < 4; r++)
				for (int c = 0; c < 14; c++)
					if (now[r][c] && is_mod(r, c, &bit))
						phys_prev |= bit;
			held_r = -1;
			g0_prev = true;
			vTaskDelay(pdMS_TO_TICKS(10));
			continue;
		}
		for (int r = 0; r < 4; r++)
			for (int c = 0; c < 14; c++)
				if (now[r][c] && is_mod(r, c, &bit))
					phys |= bit;

		/* modificadores carregados primeiro (podem vir com a tecla) */
		for (bit = 1; bit && bit <= MOD_OPT; bit <<= 1)
			if ((phys & bit) && !(phys_prev & bit))
				sticky_mod_down(&s_sticky, bit);

		TickType_t t = xTaskGetTickCount();
		for (int r = 0; r < 4; r++) {
			for (int c = 0; c < 14; c++) {
				uint8_t b;
				if (now[r][c] && !prev[r][c] && !is_mod(r, c, &b)) {
					held_mods = sticky_key(&s_sticky);
					emit(r, c, held_mods, false);
					held_r = r; held_c = c;
					down_since = last_rep = t;
				}
			}
		}

		/* modificadores largados: um toque prende, solta ou fixa */
		for (bit = 1; bit && bit <= MOD_OPT; bit <<= 1)
			if (!(phys & bit) && (phys_prev & bit)) {
				sticky_change_t ch = sticky_mod_up(&s_sticky, bit);
				if (ch != STICKY_NONE) {
					key_event_t ev = { .code = KEY_MODS, .base = KEY_MODS, .row = bit, .col = ch };
					xQueueSend(s_q, &ev, 0);
				}
			}
		phys_prev = phys;
		/* auto-repetição da última tecla premida */
		if (held_r >= 0) {
			if (!now[held_r][held_c]) {
				held_r = -1;
			} else if (t - down_since > pdMS_TO_TICKS(REPEAT_DELAY_MS) &&
			           t - last_rep > pdMS_TO_TICKS(REPEAT_RATE_MS)) {
				emit(held_r, held_c, held_mods, true); /* mantém os da 1.ª vez */
				last_rep = t;
			}
		}
		memcpy(prev, now, sizeof(now));

		bool g0 = gpio_get_level(PIN_BTN_G0) == 0;
		if (g0 && !g0_prev) {
			key_event_t ev = { .code = KEY_G0, .base = KEY_G0, .mods = sticky_key(&s_sticky) };
			xQueueSend(s_q, &ev, 0);
		}
		g0_prev = g0;

		vTaskDelay(pdMS_TO_TICKS(10)); /* também serve de anti-ressalto */
	}
}

void keyboard_init(void)
{
	gpio_config_t out = {
		.pin_bit_mask = (1ULL << PIN_KB_A0) | (1ULL << PIN_KB_A1) | (1ULL << PIN_KB_A2),
		.mode = GPIO_MODE_OUTPUT,
	};
	gpio_config(&out);
	uint64_t mask = 1ULL << PIN_BTN_G0;
	for (int j = 0; j < 7; j++)
		mask |= 1ULL << IN_PINS[j];
	gpio_config_t in = { .pin_bit_mask = mask, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
	gpio_config(&in);

	s_q = xQueueCreate(16, sizeof(key_event_t));
	sticky_init(&s_sticky, MOD_SHIFT | MOD_FN, s_sticky_on);
	xTaskCreatePinnedToCore(kb_task, "kb", 3072, NULL, 6, NULL, 0);
}


bool keyboard_get(key_event_t *ev, TickType_t timeout)
{
	return xQueueReceive(s_q, ev, timeout) == pdTRUE;
}
