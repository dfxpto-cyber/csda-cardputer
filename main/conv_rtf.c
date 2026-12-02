/* RTF para texto: grupos, destinos ignorados, \'hh, \uN, títulos. */
#include "conv_int.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MAXDEPTH 64

typedef struct {
	bool skip;
	bool style;  /* dentro da folha de estilos */
	int uc;
} grp_t;

typedef struct {
	tout_t *o;
	grp_t g[MAXDEPTH];
	int depth;
	bool star, group_start;
	int ucskip;
	uint64_t heading_styles; /* \sN que são títulos (N < 64) */
	int cur_style;
	char sname[24];
	int snl;
	long bin;
} rtf_t;

static const char *const SKIP_DEST[] = { "fonttbl", "colortbl", "info", "pict", "object",
	"header", "headerl", "headerr", "headerf", "footer", "footerl", "footerr", "footerf",
	"footnote", "annotation", "themedata", "colorschememapping", "datastore", "latentstyles",
	"listtable", "listoverridetable", "rsidtbl", "generator", "xmlnstbl", "mmathpr", "pgdsctbl",
	"revtbl", "fldinst", "xe", "tc", "atnid", "atnauthor", "nonshppict", "filetbl", "wgrffmtfilter",
	"blipuid", "sp", "shpinst", "listtext", "pntext", "pntxta", "pntxtb", "bkmkstart", "bkmkend",
	"template", "userprops", "docvar", "background", NULL };

static grp_t *G(rtf_t *r)
{
	return &r->g[r->depth < MAXDEPTH ? r->depth : MAXDEPTH - 1];
}

static void text_cp(rtf_t *r, uint32_t cp)
{
	grp_t *g = G(r);
	if (r->ucskip > 0) {
		r->ucskip--;
		return;
	}
	if (g->style) {
		if (cp == ';') {
			r->sname[r->snl] = 0;
			char *n = r->sname;
			while (*n == ' ') n++;
			if (r->cur_style >= 0 && r->cur_style < 64 &&
			    (!strncasecmp(n, "heading", 7) || !strncasecmp(n, "título", 7) ||
			     !strncasecmp(n, "titulo", 6) || !strncasecmp(n, "title", 5)))
				r->heading_styles |= 1ULL << r->cur_style;
			r->snl = 0;
		} else if (r->snl < (int)sizeof(r->sname) - 1 && cp < 0x80) {
			r->sname[r->snl++] = (char)cp;
		} else if (cp >= 0x80 && r->snl < (int)sizeof(r->sname) - 2) {
			/* "Título": guardar em UTF-8 */
			r->sname[r->snl++] = (char)(0xC0 | (cp >> 6));
			r->sname[r->snl++] = (char)(0x80 | (cp & 0x3F));
		}
		return;
	}
	if (g->skip)
		return;
	to_cp(r->o, cp);
}

static void word(rtf_t *r, const char *w, bool has, long n)
{
	grp_t *g = G(r);
	bool first = r->group_start;
	r->group_start = false;
	if (r->star) {
		r->star = false;
		g->skip = true;
		return;
	}
	if (first || !strcmp(w, "fonttbl")) {
		for (const char *const *s = SKIP_DEST; *s; s++) {
			if (!strcmp(w, *s)) {
				g->skip = true;
				return;
			}
		}
		if (!strcmp(w, "stylesheet")) {
			g->skip = true;
			g->style = true;
			return;
		}
	}
	if (g->style) {
		if ((w[0] == 's' && !w[1]) && has) {
			r->cur_style = (int)n;
			r->snl = 0;
		} else if (!strcmp(w, "cs") || !strcmp(w, "ds") || !strcmp(w, "ts")) {
			r->cur_style = -1;
			r->snl = 0;
		}
		return;
	}
	tout_t *o = r->o;
	if (!strcmp(w, "par") || !strcmp(w, "sect") || !strcmp(w, "page") || !strcmp(w, "row")) {
		if (!g->skip) to_par(o);
	} else if (!strcmp(w, "line")) {
		if (!g->skip) to_break(o);
	} else if (!strcmp(w, "tab") || !strcmp(w, "cell")) {
		if (!g->skip) to_space(o);
	} else if (!strcmp(w, "u") && has) {
		text_cp(r, (uint32_t)(n < 0 ? n + 65536 : n));
		r->ucskip = g->uc;
	} else if (!strcmp(w, "uc") && has) {
		g->uc = (int)n;
	} else if (!strcmp(w, "bin") && has) {
		r->bin = n;
	} else if (!strcmp(w, "outlinelevel") && has && n >= 0 && n < 9) {
		if (!g->skip) to_heading(o);
	} else if (w[0] == 's' && !w[1] && has) {
		if (!g->skip && n >= 0 && n < 64 && (r->heading_styles >> n & 1))
			to_heading(o);
	} else if (!strcmp(w, "emdash")) text_cp(r, 0x2014);
	else if (!strcmp(w, "endash")) text_cp(r, 0x2013);
	else if (!strcmp(w, "lquote")) text_cp(r, 0x2018);
	else if (!strcmp(w, "rquote")) text_cp(r, 0x2019);
	else if (!strcmp(w, "ldblquote")) text_cp(r, 0x201C);
	else if (!strcmp(w, "rdblquote")) text_cp(r, 0x201D);
	else if (!strcmp(w, "bullet")) text_cp(r, 0x2022);
	else if (!strcmp(w, "emspace") || !strcmp(w, "enspace")) text_cp(r, ' ');
}

