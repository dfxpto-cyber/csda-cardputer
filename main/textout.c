/* Saída de texto dos conversores, caracteres e entidades (conv_int.h). */
#include "conv_int.h"
#include <stdlib.h>
#include <string.h>

/* ---------------- saída ---------------- */

static void raw(tout_t *o, const char *p, size_t n)
{
	while (n) {
		if (o->bn == sizeof(o->buf)) {
			if (fwrite(o->buf, 1, o->bn, o->f) != o->bn)
				o->err = true;
			o->bn = 0;
		}
		size_t k = sizeof(o->buf) - o->bn;
		if (k > n) k = n;
		memcpy(o->buf + o->bn, p, k);
		o->bn += k;
		o->off += (uint32_t)k;
		p += k;
		n -= k;
	}
}

static void mark(tout_t *o)
{
	if (o->par_marked)
		return;
	o->par_marked = true;
	if (!o->idx)
		return;
	uint8_t b[4] = { (uint8_t)o->par_start, (uint8_t)(o->par_start >> 8),
	                 (uint8_t)(o->par_start >> 16), (uint8_t)(o->par_start >> 24) };
	if (fwrite(b, 1, 4, o->idx) != 4)
		o->err = true;
	o->heads++;
}

void to_init(tout_t *o, FILE *f, FILE *idx)
{
	memset(o, 0, sizeof(*o));
	o->f = f;
	o->idx = idx;
}

static bool is_space(uint32_t cp)
{
	return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' || cp == '\v' ||
	       cp == 0xA0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x205F ||
	       cp == 0x3000 || cp == 0x2028 || cp == 0x2029;
}

static bool is_invisible(uint32_t cp)
{
	return cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp < 0xA0) || cp == 0xAD ||
	       (cp >= 0x200B && cp <= 0x200F) || cp == 0x2060 || cp == 0xFEFF ||
	       (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF || (cp >= 0xE000 && cp <= 0xF8FF) ||
	       cp == 0xFFFE || cp == 0xFFFF || cp == 0xFFFC;
}

