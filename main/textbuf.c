#include "textbuf.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

size_t utf8_len(unsigned char c)
{
	return c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
}

static size_t prev_char(const textbuf_t *t, size_t p)
{
	if (p == 0) return 0;
	p--;
	while (p > 0 && ((unsigned char)t->s[p] & 0xC0) == 0x80) p--;
	return p;
}

static size_t next_char(const textbuf_t *t, size_t p)
{
	if (p >= t->len) return t->len;
	p += utf8_len((unsigned char)t->s[p]);
	return p > t->len ? t->len : p;
}

/* letras e algarismos (os bytes UTF-8 acima de 0x7F contam como letras) */
static bool is_word(unsigned char c)
{
	return c >= 0x80 || isalnum(c) || c == '_' || c == '\'' ;
}

static void acc_reset(textbuf_t *t)
{
	t->acc_base = 0;
}

bool tb_init(textbuf_t *t, size_t cap)
{
	memset(t, 0, sizeof(*t));
	t->s = malloc(cap);
	if (!t->s) return false;
	t->cap = cap;
	t->s[0] = 0;
	return true;
}

void tb_free(textbuf_t *t)
{
	free(t->s);
	memset(t, 0, sizeof(*t));
}

bool tb_set(textbuf_t *t, const char *text, size_t n)
{
	if (n + 1 > t->cap) return false;
	memcpy(t->s, text, n);
	t->s[n] = 0;
	t->len = t->cur = n;
	t->modified = false;
	acc_reset(t);
	return true;
}

bool tb_insert(textbuf_t *t, const char *u, size_t n)
{
	if (t->len + n + 1 > t->cap) return false;
	memmove(t->s + t->cur + n, t->s + t->cur, t->len - t->cur + 1);
	memcpy(t->s + t->cur, u, n);
	t->len += n;
	t->cur += n;
	t->modified = true;
	acc_reset(t);
	return true;
}

static void remove_range(textbuf_t *t, size_t a, size_t b, char out[8])
{
	size_t n = b - a;
	if (out) {
		size_t k = n < 7 ? n : 7;
		memcpy(out, t->s + a, k);
		out[k] = 0;
	}
	memmove(t->s + a, t->s + b, t->len - b + 1);
	t->len -= n;
	t->cur = a;
	t->modified = true;
	acc_reset(t);
}

bool tb_backspace(textbuf_t *t, char out[8])
{
	if (t->cur == 0) return false;
	remove_range(t, prev_char(t, t->cur), t->cur, out);
	return true;
}

bool tb_delete(textbuf_t *t, char out[8])
{
	if (t->cur >= t->len) return false;
	remove_range(t, t->cur, next_char(t, t->cur), out);
	return true;
}

bool tb_left(textbuf_t *t)
{
	acc_reset(t);
	if (t->cur == 0) return false;
	t->cur = prev_char(t, t->cur);
	return true;
}

bool tb_right(textbuf_t *t)
{
	acc_reset(t);
	if (t->cur >= t->len) return false;
	t->cur = next_char(t, t->cur);
	return true;
}

bool tb_word_left(textbuf_t *t)
{
	acc_reset(t);
	if (t->cur == 0) return false;
	size_t p = t->cur;
	/* recuar sobre o que não é palavra, depois sobre a palavra */
	while (p > 0 && !is_word((unsigned char)t->s[prev_char(t, p)])) p = prev_char(t, p);
	while (p > 0 && is_word((unsigned char)t->s[prev_char(t, p)])) p = prev_char(t, p);
	t->cur = p;
	return true;
}

bool tb_word_right(textbuf_t *t)
{
	acc_reset(t);
	if (t->cur >= t->len) return false;
	size_t p = t->cur;
	/* passar a palavra actual, depois o que a separa da seguinte */
	while (p < t->len && is_word((unsigned char)t->s[p])) p = next_char(t, p);
	while (p < t->len && !is_word((unsigned char)t->s[p])) p = next_char(t, p);
	t->cur = p;
	return true;
}

void tb_line_at(const textbuf_t *t, size_t pos, size_t *start, size_t *end)
{
	size_t a = pos, b = pos;
	while (a > 0 && t->s[a - 1] != '\n') a--;
	while (b < t->len && t->s[b] != '\n') b++;
	*start = a;
	*end = b;
}

static int col_of(const textbuf_t *t, size_t start, size_t pos)
{
	int c = 0;
	for (size_t p = start; p < pos; p = next_char(t, p)) c++;
	return c;
}

static size_t pos_at_col(const textbuf_t *t, size_t start, size_t end, int col)
{
	size_t p = start;
	while (col-- > 0 && p < end) p = next_char(t, p);
	return p;
}

bool tb_up(textbuf_t *t)
{
	acc_reset(t);
	size_t a, b;
	tb_line_at(t, t->cur, &a, &b);
	if (a == 0) return false;
	int col = col_of(t, a, t->cur);
	size_t pa, pb;
	tb_line_at(t, a - 1, &pa, &pb);
	t->cur = pos_at_col(t, pa, pb, col);
	return true;
}

