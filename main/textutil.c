#include "textutil.h"
#include <ctype.h>
#include <string.h>
#include <strings.h>

bool text_is_utf8(const char *str, size_t n)
{
	const unsigned char *s = (const unsigned char *)str;
	size_t i = 0;
	while (i < n) {
		unsigned char c = s[i];
		int len = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
		if (len == 0 || (len == 2 && c < 0xC2))
			return false;
		if (i + len > n)
			return true; /* sequência cortada no fim do bloco */
		for (int k = 1; k < len; k++)
			if ((s[i + k] & 0xC0) != 0x80)
				return false;
		i += len;
	}
	return true;
}

static size_t space_len(const unsigned char *s, size_t n, bool latin1)
{
	if (n >= 1 && (s[0] == ' ' || s[0] == '\t' || s[0] == '\r' || s[0] == '\n' || s[0] == '\f' || s[0] == '\v'))
		return 1;
	if (latin1 && n >= 1 && s[0] == 0xA0)
		return 1;
	if (!latin1 && n >= 2 && s[0] == 0xC2 && s[1] == 0xA0)
		return 2;
	if (!latin1 && n >= 3 && s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF)
		return 3; /* BOM */
	return 0;
}

size_t text_skip_space(const char *str, size_t n, bool latin1)
{
	const unsigned char *s = (const unsigned char *)str;
	size_t i = 0, k;
	while (i < n && (k = space_len(s + i, n - i, latin1)) > 0)
		i += k;
	return i;
}

bool text_is_par_break(const char *s, size_t n, size_t k)
{
	/* linha seguinte vazia? */
	size_t j = k + 1;
	while (j < n && (s[j] == ' ' || s[j] == '\t' || s[j] == '\r'))
		j++;
	if (j < n && s[j] == '\n')
		return true;
	/* linha actual termina em pontuação final? */
	size_t i = k;
	while (i > 0 && (s[i - 1] == ' ' || s[i - 1] == '\t' || s[i - 1] == '\r'))
		i--;
	if (i == 0 || s[i - 1] == '\n')
		return true; /* linha vazia */
	/* ignorar aspas/parênteses de fecho: ...fim." */
	while (i > 1 && (s[i - 1] == '"' || s[i - 1] == ')' || s[i - 1] == '\''))
		i--;
	unsigned char c = s[i - 1];
	if (c == '.' || c == '!' || c == '?' || c == ':')
		return true;
	/* » (UTF-8 C2 BB ou Latin-1 BB) e … (E2 80 A6) */
	if (c == 0xBB || (c == 0xA6 && i >= 3 && (unsigned char)s[i - 3] == 0xE2))
		return true;
	return false;
}

/* Abreviaturas comuns em português que não terminam frases. */
static const char *const ABREV[] = {
	"sr", "sra", "srs", "dr", "dra", "drs", "prof", "profa", "eng", "enga", "arq",
	"exmo", "exma", "ilmo", "ilma", "av", "n", "nº", "p", "pp", "pág", "págs",
	"cap", "vol", "ed", "fig", "tel", "ex", "obs", "cf", "séc",
	"jan", "fev", "abr", "jun", "jul", "ago", "nov", "dez", "sto", "sta",
};

static bool is_abbrev(const char *s, size_t dot, bool latin1)
{
	size_t b = dot;
	while (b > 0 && (isalpha((unsigned char)s[b - 1]) || (unsigned char)s[b - 1] >= 0x80))
		b--;
	size_t len = dot - b;
	if (len == 0 || len > 6)
		return false;
	char tmp[16];
	if (latin1) { /* comparar sempre em UTF-8 */
		text_to_speech(s + b, len, true, tmp, sizeof(tmp));
		s = tmp;
		b = 0;
		len = strlen(tmp);
	}
	for (size_t i = 0; i < sizeof(ABREV) / sizeof(ABREV[0]); i++)
		if (strlen(ABREV[i]) == len && strncasecmp(s + b, ABREV[i], len) == 0)
			return true;
	return false;
}

static bool is_closer(unsigned char c)
{
	return c == '"' || c == '\'' || c == ')' || c == ']' || c == 0xBB;
}

size_t text_segment(const char *str, size_t n, bool eof, bool latin1, bool *par)
{
	const unsigned char *s = (const unsigned char *)str;
	size_t last_space = 0;
	*par = false;
	for (size_t i = 0; i < n; i++) {
		unsigned char c = s[i];
		if (c == '\n') {
			if (text_is_par_break(str, n, i)) {
				*par = true;
				return i;
			}
			last_space = i;
			continue;
		}
		if (c == ' ' || c == '\t')
			last_space = i;
		bool term = c == '.' || c == '!' || c == '?' ||
		            (c == 0xA6 && i >= 2 && s[i - 2] == 0xE2 && s[i - 1] == 0x80) || /* … */
		            (latin1 && c == 0x85);                                          /* … CP1252 */
		if (term) {
			size_t j = i + 1;
			while (j < n && (s[j] == '.' || s[j] == '!' || s[j] == '?'))
				j++;
			while (j < n && is_closer(s[j]))
				j++;
			if (!latin1 && j + 1 < n && s[j] == 0xC2 && s[j + 1] == 0xBB)
				j += 2; /* » */
			if (j >= n) {
				if (eof)
					return n;
				if (n < SEG_MAX)
					return 0; /* pedir mais dados */
			}
			if (j < n && space_len(s + j, n - j, latin1) && !(c == '.' && is_abbrev(str, i, latin1))) {
				/* a frase termina; o espaço a seguir contém fim de parágrafo? */
				for (size_t w = j; w < n && space_len(s + w, n - w, latin1); w++)
					if (s[w] == '\n' && text_is_par_break(str, n, w)) {
						*par = true;
						break;
					}
				return j;
			}
		}
		if (i >= SEG_MAX) {
			/* frase demasiado longa: cortar no último espaço */
			size_t cut = last_space > SEG_MAX / 3 ? last_space : i;
			while (cut > 0 && (s[cut] & 0xC0) == 0x80)
				cut--; /* não partir caracteres UTF-8 */
			return cut;
		}
	}
	return eof ? n : 0;
}

/* CP1252 0x80-0x9F -> Unicode */
static const unsigned short CP1252[32] = {
	0x20AC, 0x20, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x20, 0x017D, 0x20,
	0x20, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x20, 0x017E, 0x0178,
};

void text_to_speech(const char *str, size_t n, bool latin1, char *out, size_t cap)
{
	const unsigned char *s = (const unsigned char *)str;
	size_t o = 0;
	for (size_t i = 0; i < n && o + 4 < cap; i++) {
		unsigned c = s[i];
		if (c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\v') {
			if (o > 0 && out[o - 1] != ' ')
				out[o++] = ' ';
			continue;
		}
		if (!latin1 || c < 0x80) {
			out[o++] = (char)c;
			continue;
		}
		unsigned cp = (c >= 0x80 && c < 0xA0) ? CP1252[c - 0x80] : c;
		if (cp < 0x800) {
			out[o++] = (char)(0xC0 | (cp >> 6));
			out[o++] = (char)(0x80 | (cp & 0x3F));
		} else {
			out[o++] = (char)(0xE0 | (cp >> 12));
			out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
			out[o++] = (char)(0x80 | (cp & 0x3F));
		}
	}
	out[o] = '\0';
}