void to_cp(tout_t *o, uint32_t cp)
{
	if (is_space(cp)) {
		to_space(o);
		return;
	}
	if (is_invisible(cp))
		return;
	if (!o->par_has_text) {
		if (o->off)
			raw(o, "\n\n", 2);
		o->par_start = o->off;
		o->par_has_text = true;
		o->par_marked = false;
		if (o->par_heading)
			mark(o);
	} else if (o->pend == 3) {
		raw(o, "\n\n", 2);
	} else if (o->pend == 2) {
		raw(o, "\n", 1);
	} else if (o->pend == 1) {
		raw(o, " ", 1);
	}
	o->pend = 0;
	char b[4];
	size_t n;
	if (cp < 0x80) {
		b[0] = (char)cp;
		n = 1;
	} else if (cp < 0x800) {
		b[0] = (char)(0xC0 | (cp >> 6));
		b[1] = (char)(0x80 | (cp & 0x3F));
		n = 2;
	} else if (cp < 0x10000) {
		b[0] = (char)(0xE0 | (cp >> 12));
		b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
		b[2] = (char)(0x80 | (cp & 0x3F));
		n = 3;
	} else {
		b[0] = (char)(0xF0 | (cp >> 18));
		b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
		b[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
		b[3] = (char)(0x80 | (cp & 0x3F));
		n = 4;
	}
	raw(o, b, n);
	o->chars++;
}

void to_str(tout_t *o, const char *s)
{
	u8dec_t d = { 0 };
	for (; *s; s++) {
		int32_t cp = u8_feed(&d, (uint8_t)*s);
		if (cp >= 0)
			to_cp(o, (uint32_t)cp);
	}
}

void to_space(tout_t *o)
{
	if (o->par_has_text && o->pend < 1)
		o->pend = 1;
}

void to_break(tout_t *o)
{
	if (o->par_has_text && o->pend < 2)
		o->pend = 2;
}

void to_par(tout_t *o)
{
	o->par_has_text = false;
	o->par_heading = false;
	o->pend = 0;
}

void to_heading(tout_t *o)
{
	o->par_heading = true;
	if (o->par_has_text)
		mark(o);
}

bool to_finish(tout_t *o)
{
	if (o->bn) {
		raw(o, "\n", 1);
		if (fwrite(o->buf, 1, o->bn, o->f) != o->bn)
			o->err = true;
		o->bn = 0;
	}
	if (fflush(o->f) != 0)
		o->err = true;
	if (o->idx && fflush(o->idx) != 0)
		o->err = true;
	return !o->err;
}

/* ---------------- caracteres ---------------- */

static const uint16_t W1252[32] = {
	0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
	0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178,
};

uint32_t cp1252(uint8_t b)
{
	if (b >= 0x80 && b < 0xA0)
		return W1252[b - 0x80];
	return b;
}

int32_t u8_feed(u8dec_t *d, uint8_t b)
{
	if (d->latin1)
		return (int32_t)cp1252(b);
	if (d->need) {
		if ((b & 0xC0) == 0x80) {
			d->cp = (d->cp << 6) | (b & 0x3F);
			if (--d->need == 0)
				return (int32_t)d->cp;
			return -1;
		}
		d->need = 0; /* sequência partida: recomeçar com este byte */
	}
	if (b < 0x80)
		return b;
	if ((b & 0xE0) == 0xC0) {
		d->cp = b & 0x1F;
		d->need = 1;
	} else if ((b & 0xF0) == 0xE0) {
		d->cp = b & 0x0F;
		d->need = 2;
	} else if ((b & 0xF8) == 0xF0) {
		d->cp = b & 0x07;
		d->need = 3;
	} else {
		return (int32_t)cp1252(b); /* byte solto: provavelmente Latin-1 */
	}
	return -1;
}

static const struct {
	const char *n;
	uint16_t cp;
} ENT[] = {
	{ "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
	{ "nbsp", 0xA0 }, { "shy", 0xAD }, { "copy", 0xA9 }, { "reg", 0xAE }, { "deg", 0xB0 },
	{ "ordf", 0xAA }, { "ordm", 0xBA }, { "laquo", 0xAB }, { "raquo", 0xBB }, { "middot", 0xB7 },
	{ "para", 0xB6 }, { "sect", 0xA7 }, { "plusmn", 0xB1 }, { "times", 0xD7 }, { "divide", 0xF7 },
	{ "frac12", 0xBD }, { "frac14", 0xBC }, { "frac34", 0xBE }, { "sup1", 0xB9 }, { "sup2", 0xB2 },
	{ "sup3", 0xB3 }, { "micro", 0xB5 }, { "pound", 0xA3 }, { "euro", 0x20AC }, { "cent", 0xA2 },
	{ "yen", 0xA5 }, { "iexcl", 0xA1 }, { "iquest", 0xBF },
	{ "ndash", 0x2013 }, { "mdash", 0x2014 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 },
	{ "sbquo", 0x201A }, { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bdquo", 0x201E },
	{ "hellip", 0x2026 }, { "bull", 0x2022 }, { "trade", 0x2122 }, { "dagger", 0x2020 },
	{ "prime", 0x2032 }, { "larr", 0x2190 }, { "rarr", 0x2192 }, { "ensp", 0x2002 },
	{ "emsp", 0x2003 }, { "thinsp", 0x2009 }, { "zwnj", 0x200C }, { "zwj", 0x200D },
	{ "Agrave", 0xC0 }, { "Aacute", 0xC1 }, { "Acirc", 0xC2 }, { "Atilde", 0xC3 }, { "Auml", 0xC4 },
	{ "Ccedil", 0xC7 }, { "Egrave", 0xC8 }, { "Eacute", 0xC9 }, { "Ecirc", 0xCA }, { "Euml", 0xCB },
	{ "Igrave", 0xCC }, { "Iacute", 0xCD }, { "Icirc", 0xCE }, { "Iuml", 0xCF }, { "Ntilde", 0xD1 },
	{ "Ograve", 0xD2 }, { "Oacute", 0xD3 }, { "Ocirc", 0xD4 }, { "Otilde", 0xD5 }, { "Ouml", 0xD6 },
	{ "Ugrave", 0xD9 }, { "Uacute", 0xDA }, { "Ucirc", 0xDB }, { "Uuml", 0xDC },
	{ "agrave", 0xE0 }, { "aacute", 0xE1 }, { "acirc", 0xE2 }, { "atilde", 0xE3 }, { "auml", 0xE4 },
	{ "ccedil", 0xE7 }, { "egrave", 0xE8 }, { "eacute", 0xE9 }, { "ecirc", 0xEA }, { "euml", 0xEB },
	{ "igrave", 0xEC }, { "iacute", 0xED }, { "icirc", 0xEE }, { "iuml", 0xEF }, { "ntilde", 0xF1 },
	{ "ograve", 0xF2 }, { "oacute", 0xF3 }, { "ocirc", 0xF4 }, { "otilde", 0xF5 }, { "ouml", 0xF6 },
	{ "ugrave", 0xF9 }, { "uacute", 0xFA }, { "ucirc", 0xFB }, { "uuml", 0xFC }, { "szlig", 0xDF },
	{ "aelig", 0xE6 }, { "oslash", 0xF8 }, { "aring", 0xE5 },
};

uint32_t entity_lookup(const char *n)
{
	if (n[0] == '#') {
		char *end;
		unsigned long v = (n[1] == 'x' || n[1] == 'X') ? strtoul(n + 2, &end, 16) : strtoul(n + 1, &end, 10);
		if (*end || v == 0 || v > 0x10FFFF)
			return 0;
		if (v >= 0x80 && v < 0xA0)
			return cp1252((uint8_t)v); /* &#150; e afins: herança do Windows */
		return (uint32_t)v;
	}
	for (size_t i = 0; i < sizeof(ENT) / sizeof(ENT[0]); i++)
		if (!strcmp(ENT[i].n, n))
			return ENT[i].cp;
	return 0;
}
