/*
 * Vinte e um (blackjack simplificado), todo falado.
 *   C ou Espaço   pedir carta
 *   F ou Enter    ficar (a banca joga)
 *   R             repetir a situação
 *   S             saldo de fichas
 *   Enter/Espaço  nova ronda, depois de uma ronda acabar
 *   ` ou Backspace  sair
 * Aposta fixa de 10 fichas; começa com 100. Um "vinte e um" com as duas
 * primeiras cartas paga 3 para 2. A banca pede carta até ter 17 ou mais.
 * As fichas ficam guardadas.
 */
#include "games.h"
#include <stdio.h>
#include <string.h>
#include "esp_random.h"
#include "nvs.h"
#include "audio.h"
#include "tts.h"
#include "ui.h"

#define BET 10
#define START_CHIPS 100

static const char *HELP =
	"Vinte e um. C ou espaço: pedir carta. F ou Enter: ficar, e a banca joga. "
	"R: repetir a situação. S: fichas. Quando a ronda acaba, Enter ou espaço começa outra. "
	"Acento grave: sair. Ganha quem chegar mais perto de 21 sem passar. "
	"Figuras valem 10, o ás vale 1 ou 11. A banca pede carta até ter 17.";

static const char *RANK_SPOKEN[] = { "", "Ás", "Dois", "Três", "Quatro", "Cinco", "Seis", "Sete",
                                     "Oito", "Nove", "Dez", "Valete", "Dama", "Rei" };
static const char *RANK_SHORT[] = { "", "A", "2", "3", "4", "5", "6", "7", "8", "9", "10", "V", "D", "R" };
static const char *SUIT[] = { "copas", "ouros", "espadas", "paus" };

typedef struct {
	uint8_t c[12];
	int n;
} hand_t;

static uint8_t s_deck[52];
static int s_top;
static int s_chips;

static int rank(uint8_t c) { return c % 13 + 1; }
static int suit(uint8_t c) { return c / 13; }

static void shuffle(void)
{
	for (int i = 0; i < 52; i++)
		s_deck[i] = i;
	for (int i = 51; i > 0; i--) {
		int j = esp_random() % (i + 1);
		uint8_t t = s_deck[i];
		s_deck[i] = s_deck[j];
		s_deck[j] = t;
	}
	s_top = 0;
}

static uint8_t deal(hand_t *h)
{
	uint8_t c = s_deck[s_top++];
	h->c[h->n++] = c;
	return c;
}

/* Total da mão; *soft = um ás conta 11. */
static int total(const hand_t *h, bool *soft)
{
	int t = 0, aces = 0;
	for (int i = 0; i < h->n; i++) {
		int r = rank(h->c[i]);
		t += r >= 10 ? 10 : r;
		if (r == 1) aces++;
	}
	bool s = false;
	if (aces && t + 10 <= 21) {
		t += 10;
		s = true;
	}
	if (soft) *soft = s;
	return t;
}

static void card_spoken(uint8_t c, char *b, size_t cap)
{
	snprintf(b, cap, "%s de %s", RANK_SPOKEN[rank(c)], SUIT[suit(c)]);
}

static void hand_spoken(const hand_t *h, int from, char *b, size_t cap)
{
	b[0] = 0;
	for (int i = from; i < h->n; i++) {
		char one[32];
		card_spoken(h->c[i], one, sizeof(one));
		size_t l = strlen(b);
		snprintf(b + l, cap - l, "%s%s", i == from ? "" : (i == h->n - 1 ? " e " : ", "), one);
	}
}

static void total_spoken(const hand_t *h, char *b, size_t cap) /* cap >= 16 */
{
	bool soft;
	int t = total(h, &soft); /* 4..30 */
	if (soft && t != 21)
		snprintf(b, cap, "%d ou %d", t, t - 10);
	else
		snprintf(b, cap, "%d", t);
}