enum { T_TEXT, T_BS, T_WORD, T_NUM, T_HEX1, T_HEX2 };

int conv_rtf(FILE *in, tout_t *o, conv_prog_t *p)
{
	rtf_t *r = calloc(1, sizeof(*r));
	if (!r)
		return CONV_ERR_NOMEM;
	r->o = o;
	r->g[0].uc = 1;
	r->cur_style = -1;
	char w[32];
	int wl = 0, hex = 0;
	long num = 0;
	bool neg = false, hasnum = false;
	int st = T_TEXT;
	uint8_t b[512];
	size_t n;
	long done = 0;
	bool header_ok = false;
	{
		char h[6] = { 0 };
		header_ok = fread(h, 1, 5, in) == 5 && !memcmp(h, "{\\rtf", 5);
		rewind(in);
	}
	if (!header_ok) {
		free(r);
		return CONV_ERR_FORMAT;
	}
	while ((n = fread(b, 1, sizeof(b), in)) > 0) {
		for (size_t i = 0; i < n; i++) {
			uint8_t c = b[i];
			if (r->bin > 0) {
				r->bin--;
				continue;
			}
		again:
			switch (st) {
			case T_TEXT:
				if (c == '{') {
					if (r->depth < MAXDEPTH - 1)
						r->g[r->depth + 1] = r->g[r->depth];
					r->depth++;
					r->group_start = true;
				} else if (c == '}') {
					if (r->depth > 0)
						r->depth--;
					r->group_start = false;
					r->ucskip = 0;
				} else if (c == '\\') {
					st = T_BS;
				} else if (c != '\r' && c != '\n') {
					r->group_start = false;
					text_cp(r, cp1252(c));
				}
				break;
			case T_BS:
				if (isalpha(c)) {
					wl = 0;
					w[wl++] = (char)tolower(c);
					st = T_WORD;
					break;
				}
				st = T_TEXT;
				if (c == '\'') {
					st = T_HEX1;
				} else if (c == '*') {
					r->star = true;
				} else if (c == '\\' || c == '{' || c == '}') {
					text_cp(r, c);
				} else if (c == '~') {
					text_cp(r, ' ');
				} else if (c == '_') {
					text_cp(r, '-');
				} else if (c == '\n' || c == '\r') {
					word(r, "par", false, 0);
				} else if (c == '\t') {
					word(r, "tab", false, 0);
				}
				break;
			case T_WORD:
				if (isalpha(c) && wl < (int)sizeof(w) - 1) {
					w[wl++] = (char)tolower(c);
					break;
				}
				w[wl] = 0;
				num = 0;
				neg = false;
				hasnum = false;
				if (c == '-' || isdigit(c)) {
					neg = c == '-';
					if (!neg) {
						num = c - '0';
						hasnum = true;
					}
					st = T_NUM;
					break;
				}
				st = T_TEXT;
				word(r, w, false, 0);
				if (c == ' ')
					break;
				goto again;
			case T_NUM:
				if (isdigit(c)) {
					if (num < 100000000) num = num * 10 + (c - '0');
					hasnum = true;
					break;
				}
				st = T_TEXT;
				word(r, w, hasnum, neg ? -num : num);
				if (c == ' ')
					break;
				goto again;
			case T_HEX1:
			case T_HEX2: {
				int v = isdigit(c) ? c - '0' : (tolower(c) >= 'a' && tolower(c) <= 'f') ? tolower(c) - 'a' + 10 : -1;
				if (v < 0) {
					st = T_TEXT;
					goto again;
				}
				if (st == T_HEX1) {
					hex = v;
					st = T_HEX2;
				} else {
					st = T_TEXT;
					r->group_start = false;
					text_cp(r, cp1252((uint8_t)(hex * 16 + v)));
				}
				break;
			}
			}
		}
		done += (long)n;
		if (!prog_report(p, done)) {
			free(r);
			return CONV_ERR_CANCEL;
		}
	}
	to_par(o);
	free(r);
	return CONV_OK;
}
