/* Markdown para texto: títulos, listas, citações, tabelas e ligações. */
#include "conv_int.h"
#include <ctype.h>
#include <string.h>
#include "textutil.h"

typedef struct {
	tout_t *o;
	u8dec_t dec;
} md_t;

static void put(md_t *md, uint8_t b)
{
	int32_t cp = u8_feed(&md->dec, b);
	if (cp >= 0)
		to_cp(md->o, (uint32_t)cp);
}

static const char *find_close(const char *s, const char *e, char open, char close)
{
	int depth = 0;
	for (const char *p = s; p < e; p++) {
		if (*p == '\\' && p + 1 < e) {
			p++;
			continue;
		}
		if (*p == open)
			depth++;
		else if (*p == close && depth-- == 0)
			return p;
	}
	return NULL;
}

static void inline_md(md_t *md, const char *s, const char *e)
{
	for (const char *p = s; p < e; p++) {
		char c = *p;
		if (c == '\\' && p + 1 < e && ispunct((unsigned char)p[1])) {
			put(md, (uint8_t)*++p);
		} else if (c == '`') {
			/* marcas de código */
		} else if (c == '*') {
			/* ênfase */
		} else if (c == '_') {
			bool inword = p > s && p + 1 < e && isalnum((unsigned char)p[-1]) && isalnum((unsigned char)p[1]);
			if (inword)
				put(md, '_');
		} else if (c == '~' && p + 1 < e && p[1] == '~') {
			p++;
		} else if ((c == '[' || (c == '!' && p + 1 < e && p[1] == '['))) {
			const char *open = c == '!' ? p + 1 : p;
			const char *close = find_close(open + 1, e, '[', ']');
			if (!close) {
				put(md, (uint8_t)c);
				continue;
			}
			inline_md(md, open + 1, close);
			p = close;
			if (p + 1 < e && (p[1] == '(' || p[1] == '[')) {
				const char *end = find_close(p + 2, e, p[1], p[1] == '(' ? ')' : ']');
				if (end)
					p = end;
			}
		} else if (c == '<' && p + 1 < e && (isalpha((unsigned char)p[1]) || p[1] == '/' || p[1] == '!')) {
			const char *gt = memchr(p, '>', (size_t)(e - p));
			if (!gt) {
				put(md, '<');
				continue;
			}
			/* <https://...> mostra o endereço; outras etiquetas HTML saem */
			if (!strncmp(p + 1, "http", 4) || !strncmp(p + 1, "mailto:", 7)) {
				for (const char *q = p + 1; q < gt; q++)
					put(md, (uint8_t)*q);
			} else if (!strncasecmp(p, "<br", 3)) {
				to_break(md->o);
			}
			p = gt;
		} else if (c == '&') {
			const char *semi = memchr(p, ';', (size_t)(e - p) < 12 ? (size_t)(e - p) : 12);
			char name[12];
			uint32_t cp = 0;
			if (semi && semi - p - 1 > 0 && semi - p - 1 < (long)sizeof(name)) {
				memcpy(name, p + 1, (size_t)(semi - p - 1));
				name[semi - p - 1] = 0;
				cp = entity_lookup(name);
			}
			if (cp) {
				to_cp(md->o, cp);
				p = semi;
			} else {
				put(md, '&');
			}
		} else {
			put(md, (uint8_t)c);
		}
	}
}

static bool all_of(const char *s, const char *chars, int *count)
{
	int n = 0;
	for (; *s; s++) {
		if (*s == ' ' || *s == '\t')
			continue;
		if (!strchr(chars, *s))
			return false;
		n++;
	}
	*count = n;
	return n > 0;
}