/* Ex.: "Você 14: 7e 5e 2e" (o total primeiro, para se ver em letra grande). */
static void hand_short(const char *who, const hand_t *h, bool hide_second, char *b, size_t cap)
{
	if (hide_second)
		snprintf(b, cap, "%s:", who);
	else
		snprintf(b, cap, "%s %d:", who, total(h, NULL));
	for (int i = 0; i < h->n; i++) {
		size_t l = strlen(b);
		if (hide_second && i == 1)
			snprintf(b + l, cap - l, " ?");
		else
			snprintf(b + l, cap - l, " %s%c", RANK_SHORT[rank(h->c[i])], SUIT[suit(h->c[i])][0]);
	}
}

/* ---------------- fichas guardadas ---------------- */

static void chips_load(void)
{
	nvs_handle_t h;
	int32_t v = START_CHIPS;
	if (nvs_open("jogos", NVS_READONLY, &h) == ESP_OK) {
		nvs_get_i32(h, "fichas21", &v);
		nvs_close(h);
	}
	s_chips = v;
}

static void chips_save(void)
{
	nvs_handle_t h;
	if (nvs_open("jogos", NVS_READWRITE, &h) == ESP_OK) {
		nvs_set_i32(h, "fichas21", s_chips);
		nvs_commit(h);
		nvs_close(h);
	}
}

/* ---------------- ecrã ---------------- */

static hand_t s_me, s_bank;
static bool s_over;
static char s_msg[96];

static void draw(void)
{
	char t[64];
	ui_clear();
	hand_short("Banca", &s_bank, !s_over, t, sizeof(t));
	ui_row(0, t, false);
	hand_short("Você", &s_me, false, t, sizeof(t));
	ui_row(1, t, true);
	int r = 2;
	if (ui_rows() > 3) {
		snprintf(t, sizeof(t), "Fichas: %d  Aposta: %d", s_chips, BET);
		ui_row(r++, t, false);
	}
	ui_wrapped(s_msg, r);
}

static void say_state(bool interrupt)
{
	char cards[160], tot[16], bank[32];
	hand_spoken(&s_me, 0, cards, sizeof(cards));
	total_spoken(&s_me, tot, sizeof(tot));
	card_spoken(s_bank.c[0], bank, sizeof(bank));
	if (s_over) {
		char bc[160], bt[32];
		hand_spoken(&s_bank, 0, bc, sizeof(bc));
		total_spoken(&s_bank, bt, sizeof(bt));
		tts_sayf(interrupt, "As suas cartas: %s, %s. A banca: %s, %s. %s", cards, tot, bc, bt, s_msg);
	} else {
		tts_sayf(interrupt, "As suas cartas: %s, %s. A banca mostra %s.", cards, tot, bank);
	}
	ui_set_where("Você tem %s, a banca mostra %s.", tot, bank);
}

/* ---------------- ronda ---------------- */

static void finish(int result, bool natural, const char *why)
{
	/* result: 1 ganha, 0 empate, -1 perde */
	int win = result > 0 ? (natural ? BET * 3 / 2 : BET) : result < 0 ? -BET : 0;
	s_chips += win;
	s_over = true;
	if (result > 0) {
		audio_beep(784, 80);
		audio_beep(1047, 120);
		snprintf(s_msg, sizeof(s_msg), "%s Ganhou %d fichas. Tem %d.", why, win, s_chips);
	} else if (result < 0) {
		audio_beep(330, 80);
		audio_beep(220, 160);
		snprintf(s_msg, sizeof(s_msg), "%s Perdeu %d fichas. Tem %d.", why, BET, s_chips);
	} else {
		snprintf(s_msg, sizeof(s_msg), "%s Empate. Tem %d fichas.", why, s_chips);
	}
	if (s_chips < BET) {
		size_t l = strlen(s_msg);
		snprintf(s_msg + l, sizeof(s_msg) - l, " Sem fichas: recomeça com %d.", START_CHIPS);
		s_chips = START_CHIPS;
	}
	chips_save();
	draw();
}

