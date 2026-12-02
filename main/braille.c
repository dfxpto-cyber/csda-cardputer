#include "braille.h"
#include <stdio.h>
#include <string.h>

/* pontos escritos como na grafia: 1245 = pontos 1, 2, 4 e 5 */
#define D(n) ((uint8_t)dots_of(n))
static unsigned dots_of(unsigned n)
{
	unsigned m = 0;
	for (; n; n /= 10)
		m |= 1u << (n % 10 - 1);
	return m;
}

typedef struct {
	unsigned cell;      /* pontos em decimal, como na grafia */
	const char *lower, *upper;
} cell_t;

static const cell_t CELLS[] = {
	/* letras */
	{ 1, "a", "A" }, { 12, "b", "B" }, { 14, "c", "C" }, { 145, "d", "D" }, { 15, "e", "E" },
	{ 124, "f", "F" }, { 1245, "g", "G" }, { 125, "h", "H" }, { 24, "i", "I" }, { 245, "j", "J" },
	{ 13, "k", "K" }, { 123, "l", "L" }, { 134, "m", "M" }, { 1345, "n", "N" }, { 135, "o", "O" },
	{ 1234, "p", "P" }, { 12345, "q", "Q" }, { 1235, "r", "R" }, { 234, "s", "S" }, { 2345, "t", "T" },
	{ 136, "u", "U" }, { 1236, "v", "V" }, { 2456, "w", "W" }, { 1346, "x", "X" }, { 13456, "y", "Y" },
	{ 1356, "z", "Z" },
	/* vogais acentuadas e cê cedilhado (grafia portuguesa) */
	{ 12356, "á", "Á" }, { 123456, "é", "É" }, { 34, "í", "Í" }, { 346, "ó", "Ó" }, { 23456, "ú", "Ú" },
	{ 1246, "à", "À" }, { 16, "â", "Â" }, { 126, "ê", "Ê" }, { 1456, "ô", "Ô" }, { 345, "ã", "Ã" },
	{ 246, "õ", "Õ" }, { 12346, "ç", "Ç" }, { 1256, "ü", "Ü" }, { 2346, "è", "È" },
	/* pontuação */
	{ 2, ",", "," }, { 23, ";", ";" }, { 25, ":", ":" }, { 3, ".", "." }, { 26, "?", "?" },
	{ 235, "!", "!" }, { 36, "-", "-" }, { 236, "\"", "\"" }, { 35, "*", "*" },
};
#define N_CELLS (sizeof(CELLS) / sizeof(CELLS[0]))

static const cell_t *find(uint8_t dots)
{
	for (size_t i = 0; i < N_CELLS; i++)
		if (D(CELLS[i].cell) == dots)
			return &CELLS[i];
	return NULL;
}

void braille_reset(braille_t *b)
{
	memset(b, 0, sizeof(*b));
}

int braille_key_dot(char key)
{
	switch (key) {
	case '-': return 1;
	case '[': return 2;
	case ';': return 3;
	case '=': return 4;
	case ']': return 5;
	case '\'': return 6;
	default: return 0;
	}
}

bool braille_toggle(braille_t *b, int dot)
{
	if (dot < 1 || dot > 6)
		return false;
	b->dots ^= (uint8_t)(1u << (dot - 1));
	return b->dots & (1u << (dot - 1));
}

const char *braille_cell_char(uint8_t dots)
{
	const cell_t *c = find(dots);
	return c ? c->lower : NULL;
}

void braille_space(braille_t *b)
{
	b->dots = 0;
	b->number = false;
	b->caps = 0;
	b->cap_sign = false;
}

braille_res_t braille_commit(braille_t *b, char out[8])
{
	uint8_t d = b->dots;
	b->dots = 0;
	out[0] = 0;
	if (!d)
		return BR_NONE;
	bool was_cap_sign = b->cap_sign;
	b->cap_sign = false;

	if (d == D(3456)) {
		b->number = true;
		return BR_NUMBER;
	}
	if (d == D(46)) {
		if (was_cap_sign) {
			b->caps = 2;
			return BR_CAPS_WORD;
		}
		b->caps = 1;
		b->cap_sign = true;
		return BR_CAP;
	}
	if (d == D(56)) {
		b->number = false;
		return BR_LETTERS;
	}
	if (b->number) {
		/* a a j dão 1 a 0; vírgula (2) e ponto (3) continuam o número */
		static const unsigned DIG[10] = { 245, 1, 12, 14, 145, 15, 124, 1245, 125, 24 };
		for (int i = 0; i < 10; i++)
			if (d == D(DIG[i])) {
				out[0] = (char)('0' + i);
				out[1] = 0;
				return BR_TEXT;
			}
		if (d == D(2) || d == D(3)) {
			snprintf(out, 8, "%s", d == D(2) ? "," : ".");
			return BR_TEXT;
		}
		b->number = false; /* outra célula: acabou o número */
	}
	const cell_t *c = find(d);
	if (!c)
		return BR_UNKNOWN;
	bool upper = b->caps != 0;
	if (b->caps == 1)
		b->caps = 0;
	snprintf(out, 8, "%s", upper ? c->upper : c->lower);
	return BR_TEXT;
}

void braille_dots_text(uint8_t dots, char *out, size_t cap)
{
	int n = 0, list[6];
	for (int i = 0; i < 6; i++)
		if (dots & (1u << i))
			list[n++] = i + 1;
	if (!n) {
		snprintf(out, cap, "nenhum ponto");
		return;
	}
	size_t len = (size_t)snprintf(out, cap, n == 1 ? "ponto %d" : "pontos %d", list[0]);
	for (int i = 1; i < n && len < cap; i++)
		len += (size_t)snprintf(out + len, cap - len, i == n - 1 ? " e %d" : ", %d", list[i]);
}