int conv_markdown(FILE *in, tout_t *o, conv_prog_t *p)
{
	md_t md = { .o = o };
	{
		char b[4096];
		size_t n = fread(b, 1, sizeof(b), in);
		md.dec.latin1 = !text_is_utf8(b, n);
		rewind(in);
	}
	char line[1024];
	bool cont = false, fence = false, prev_text = false, prev_hard = false;
	long done = 0;
	while (fgets(line, sizeof(line), in)) {
		size_t len = strlen(line);
		done += (long)len;
		if (!prog_report(p, done))
			return CONV_ERR_CANCEL;
		bool whole = len > 0 && line[len - 1] == '\n';
		while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r'))
			line[--len] = 0;
		bool was_cont = cont;
		cont = !whole && !feof(in);
		if (was_cont) {
			/* continuação de uma linha muito comprida */
			if (fence) {
				for (size_t i = 0; i < len; i++) put(&md, (uint8_t)line[i]);
			} else {
				inline_md(&md, line, line + len);
			}
			if (!cont && fence) to_break(o);
			continue;
		}
		char *t = line;
		while (*t == ' ' || *t == '\t')
			t++;
		if (fence) {
			if (!strncmp(t, "```", 3) || !strncmp(t, "~~~", 3)) {
				fence = false;
				to_par(o);
			} else {
				for (char *q = line; *q; q++)
					put(&md, (uint8_t)(*q == '\t' ? ' ' : *q));
				if (!cont) to_break(o);
			}
			continue;
		}
		int cnt;
		if (!*t) {
			to_par(o);
			prev_text = false;
			continue;
		}
		if (!strncmp(t, "```", 3) || !strncmp(t, "~~~", 3)) {
			fence = true;
			to_par(o);
			prev_text = false;
			continue;
		}
		if (prev_text && (all_of(t, "=", &cnt) || (all_of(t, "-", &cnt) && cnt >= 2))) {
			to_heading(o); /* título sublinhado (Setext) */
			to_par(o);
			prev_text = false;
			continue;
		}
		if ((all_of(t, "-", &cnt) || all_of(t, "*", &cnt) || all_of(t, "_", &cnt)) && cnt >= 3) {
			to_par(o);
			prev_text = false;
			continue;
		}
		if (*t == '#') {
			int h = 0;
			while (t[h] == '#') h++;
			if (h <= 6 && (t[h] == ' ' || t[h] == 0)) {
				char *s = t + h;
				char *e = s + strlen(s);
				while (e > s && (e[-1] == '#' || e[-1] == ' ')) e--;
				to_par(o);
				to_heading(o);
				inline_md(&md, s, e);
				to_par(o);
				prev_text = false;
				continue;
			}
		}
		while (*t == '>') {
			t++;
			if (*t == ' ') t++;
		}
		while (*t == ' ' || *t == '\t')
			t++;
		bool item = false;
		if ((t[0] == '-' || t[0] == '*' || t[0] == '+') && t[1] == ' ') {
			t += 2;
			item = true;
		} else if (isdigit((unsigned char)t[0])) {
			char *q = t;
			while (isdigit((unsigned char)*q)) q++;
			if ((*q == '.' || *q == ')') && q[1] == ' ' && q - t <= 9) {
				t = q + 2;
				item = true;
			}
		}
		if (item) {
			to_par(o);
			if (t[0] == '[' && (t[1] == ' ' || t[1] == 'x' || t[1] == 'X') && t[2] == ']')
				t += t[3] == ' ' ? 4 : 3;
		}
		if (*t == '|') {
			if (all_of(t, "|-: ", &cnt))
				continue; /* linha de separação da tabela */
			to_par(o);
			char *c = t + 1;
			bool first = true;
			while (*c) {
				char *bar = c;
				while (*bar && !(*bar == '|' && bar[-1] != '\\')) bar++;
				char *a = c, *b = bar;
				while (a < b && (*a == ' ' || *a == '\t')) a++;
				while (b > a && (b[-1] == ' ' || b[-1] == '\t')) b--;
				if (b > a || *bar) {
					if (!first && b > a) {
						to_cp(o, ',');
						to_space(o);
					}
					if (b > a) {
						inline_md(&md, a, b);
						first = false;
					}
				}
				c = *bar ? bar + 1 : bar;
			}
			to_par(o);
			prev_text = false;
			continue;
		}
		if (prev_text && !item) {
			if (prev_hard)
				to_break(o);
			else
				to_space(o);
		}
		prev_hard = (len >= 2 && line[len - 1] == ' ' && line[len - 2] == ' ') || (len && line[len - 1] == '\\');
		char *e = t + strlen(t);
		if (e > t && e[-1] == '\\') e--;
		inline_md(&md, t, e);
		prev_text = true;
	}
	to_par(o);
	return CONV_OK;
}