static void bank_plays(void)
{
	char bc[160], bt[32];
	hand_spoken(&s_bank, 0, bc, sizeof(bc));
	total_spoken(&s_bank, bt, sizeof(bt));
	tts_sayf(true, "A banca tem %s, %s.", bc, bt);
	while (total(&s_bank, NULL) < 17) {
		char c[32];
		card_spoken(deal(&s_bank), c, sizeof(c));
		tts_sayf(false, "Tira %s, %d.", c, total(&s_bank, NULL));
	}
	int b = total(&s_bank, NULL), m = total(&s_me, NULL);
	char why[48];
	if (b > 21) {
		snprintf(why, sizeof(why), "A banca rebentou com %d.", b);
		finish(1, false, why);
	} else if (m > b) {
		snprintf(why, sizeof(why), "%d contra %d.", m, b);
		finish(1, false, why);
	} else if (m < b) {
		snprintf(why, sizeof(why), "%d contra %d.", m, b);
		finish(-1, false, why);
	} else {
		snprintf(why, sizeof(why), "%d contra %d.", m, b);
		finish(0, false, why);
	}
	tts_say(s_msg, false);
}

static void new_round(bool interrupt)
{
	shuffle();
	memset(&s_me, 0, sizeof(s_me));
	memset(&s_bank, 0, sizeof(s_bank));
	s_over = false;
	s_msg[0] = 0;
	deal(&s_me);
	deal(&s_bank);
	deal(&s_me);
	deal(&s_bank);
	snprintf(s_msg, sizeof(s_msg), "C: carta  F: ficar");
	draw();
	tts_sayf(interrupt, "Aposta de %d fichas.", BET);
	say_state(false);

	bool me21 = total(&s_me, NULL) == 21, bank21 = total(&s_bank, NULL) == 21;
	if (me21 || bank21) {
		if (me21 && bank21)
			finish(0, false, "Os dois têm vinte e um.");
		else if (me21)
			finish(1, true, "Vinte e um!");
		else
			finish(-1, false, "A banca tem vinte e um.");
		char bc[160];
		hand_spoken(&s_bank, 0, bc, sizeof(bc));
		tts_sayf(false, "A banca: %s. %s", bc, s_msg);
	}
}

void game_21(void)
{
	chips_load();
	ui_set_title("Vinte e um");
	tts_sayf(true, "Vinte e um. Tem %d fichas. Tab para ajuda.", s_chips);
	new_round(false);

	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		ui_result_t g = ui_key(&k, HELP, true);
		if (g == UI_HOME)
			return;
		if (g == UI_REDRAW) {
			draw();
			continue;
		}
		if (g == UI_HANDLED || (k.mods & (MOD_CTRL | MOD_ALT)))
			continue;
		uint16_t c = k.base;
		if (c == '`' || c == KEY_BACKSPACE) {
			tts_sayf(true, "Fica com %d fichas.", s_chips);
			return;
		} else if (c == 'r') {
			say_state(true);
		} else if (c == 's') {
			tts_sayf(true, "%d fichas.", s_chips);
		} else if (s_over) {
			if (c == KEY_ENTER || c == ' ' || c == 'c' || c == 'f')
				new_round(true);
		} else if (c == 'c' || c == ' ') {
			char cc[32];
			card_spoken(deal(&s_me), cc, sizeof(cc));
			int t = total(&s_me, NULL);
			draw();
			if (t > 21) {
				char why[64];
				snprintf(why, sizeof(why), "%s, %d. Rebentou.", cc, t);
				finish(-1, false, why);
				tts_say(s_msg, true);
			} else {
				char tot[32];
				total_spoken(&s_me, tot, sizeof(tot));
				tts_sayf(true, "%s. Total %s.", cc, tot);
				ui_set_where("Você tem %s.", tot);
				if (t == 21)
					bank_plays(); /* com 21 não há mais nada a pedir */
			}
		} else if (c == 'f' || c == KEY_ENTER) {
			bank_plays();
		}
	}
}