bool tb_down(textbuf_t *t)
{
	acc_reset(t);
	size_t a, b;
	tb_line_at(t, t->cur, &a, &b);
	if (b >= t->len) return false;
	int col = col_of(t, a, t->cur);
	size_t na, nb;
	tb_line_at(t, b + 1, &na, &nb);
	t->cur = pos_at_col(t, na, nb, col);
	return true;
}

bool tb_line_start(textbuf_t *t)
{
	acc_reset(t);
	size_t a, b;
	tb_line_at(t, t->cur, &a, &b);
	if (t->cur == a) return false;
	t->cur = a;
	return true;
}

bool tb_line_end(textbuf_t *t)
{
	acc_reset(t);
	size_t a, b;
	tb_line_at(t, t->cur, &a, &b);
	if (t->cur == b) return false;
	t->cur = b;
	return true;
}

bool tb_home(textbuf_t *t)
{
	acc_reset(t);
	if (t->cur == 0) return false;
	t->cur = 0;
	return true;
}

bool tb_end(textbuf_t *t)
{
	acc_reset(t);
	if (t->cur == t->len) return false;
	t->cur = t->len;
	return true;
}

void tb_char_at(const textbuf_t *t, char out[8])
{
	size_t n = t->cur < t->len ? utf8_len((unsigned char)t->s[t->cur]) : 0;
	if (t->cur + n > t->len) n = t->len - t->cur;
	memcpy(out, t->s + t->cur, n);
	out[n] = 0;
}

static size_t copy_out(const textbuf_t *t, size_t a, size_t b, char *out, size_t cap)
{
	size_t n = b - a;
	if (n >= cap) n = cap - 1;
	memcpy(out, t->s + a, n);
	out[n] = 0;
	return n;
}

size_t tb_word_at(const textbuf_t *t, char *out, size_t cap)
{
	size_t a = t->cur, b = t->cur;
	while (a > 0 && is_word((unsigned char)t->s[prev_char(t, a)])) a = prev_char(t, a);
	while (b < t->len && is_word((unsigned char)t->s[b])) b = next_char(t, b);
	return copy_out(t, a, b, out, cap);
}

size_t tb_word_before(const textbuf_t *t, char *out, size_t cap)
{
	size_t b = t->cur;
	/* saltar o separador acabado de escrever */
	if (b > 0 && !is_word((unsigned char)t->s[prev_char(t, b)])) b = prev_char(t, b);
	size_t a = b;
	while (a > 0 && is_word((unsigned char)t->s[prev_char(t, a)])) a = prev_char(t, a);
	return copy_out(t, a, b, out, cap);
}

void tb_position(const textbuf_t *t, int *line, int *col, int *lines)
{
	int l = 1, n = 1;
	for (size_t p = 0; p < t->len; p++)
		if (t->s[p] == '\n') {
			n++;
			if (p < t->cur) l++;
		}
	size_t a, b;
	tb_line_at(t, t->cur, &a, &b);
	*line = l;
	*col = col_of(t, a, t->cur) + 1;
	*lines = n;
}

/* Variantes de cada letra, em minúsculas e maiúsculas (UTF-8). */
static const struct {
	char base;
	const char *lo[5], *up[5];
} ACC[] = {
	{ 'a', { "á", "à", "â", "ã" }, { "Á", "À", "Â", "Ã" } },
	{ 'e', { "é", "ê", "è" }, { "É", "Ê", "È" } },
	{ 'i', { "í", "ì", "î" }, { "Í", "Ì", "Î" } },
	{ 'o', { "ó", "ô", "õ", "ò" }, { "Ó", "Ô", "Õ", "Ò" } },
	{ 'u', { "ú", "ü", "ù" }, { "Ú", "Ü", "Ù" } },
	{ 'c', { "ç" }, { "Ç" } },
	{ 'n', { "ñ" }, { "Ñ" } },
};

bool tb_accent(textbuf_t *t, char base, bool upper, char out[8])
{
	base = tolower((unsigned char)base);
	int k = -1;
	for (size_t i = 0; i < sizeof(ACC) / sizeof(ACC[0]); i++)
		if (ACC[i].base == base) k = i;
	if (k < 0) return false;
	int nvar = 0;
	while (nvar < 5 && ACC[k].lo[nvar]) nvar++;
	bool again = t->acc_base == base && t->acc_end == t->cur && t->cur > 0;
	int idx = again ? t->acc_idx + 1 : 0;
	if (again)
		remove_range(t, prev_char(t, t->cur), t->cur, NULL);
	const char *v;
	char plain[2] = { upper ? (char)toupper((unsigned char)base) : base, 0 };
	if (idx >= nvar) {
		/* depois da última variante, volta à letra sem acento */
		v = plain;
		idx = -1;
	} else {
		v = upper ? ACC[k].up[idx] : ACC[k].lo[idx];
	}
	if (!tb_insert(t, v, strlen(v)))
		return false;
	t->acc_base = base;
	t->acc_idx = idx;
	t->acc_end = t->cur;
	snprintf(out, 8, "%s", v);
	return true;
}
