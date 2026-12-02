/*
 * PDF para texto.
 *
 * 1.ª passagem: percorre o ficheiro e faz um índice dos objectos num
 *    ficheiro temporário no cartão (8 bytes por objecto); os objectos
 *    comprimidos (ObjStm, PDF 1.5) são descomprimidos para outro ficheiro
 *    temporário. Assim aguenta PDF com xref estragado e quase não gasta RAM.
 * 2.ª passagem: segue a árvore de páginas pela ordem, carrega as fontes de
 *    cada página (ToUnicode, /Encoding com /Differences, WinAnsi, MacRoman,
 *    Standard) e tira o texto dos operadores Tj, TJ, ' e " dos conteúdos e
 *    dos formulários (XObject /Form).
 * Se a estrutura não se conseguir ler, volta ao método antigo: procura os
 * fluxos pelo ficheiro fora e adivinha o texto (cp1252).
 * PDF digitalizados (só imagens) não dão texto.
 */
#include "conv_int.h"
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "inflate.h"
#include "pdf_glyphs.h"

#define WIN 8192
#define KEEP 2048

enum { P_NORM, P_LIT, P_HEX, P_COMMENT, P_LT, P_GT, P_INLINE };

typedef struct {
	tout_t *o;
	int st;
	char tok[32];
	int tl;
	int paren;
	bool esc;
	int octn, octv;
	uint8_t str[512];
	int sl;
	int hexhi;
	double nums[6];
	int nn;
	char pend[1024]; /* texto (UTF-8) à espera do operador */
	int pl;
	bool in_array;
	double cur_y, last_y, typical, lead;
	/* posição do texto (para os espaços entre palavras, com as larguras) */
	double fs, tm_a, tm_d, tm_e, tm_f, lx, ly, x, tc, tw, sadv;
	double end_ux, end_uy, last_size;
	bool have_end;
	bool have_last;
	uint32_t ilast;  /* imagem embutida: últimos bytes, para achar EI */
	uint32_t good, bad;
	char name[40];   /* último nome (/F1), para Tf e Do */
	bool hy;         /* hífen no fim da linha, à espera de saber se a palavra continua */
	struct font *font;
	void *pdf;       /* estrutura (NULL no método antigo) */
} cp_t;

static void on_font(cp_t *c);
static void on_do(cp_t *c);
static void on_par(cp_t *c);
static double code_width(const struct font *f, uint32_t code);
static void hyphen_out(cp_t *c, bool join);
static bool font_text(cp_t *c, const uint8_t *s, int n);

/* ---------------- texto de um fluxo de conteúdo ---------------- */

static void pend_cp(cp_t *c, uint32_t cp)
{
	char b[4];
	int n;
	/* ligaduras por extenso; nada de caracteres de controlo, hífen
	 * opcional nem uso privado (fontes de símbolos) */
	if (cp >= 0xFB00 && cp <= 0xFB04) {
		static const char *const L[] = { "ff", "fi", "fl", "ffi", "ffl" };
		for (const char *l = L[cp - 0xFB00]; *l; l++)
			pend_cp(c, (uint8_t)*l);
		return;
	}
	if (cp == '\n' || cp == '\r' || cp == '\t')
		cp = ' ';
	if (cp < 0x20 || (cp >= 0x7F && cp < 0xA0) || (cp >= 0xE000 && cp <= 0xF8FF) || cp == 0xFFFD ||
	    cp > 0xFFFF)
		return;
	if (cp < 0x80) { b[0] = (char)cp; n = 1; }
	else if (cp < 0x800) { b[0] = (char)(0xC0 | (cp >> 6)); b[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
	else { b[0] = (char)(0xE0 | (cp >> 12)); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[2] = (char)(0x80 | (cp & 0x3F)); n = 3; }
	if (c->pl + n < (int)sizeof(c->pend)) {
		memcpy(c->pend + c->pl, b, (size_t)n);
		c->pl += n;
	}
}

static const char *const LIG[] = { "ff", "fi", "fl", "ffi", "ffl" };

/* Junta uma cadeia ao texto pendente, se parecer texto legível. */
static void take_string(cp_t *c, bool hex)
{
	const uint8_t *s = c->str;
	int n = c->sl;
	if (!c->in_array)
		c->pl = 0;
	if (n == 0)
		return;
	if (font_text(c, s, n))
		return;
	if (n >= 2 && s[0] == 0xFE && s[1] == 0xFF) { /* UTF-16BE */
		for (int i = 2; i + 1 < n; i += 2)
			pend_cp(c, (uint32_t)(s[i] << 8 | s[i + 1]));
		c->good++;
		return;
	}
	if (hex && n % 2 == 0) {
		bool zero_hi = true;
		for (int i = 0; i < n; i += 2)
			if (s[i] != 0 || s[i + 1] < 0x20) zero_hi = false;
		if (zero_hi) {
			for (int i = 1; i < n; i += 2)
				pend_cp(c, cp1252(s[i]));
			c->good++;
			return;
		}
	}
	int bad = 0;
	for (int i = 0; i < n; i++)
		if (s[i] < 0x20 && !(s[i] >= 0x0B && s[i] <= 0x0F) && !(s[i] >= 0x1B && s[i] <= 0x1F) &&
		    s[i] != '\t' && s[i] != '\n' && s[i] != '\r')
			bad++;
	if (bad * 4 > n) {
		c->bad++;
		return; /* fonte com códigos próprios: não é legível sem o mapa */
	}
	c->good++;
	for (int i = 0; i < n; i++) {
		uint8_t b = s[i];
		if (b >= 0x0B && b <= 0x0F) {
			for (const char *l = LIG[b - 0x0B]; *l; l++) pend_cp(c, (uint8_t)*l);
		} else if (b >= 0x1B && b <= 0x1F) {
			for (const char *l = LIG[b - 0x1B]; *l; l++) pend_cp(c, (uint8_t)*l);
		} else {
			pend_cp(c, cp1252(b));
		}
	}
}

static bool is_lower(uint32_t cp)
{
	return (cp >= 'a' && cp <= 'z') || (cp >= 0xDF && cp <= 0xFF && cp != 0xF7);
}

static bool is_letter(uint32_t cp)
{
	return is_lower(cp) || (cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7);
}

/* Hífen guardado: se o texto seguinte vem na linha de baixo e começa por
 * minúscula, a palavra foi partida (com-|pilador) e junta-se; se não, o
 * hífen escreve-se antes do espaço ou da mudança de linha pendente. */
static void hyphen_out(cp_t *c, bool join)
{
	if (!c->hy)
		return;
	c->hy = false;
	if (join) {
		c->o->pend = 0;
	} else {
		int p = c->o->pend;
		c->o->pend = 0;
		to_cp(c->o, '-');
		c->o->pend = p;
	}
}

static void flush_pend(cp_t *c)
{
	u8dec_t d = { 0 };
	uint32_t prev = 0, held = 0;
	bool first = true;
	for (int i = 0; i < c->pl; i++) {
		int32_t cp = u8_feed(&d, (uint8_t)c->pend[i]);
		if (cp < 0)
			continue;
		if (first) {
			hyphen_out(c, c->o->pend == 2 && is_lower((uint32_t)cp));
			first = false;
			if (!c->o->par_has_text) {
				to_cp(c->o, (uint32_t)cp == 0xAD ? '-' : (uint32_t)cp);
				on_par(c); /* parágrafo novo: tamanho da letra, para os títulos */
				prev = (uint32_t)cp;
				continue;
			}
		}
		if (held) {
			if (held == '-') to_cp(c->o, '-');
			held = 0;
		}
		if ((cp == '-' || cp == 0xAD || cp == 0x2010) && is_letter(prev)) {
			held = (uint32_t)(cp == 0xAD ? 0xAD : '-');
		} else if (cp != 0xAD) {
			to_cp(c->o, (uint32_t)cp);
		}
		prev = (uint32_t)cp;
	}
	if (held)
		c->hy = true; /* hífen no fim deste pedaço: decide-se a seguir */
	c->pl = 0;
}

/* Espaço entre linhas maior do que o habitual = novo parágrafo. O habitual
 * segue o mais pequeno visto, e só sobe devagar (mudança de letra). */
static void newline(cp_t *c, double dy)
{
	dy = fabs(dy);
	if (dy < 0.01)
		return;
	if (c->typical > 0 && dy > c->typical * 1.3) {
		hyphen_out(c, false);
		to_par(c->o);
		c->typical = c->typical * 0.95 + dy * 0.05;
	} else {
		to_break(c->o);
		c->typical = c->typical <= 0 || dy < c->typical ? dy : c->typical * 0.8 + dy * 0.2;
	}
}

/* Escreve o texto pendente; a mudança de linha (ou de parágrafo) decide-se
 * aqui, pela posição vertical da linha em relação à anterior. */
static void show(cp_t *c)
{
	if (!c->pl)
		return;
	double size = fabs(c->fs * c->tm_a);
	if (c->have_last && fabs(c->cur_y - c->last_y) > 0.5) {
		/* letra de outro tamanho na linha nova: título, começa parágrafo */
		double big = size > c->last_size ? size : c->last_size;
		if (big > 0 && fabs(size - c->last_size) > big * 0.12) {
			hyphen_out(c, false);
			to_par(c->o);
		} else {
			newline(c, c->last_y - c->cur_y);
		}
	}
	c->last_y = c->cur_y;
	c->last_size = size;
	c->have_last = true;
	flush_pend(c);
}

static bool widths(const cp_t *c);

static void line_move(cp_t *c, double tx, double ty)
{
	c->lx += tx;
	c->ly += ty;
	c->x = c->lx;
	c->cur_y = c->tm_f + c->tm_d * c->ly;
}

static void op(cp_t *c, const char *t)
{
	double *n = c->nums;
	int nn = c->nn;
	if (!strcmp(t, "Tj") || !strcmp(t, "TJ")) {
		show(c);
	} else if (!strcmp(t, "'") || !strcmp(t, "\"")) {
		if (t[0] == '"' && nn >= 2) {
			c->tw = n[nn - 2];
			c->tc = n[nn - 1];
		}
		line_move(c, 0, -(c->lead > 0 ? c->lead : 12));
		c->x += c->sadv;
		c->end_ux = c->tm_e + c->tm_a * c->x;
		c->end_uy = c->cur_y;
		show(c);
	} else if (!strcmp(t, "Td") || !strcmp(t, "TD")) {
		if (nn >= 2) {
			if (n[nn - 1] == 0 && !widths(c))
				to_space(c->o);
			line_move(c, n[nn - 2], n[nn - 1]);
			if (!strcmp(t, "TD"))
				c->lead = -n[nn - 1];
		}
	} else if (!strcmp(t, "TL")) {
		if (nn >= 1) c->lead = n[nn - 1];
	} else if (!strcmp(t, "Tc")) {
		if (nn >= 1) c->tc = n[nn - 1];
	} else if (!strcmp(t, "Tw")) {
		if (nn >= 1) c->tw = n[nn - 1];
	} else if (!strcmp(t, "T*")) {
		line_move(c, 0, -(c->lead > 0 ? c->lead : 12));
	} else if (!strcmp(t, "Tm")) {
		if (nn >= 6) {
			if (fabs(n[5] - c->cur_y) <= 0.5 && !widths(c))
				to_space(c->o);
			c->tm_a = n[0] != 0 ? n[0] : (n[1] != 0 ? n[1] : 1);
			c->tm_d = n[3] != 0 ? n[3] : (n[2] != 0 ? -n[2] : 1);
			c->tm_e = n[4];
			c->tm_f = n[5];
			c->lx = c->ly = c->x = 0;
			c->cur_y = n[5];
		}
	} else if (!strcmp(t, "BT")) {
		c->tm_a = c->tm_d = 1;
		c->tm_e = c->tm_f = 0;
		c->lx = c->ly = c->x = 0;
		c->cur_y = 0;
	} else if (!strcmp(t, "ET")) {
		if (!widths(c))
			to_space(c->o);
	} else if (!strcmp(t, "BI")) {
		c->st = P_INLINE;
		c->ilast = 0;
	} else if (!strcmp(t, "Tf")) {
		if (nn >= 1) c->fs = n[nn - 1];
		on_font(c);
	} else if (!strcmp(t, "Do")) {
		on_do(c);
	}
	c->sadv = 0;
	c->nn = 0;
	if (!c->in_array)
		c->pl = 0;
}

static void end_token(cp_t *c)
{
	if (!c->tl)
		return;
	c->tok[c->tl] = 0;
	char ch = c->tok[0];
	if (isdigit((unsigned char)ch) || ch == '-' || ch == '+' || ch == '.') {
		double v = strtod(c->tok, NULL);
		if (c->in_array) {
			/* afastamento grande num TJ = espaço entre palavras */
			c->x -= v / 1000.0 * c->fs;
			if (v < -180 && !widths(c))
				pend_cp(c, ' ');
		} else {
			if (c->nn == 6) {
				memmove(c->nums, c->nums + 1, 5 * sizeof(double));
				c->nn = 5;
			}
			c->nums[c->nn++] = v;
		}
	} else if (ch == '/') {
		snprintf(c->name, sizeof(c->name), "%s", c->tok + 1);
	} else {
		op(c, c->tok);
	}
	c->tl = 0;
}

static void cp_reset(cp_t *c)
{
	c->tm_a = c->tm_d = 1;
	c->tm_e = c->tm_f = c->lx = c->ly = c->x = c->tc = c->tw = c->sadv = 0;
	c->fs = 10;
	c->have_end = false;
	c->font = NULL;
	c->name[0] = 0;
	c->st = P_NORM;
	c->tl = c->sl = c->pl = c->nn = 0;
	c->in_array = false;
	c->have_last = false;
}

static void cp_feed(cp_t *c, const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		uint8_t ch = p[i];
	again:
		switch (c->st) {
		case P_NORM:
			if (isspace(ch)) {
				end_token(c);
			} else if (ch == '(') {
				end_token(c);
				c->st = P_LIT;
				c->paren = 1;
				c->sl = 0;
				c->esc = false;
				c->octn = 0;
			} else if (ch == '<') {
				end_token(c);
				c->st = P_LT;
			} else if (ch == '>') {
				end_token(c);
				c->st = P_GT;
			} else if (ch == '[') {
				end_token(c);
				c->in_array = true;
				c->pl = 0;
			} else if (ch == ']') {
				end_token(c);
				c->in_array = false;
			} else if (ch == '%') {
				end_token(c);
				c->st = P_COMMENT;
			} else if (ch == '/' || ch == '{' || ch == '}') {
				end_token(c);
				if (ch == '/') c->tok[c->tl++] = '/';
			} else if (c->tl < (int)sizeof(c->tok) - 1) {
				c->tok[c->tl++] = (char)ch;
			}
			break;
		case P_LT:
			if (ch == '<') {
				c->st = P_NORM; /* dicionário: ignorado */
			} else {
				c->st = P_HEX;
				c->sl = 0;
				c->hexhi = -1;
				goto again;
			}
			break;
		case P_GT:
			c->st = P_NORM;
			if (ch != '>')
				goto again;
			break;
		case P_HEX: {
			if (ch == '>') {
				if (c->hexhi >= 0 && c->sl < (int)sizeof(c->str)) c->str[c->sl++] = (uint8_t)(c->hexhi << 4);
				take_string(c, true);
				c->st = P_NORM;
				break;
			}
			int v = isdigit(ch) ? ch - '0' : (tolower(ch) >= 'a' && tolower(ch) <= 'f') ? tolower(ch) - 'a' + 10 : -1;
			if (v < 0)
				break;
			if (c->hexhi < 0) {
				c->hexhi = v;
			} else {
				if (c->sl < (int)sizeof(c->str)) c->str[c->sl++] = (uint8_t)(c->hexhi << 4 | v);
				c->hexhi = -1;
			}
			break;
		}
		case P_LIT: {
			uint8_t out = 0;
			bool have = false;
			if (c->octn) {
				if (ch >= '0' && ch <= '7' && c->octn < 3) {
					c->octv = c->octv * 8 + (ch - '0');
					c->octn++;
					break;
				}
				if (c->sl < (int)sizeof(c->str)) c->str[c->sl++] = (uint8_t)c->octv;
				c->octn = 0;
			}
			if (c->esc) {
				c->esc = false;
				switch (ch) {
				case 'n': out = '\n'; have = true; break;
				case 'r': out = '\r'; have = true; break;
				case 't': out = '\t'; have = true; break;
				case 'b': case 'f': break;
				case '\r': case '\n': break;
				default:
					if (ch >= '0' && ch <= '7') {
						c->octv = ch - '0';
						c->octn = 1;
					} else {
						out = ch;
						have = true;
					}
				}
			} else if (ch == '\\') {
				c->esc = true;
			} else if (ch == '(') {
				c->paren++;
				out = ch;
				have = true;
			} else if (ch == ')') {
				if (--c->paren == 0) {
					take_string(c, false);
					c->st = P_NORM;
					break;
				}
				out = ch;
				have = true;
			} else {
				out = ch;
				have = true;
			}
			if (have && c->sl < (int)sizeof(c->str))
				c->str[c->sl++] = out;
			break;
		}
		case P_COMMENT:
			if (ch == '\n' || ch == '\r')
				c->st = P_NORM;
			break;
		case P_INLINE:
			/* dados binários da imagem até " EI " */
			c->ilast = (c->ilast << 8) | ch;
			if (isspace(ch) && ((c->ilast >> 8) & 0xFFFF) == (('E' << 8) | 'I') &&
			    isspace((int)((c->ilast >> 24) & 0xFF)))
				c->st = P_NORM;
			break;
		}
	}
}

/* ---------------- ficheiro ---------------- */

static long find(const uint8_t *b, long n, const char *s, long from)
{
	long sl = (long)strlen(s);
	for (long i = from; i + sl <= n; i++)
		if (b[i] == (uint8_t)s[0] && !memcmp(b + i, s, (size_t)sl))
			return i;
	return -1;
}

static long rfind(const uint8_t *b, long n, const char *s)
{
	long sl = (long)strlen(s);
	for (long i = n - sl; i >= 0; i--)
		if (b[i] == (uint8_t)s[0] && !memcmp(b + i, s, (size_t)sl))
			return i;
	return -1;
}

static bool has(const uint8_t *d, long n, const char *s)
{
	return find(d, n, s, 0) >= 0;
}

typedef struct {
	FILE *f;
	long left; /* -1: sem limite */
} frd_t;

static size_t frd(void *ctx, uint8_t *buf, size_t cap)
{
	frd_t *r = ctx;
	if (r->left >= 0 && (long)cap > r->left)
		cap = (size_t)r->left;
	size_t n = fread(buf, 1, cap, r->f);
	if (r->left >= 0)
		r->left -= (long)n;
	return n;
}

/* ASCII85 (o reportlab e outros usam-no à frente do FlateDecode) */
typedef struct {
	frd_t *src;
	uint32_t acc;
	int cnt;
	bool done;
	uint8_t out[4];
	int on, op;
	uint8_t raw[128];
	size_t rn, rp;
} a85_t;

static int a85_getc(a85_t *a)
{
	if (a->rp >= a->rn) {
		a->rn = frd(a->src, a->raw, sizeof(a->raw));
		a->rp = 0;
		if (!a->rn)
			return -1;
	}
	return a->raw[a->rp++];
}

static size_t a85_read(void *ctx, uint8_t *buf, size_t cap)
{
	a85_t *a = ctx;
	size_t n = 0;
	while (n < cap) {
		if (a->op < a->on) {
			buf[n++] = a->out[a->op++];
			continue;
		}
		if (a->done)
			break;
		int c = a85_getc(a);
		if (c < 0 || c == '~') {
			a->done = true;
			if (a->cnt > 1) {
				int k = a->cnt;
				while (a->cnt < 5) {
					a->acc = a->acc * 85 + 84;
					a->cnt++;
				}
				for (int i = 0; i < 4; i++) a->out[i] = (uint8_t)(a->acc >> (24 - 8 * i));
				a->on = k - 1;
				a->op = 0;
			}
			continue;
		}
		if (c == 'z' && a->cnt == 0) {
			memset(a->out, 0, 4);
			a->on = 4;
			a->op = 0;
			continue;
		}
		if (c < '!' || c > 'u')
			continue;
		a->acc = a->acc * 85 + (uint32_t)(c - '!');
		if (++a->cnt == 5) {
			for (int i = 0; i < 4; i++) a->out[i] = (uint8_t)(a->acc >> (24 - 8 * i));
			a->on = 4;
			a->op = 0;
			a->acc = 0;
			a->cnt = 0;
		}
	}
	return n;
}

typedef struct {
	cp_t *c;
	conv_prog_t *p;
	uint32_t got;
} cw_t;

static bool cwrite(void *ctx, const uint8_t *b, size_t n)
{
	cw_t *w = ctx;
	cp_feed(w->c, b, n);
	w->got += (uint32_t)n;
	return prog_report(w->p, w->p->done) && w->got < 16u * 1024 * 1024;
}

static const char *const SKIP_KEYS[] = { "/Image", "/XRef", "/ObjStm", "/Length1", "/Length2",
	"/Length3", "/FontFile", "/Metadata", "/EmbeddedFile", "/ICC", "/Alternate", "/Type1C",
	"/CIDFontType0C", "/OpenType", "/CMap", "/Predictor", "/FunctionType", "/ShadingType",
	"/PatternType", "/JavaScript", "/XML", NULL };
static const char *const OTHER_FILTERS[] = { "/DCT", "/LZW", "/ASCIIHex", "/AHx",
	"/RunLength", "/CCITT", "/JBIG2", "/JPX", "/Crypt", NULL };

static int scan_all(FILE *in, tout_t *o, conv_prog_t *p)
{
	uint8_t *b = malloc(WIN);
	cp_t *c = calloc(1, sizeof(*c));
	inflate_t *s = inflate_new();
	int r = CONV_OK;
	if (!b || !c || !s) {
		r = CONV_ERR_NOMEM;
		goto out;
	}
	c->o = o;
	fseek(in, 0, SEEK_END);
	long size = ftell(in);
	rewind(in);
	if (fread(b, 1, 5, in) != 5 || memcmp(b, "%PDF-", 5)) {
		r = CONV_ERR_FORMAT;
		goto out;
	}
	/* cifrado? o dicionário do trailer (ou do xref em fluxo) está perto do fim */
	{
		long tail = size > 4096 ? size - 4096 : 0;
		fseek(in, tail, SEEK_SET);
		long n = (long)fread(b, 1, 4096, in);
		if (has(b, n, "/Encrypt")) {
			r = CONV_ERR_PROTECTED;
			goto out;
		}
	}
	long pos = 0;
	bool first = true;
	for (;;) {
		if (fseek(in, pos, SEEK_SET) != 0)
			break;
		long n = (long)fread(b, 1, WIN, in);
		if (n < 8)
			break;
		long i = first ? 0 : KEEP - 8;
		long next = -1;
		while ((i = find(b, n - 1, "stream", i)) >= 0) {
			long at = i;
			i += 6;
			if (at >= 3 && !memcmp(b + at - 3, "end", 3))
				continue;
			if (b[at + 6] != '\r' && b[at + 6] != '\n')
				continue;
			/* dicionário entre o último "obj" e "stream" */
			long lb = at > KEEP ? at - KEEP : 0;
			long ob = rfind(b + lb, at - lb, "obj");
			if (ob < 0)
				continue;
			const uint8_t *d = b + lb + ob;
			long dl = at - (lb + ob);
			long data = pos + at + 6 + (b[at + 6] == '\r' && at + 7 < n && b[at + 7] == '\n' ? 2 : 1);
			long len = -1;
			long lk = find(d, dl, "/Length", 0);
			if (lk >= 0) {
				const uint8_t *q = d + lk + 7;
				while (q < d + dl && isspace(*q)) q++;
				if (q < d + dl && isdigit(*q)) {
					long v = strtol((const char *)q, NULL, 10);
					const uint8_t *e = q;
					while (e < d + dl && isdigit(*e)) e++;
					while (e < d + dl && isspace(*e)) e++;
					/* "12 0 R" é uma referência: o comprimento fica desconhecido */
					if (!(e < d + dl && isdigit(*e)))
						len = v;
				}
			}
			bool skip = false;
			for (const char *const *k = SKIP_KEYS; *k && !skip; k++)
				skip = has(d, dl, *k);
			bool flate = has(d, dl, "/FlateDecode") || has(d, dl, "/Fl ") || has(d, dl, "/Fl]") || has(d, dl, "/Fl/");
			bool a85 = has(d, dl, "/ASCII85Decode") || has(d, dl, "/A85");
			for (const char *const *k = OTHER_FILTERS; *k && !skip; k++)
				skip = has(d, dl, *k);
			if (has(d, dl, "/Filter") && !flate && !a85)
				skip = true;
			long end = len >= 0 ? data + len : -1;
			if (!skip) {
				cp_reset(c);
				fseek(in, data, SEEK_SET);
				frd_t fr = { in, len };
				cw_t w = { c, p, 0 };
				a85_t *ap = NULL;
				if (a85 && (ap = calloc(1, sizeof(*ap))))
					ap->src = &fr;
				if (flate && (ap || !a85)) {
					int e = ap ? inflate_zlib(s, a85_read, ap, cwrite, &w) : inflate_zlib(s, frd, &fr, cwrite, &w);
					if (end < 0 && !ap && (e == INF_OK || e == INF_STOPPED))
						end = data + (long)inflate_consumed(s);
				} else if (ap) {
					uint8_t tmp[256];
					size_t k;
					while ((k = a85_read(ap, tmp, sizeof(tmp))) > 0)
						cp_feed(c, tmp, k);
				} else if (len >= 0) {
					uint8_t tmp[256];
					size_t k;
					while ((k = frd(&fr, tmp, sizeof(tmp))) > 0)
						cp_feed(c, tmp, k);
				}
				free(ap);
				end_token(c);
				to_break(o);
				if (p->cancel) {
					r = CONV_ERR_CANCEL;
					goto out;
				}
			}
			if (end > pos + at) {
				next = end;
				break;
			}
		}
		if (!prog_report(p, next > 0 ? next : pos + n)) {
			r = CONV_ERR_CANCEL;
			goto out;
		}
		if (next > 0) {
			pos = next;
			first = true;
		} else {
			if (n < WIN)
				break;
			pos += n - KEEP;
			first = false;
		}
	}
	hyphen_out(c, false);
	to_par(o);
out:
	free(b);
	free(c);
	inflate_free(s);
	return r;
}

/* ======================================================================
 * Estrutura do PDF: índice de objectos, árvore de páginas e fontes
 * ====================================================================== */

#define MAXF 16                 /* fontes guardadas */
#define FONT_BUDGET (12 * 1024) /* RAM para os mapas das fontes */
#define MAXFMAP 32              /* fontes de uma página */
#define MAXXMAP 24              /* XObjects de uma página */
#define MAXCONT 256             /* fluxos de conteúdo de uma página */
#define MAXPAGES 20000

typedef struct {
	uint16_t lo, hi;
	uint32_t dst; /* carácter do primeiro código; bit 31: sequência no pool */
} frange_t;

typedef struct font {
	int num;        /* objecto; -1 livre */
	bool two;       /* códigos de 2 bytes (Type0) */
	bool map;       /* sabe-se que caracteres são */
	uint16_t *one;  /* fontes simples: 256 caracteres (0xFDD0+k: sequência pidx[k]) */
	uint32_t pidx[32];
	int npidx;
	frange_t *r;    /* Type0: intervalos ordenados */
	int rn, rcap;
	uint32_t *pool; /* sequências: comprimento, caracteres... */
	int pn, pcap;
	bool ucs;       /* Type0 com códigos Unicode (UniJIS-UTF16-H, UniGB-UCS2-H...) */
	double wscale;  /* larguras -> em (1/1000; Type3: FontMatrix) */
	float spw;      /* largura do espaço (1/1000 em), 0 se não se sabe */
	bool wid;       /* larguras conhecidas */
	uint16_t *w1;   /* fontes simples: largura de cada código (unidades da fonte) */
	frange_t *wr;   /* Type0: intervalos de largura (dst = largura) */
	int wn, wcap;
	uint16_t dw;    /* Type0: largura por omissão */
	size_t bytes;
	uint32_t stamp;
} font_t;

enum { TK_EOF, TK_NUM, TK_NAME, TK_STR, TK_KW, TK_DICT, TK_EDICT, TK_ARR, TK_EARR };
enum { V_NONE, V_EOF, V_NUM, V_REF, V_NAME, V_STR, V_KW, V_DICT, V_EDICT, V_ARR, V_EARR };

typedef struct {
	uint8_t t;
	bool isint;
	double v;
	long at;
	char s[32];
} tok_t;

typedef struct {
	uint8_t t, fid;
	int num;
	double v;
	long at;
	char s[32];
} val_t;

/* Leitor de símbolos sobre um ficheiro (fid 1: o PDF; 2: objectos
 * descomprimidos) ou sobre memória (fid 0). */
typedef struct {
	FILE *f;
	uint8_t fid;
	long base;
	int n, i;
	const uint8_t *data;
	uint8_t buf[256];
	tok_t pb[2];
	int npb;
} src_t;

typedef struct {
	char name[40];
	font_t *f;
} fmap_t;

typedef struct {
	char name[40];
	int num;
} xmap_t;

typedef struct {
	FILE *in, *ix, *side;  /* side: objectos descomprimidos e, na 2.ª passagem,
	                        * listas de filhos ('K') e parágrafos ('H') */
	char path[2][96];
	long p2;               /* início da zona da 2.ª passagem em side */
	uint32_t par_off, par_chars; /* parágrafo actual (para os títulos) */
	float par_size;
	bool par_open;
	long size;
	int nobj;
	int root, catalog;
	bool encrypted;
	inflate_t *s;
	cp_t *c;
	tout_t *o;
	conv_prog_t *p;
	font_t fonts[MAXF];
	size_t fbytes;
	uint32_t stamp;
	fmap_t fmap[MAXFMAP];
	int nf;
	xmap_t xmap[MAXXMAP];
	int nx;
	int xq[16], nxq;  /* formulários usados nesta página (por fazer) */
	int xdone[16], nxd;
	long pages, page_i, visits;
	bool cancel;
} pdf_t;

/* ---------------- leitor de símbolos ---------------- */

static bool is_ws(int c) { return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32; }
static bool is_delim(int c)
{
	return c == '(' || c == ')' || c == '<' || c == '>' || c == '[' || c == ']' || c == '{' || c == '}' ||
	       c == '/' || c == '%';
}

static FILE *fid_file(pdf_t *d, int fid) { return fid == 1 ? d->in : fid == 2 ? d->side : NULL; }

static void src_file(src_t *s, FILE *f, uint8_t fid, long off)
{
	s->f = f;
	s->fid = fid;
	s->base = off;
	s->n = s->i = 0;
	s->data = s->buf;
	s->npb = 0;
}

static void src_mem(src_t *s, const uint8_t *p, long n)
{
	s->f = NULL;
	s->fid = 0;
	s->base = 0;
	s->data = p;
	s->n = (int)n;
	s->i = 0;
	s->npb = 0;
}

static int sgetc(src_t *s)
{
	if (s->i >= s->n) {
		if (!s->f)
			return -1;
		s->base += s->n;
		s->i = s->n = 0;
		if (fseek(s->f, s->base, SEEK_SET) != 0)
			return -1;
		size_t k = fread(s->buf, 1, sizeof(s->buf), s->f);
		if (!k)
			return -1;
		s->n = (int)k;
	}
	return s->data[s->i++];
}

static void sunget(src_t *s) { if (s->i > 0) s->i--; }
static long spos(const src_t *s) { return s->base + s->i; }

static int hexd(int c)
{
	if (c >= '0' && c <= '9') return c - '0';
	c |= 0x20;
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

static void lex(src_t *s, tok_t *t)
{
	if (s->npb) {
		*t = s->pb[--s->npb];
		return;
	}
	int c, n = 0;
	for (;;) {
		c = sgetc(s);
		if (c < 0) {
			t->t = TK_EOF;
			return;
		}
		if (is_ws(c))
			continue;
		if (c == '%') {
			while ((c = sgetc(s)) >= 0 && c != '\n' && c != '\r')
				;
			continue;
		}
		break;
	}
	t->at = spos(s) - 1;
	t->s[0] = 0;
	t->isint = false;
	switch (c) {
	case '[': t->t = TK_ARR; return;
	case ']': t->t = TK_EARR; return;
	case '{': case '}': t->t = TK_KW; t->s[0] = (char)c; t->s[1] = 0; return;
	case '>':
		if ((c = sgetc(s)) != '>') sunget(s);
		t->t = TK_EDICT;
		return;
	case '<': {
		if ((c = sgetc(s)) == '<') {
			t->t = TK_DICT;
			return;
		}
		int hi = -1;
		for (; c >= 0 && c != '>'; c = sgetc(s)) {
			int v = hexd(c);
			if (v < 0) continue;
			if (hi < 0) hi = v;
			else {
				if (n < (int)sizeof(t->s) - 1) t->s[n++] = (char)(hi << 4 | v);
				hi = -1;
			}
		}
		if (hi >= 0 && n < (int)sizeof(t->s) - 1) t->s[n++] = (char)(hi << 4);
		t->s[n] = 0;
		t->v = n;
		t->t = TK_STR;
		return;
	}
	case '(': {
		int depth = 1;
		while ((c = sgetc(s)) >= 0) {
			if (c == '\\') {
				c = sgetc(s);
				if (c < 0) break;
				if (c >= '0' && c <= '7') {
					int v = c - '0';
					for (int k = 0; k < 2; k++) {
						c = sgetc(s);
						if (c >= '0' && c <= '7') v = v * 8 + c - '0';
						else { sunget(s); break; }
					}
					c = v;
				} else if (c == 'n') c = '\n';
				else if (c == 'r') c = '\r';
				else if (c == 't') c = '\t';
				else if (c == '\n' || c == '\r') continue;
			} else if (c == '(') {
				depth++;
			} else if (c == ')') {
				if (--depth == 0) break;
			}
			if (n < (int)sizeof(t->s) - 1) t->s[n++] = (char)c;
		}
		t->s[n] = 0;
		t->v = n;
		t->t = TK_STR;
		return;
	}
	case '/':
		while ((c = sgetc(s)) >= 0 && !is_ws(c) && !is_delim(c)) {
			if (c == '#') {
				int a = hexd(sgetc(s)), b = hexd(sgetc(s));
				if (a >= 0 && b >= 0) c = a * 16 + b;
			}
			if (n < (int)sizeof(t->s) - 1) t->s[n++] = (char)c;
		}
		if (c >= 0) sunget(s);
		t->s[n] = 0;
		t->t = TK_NAME;
		return;
	default: {
		t->s[n++] = (char)c;
		while ((c = sgetc(s)) >= 0 && !is_ws(c) && !is_delim(c))
			if (n < (int)sizeof(t->s) - 1) t->s[n++] = (char)c;
		if (c >= 0) sunget(s);
		t->s[n] = 0;
		char *e;
		double v = strtod(t->s, &e);
		if (*e == 0 && (isdigit((unsigned char)t->s[0]) || t->s[0] == '-' || t->s[0] == '+' || t->s[0] == '.')) {
			t->t = TK_NUM;
			t->v = v;
			t->isint = strchr(t->s, '.') == NULL;
		} else {
			t->t = TK_KW;
		}
		return;
	}
	}
}

static void unlex(src_t *s, const tok_t *t)
{
	if (s->npb < 2) s->pb[s->npb++] = *t;
}

static void next_val(src_t *s, val_t *v)
{
	tok_t a;
	lex(s, &a);
	v->at = a.at;
	v->fid = s->fid;
	v->s[0] = 0;
	switch (a.t) {
	case TK_NUM:
		if (a.isint && a.v >= 0) {
			tok_t b;
			lex(s, &b);
			if (b.t == TK_NUM && b.isint) {
				tok_t c;
				lex(s, &c);
				if (c.t == TK_KW && !strcmp(c.s, "R")) {
					v->t = V_REF;
					v->num = (int)a.v;
					return;
				}
				unlex(s, &c);
			}
			unlex(s, &b);
		}
		v->t = V_NUM;
		v->v = a.v;
		v->num = (int)a.v;
		return;
	case TK_NAME: v->t = V_NAME; memcpy(v->s, a.s, sizeof(v->s)); return;
	case TK_STR: v->t = V_STR; memcpy(v->s, a.s, sizeof(v->s)); v->num = (int)a.v; return;
	case TK_KW: v->t = V_KW; memcpy(v->s, a.s, sizeof(v->s)); return;
	case TK_DICT: v->t = V_DICT; return;
	case TK_EDICT: v->t = V_EDICT; return;
	case TK_ARR: v->t = V_ARR; return;
	case TK_EARR: v->t = V_EARR; return;
	default: v->t = V_EOF; return;
	}
}

/* Salta o resto de um dicionário ou lista (já se leu o "<<" ou "["). */
static void skip_open(src_t *s)
{
	int depth = 1;
	tok_t t;
	while (depth > 0) {
		lex(s, &t);
		if (t.t == TK_EOF) return;
		if (t.t == TK_DICT || t.t == TK_ARR) depth++;
		else if (t.t == TK_EDICT || t.t == TK_EARR) depth--;
	}
}

static void skip_val(src_t *s, const val_t *v)
{
	if (v->t == V_DICT || v->t == V_ARR)
		skip_open(s);
}

/* s logo depois de "<<": guarda os valores das chaves pedidas (dos compostos
 * fica só a posição) e pára depois de ">>". */
static void dict_get(src_t *s, const char *const *keys, val_t *vals, int nk)
{
	for (int i = 0; i < nk; i++)
		vals[i].t = V_NONE;
	val_t k, v;
	for (int guard = 0; guard < 4096; guard++) {
		next_val(s, &k);
		if (k.t == V_EDICT || k.t == V_EOF)
			return;
		if (k.t != V_NAME) {
			skip_val(s, &k);
			continue;
		}
		next_val(s, &v);
		if (v.t == V_EDICT || v.t == V_EOF)
			return;
		for (int i = 0; i < nk; i++)
			if (!strcmp(k.s, keys[i]))
				vals[i] = v;
		skip_val(s, &v);
	}
}

/* ---------------- índice de objectos ---------------- */

static void ix_set(pdf_t *d, int num, uint8_t fid, uint32_t off)
{
	if (num <= 0 || num >= (1 << 21))
		return;
	uint8_t rec[8] = { 0 };
	if (num > d->nobj) {
		fseek(d->ix, (long)d->nobj * 8, SEEK_SET);
		while (d->nobj < num) {
			fwrite(rec, 1, 8, d->ix);
			d->nobj++;
		}
	}
	rec[0] = fid;
	rec[4] = (uint8_t)off;
	rec[5] = (uint8_t)(off >> 8);
	rec[6] = (uint8_t)(off >> 16);
	rec[7] = (uint8_t)(off >> 24);
	fseek(d->ix, (long)num * 8, SEEK_SET);
	fwrite(rec, 1, 8, d->ix);
	if (num >= d->nobj)
		d->nobj = num + 1;
}

static bool ix_get(pdf_t *d, int num, uint8_t *fid, long *off)
{
	if (num <= 0 || num >= d->nobj)
		return false;
	uint8_t rec[8];
	if (fseek(d->ix, (long)num * 8, SEEK_SET) != 0 || fread(rec, 1, 8, d->ix) != 8 || !rec[0])
		return false;
	*fid = rec[0];
	*off = (long)((uint32_t)rec[4] | (uint32_t)rec[5] << 8 | (uint32_t)rec[6] << 16 | (uint32_t)rec[7] << 24);
	return true;
}

/* Põe s no valor do objecto num. */
static bool open_obj(pdf_t *d, int num, src_t *s)
{
	uint8_t fid;
	long off;
	if (!ix_get(d, num, &fid, &off))
		return false;
	src_file(s, fid_file(d, fid), fid, off);
	if (fid == 1) {
		tok_t a, b, c;
		lex(s, &a);
		lex(s, &b);
		lex(s, &c);
		if (a.t != TK_NUM || b.t != TK_NUM || c.t != TK_KW || strcmp(c.s, "obj"))
			return false;
	}
	return true;
}

/* Segue referências até um valor directo. Composto: s fica depois do abridor. */
static bool resolve(pdf_t *d, src_t *s, val_t *v)
{
	for (int hop = 0; v->t == V_REF && hop < 8; hop++) {
		if (!open_obj(d, v->num, s))
			return false;
		next_val(s, v);
	}
	return v->t != V_REF && v->t != V_EOF && v->t != V_NONE;
}

/* Entra num dicionário (want V_DICT) ou lista (V_ARR), directo ou por
 * referência: s fica depois do abridor. */
static bool enter(pdf_t *d, const val_t *in, src_t *s, uint8_t want)
{
	val_t v = *in;
	if (v.t == V_REF)
		return resolve(d, s, &v) && v.t == want;
	if (v.t != want || !fid_file(d, v.fid))
		return false;
	src_file(s, fid_file(d, v.fid), v.fid, v.at);
	val_t x;
	next_val(s, &x);
	return x.t == want;
}

static src_t *snew(void) { return malloc(sizeof(src_t)); }

/* Número (directo ou por referência); def se não há. */
static long num_val(pdf_t *d, const val_t *in, long def)
{
	if (in->t == V_NUM)
		return (long)in->v;
	if (in->t != V_REF)
		return def;
	src_t *s = snew();
	if (!s)
		return def;
	val_t v = *in;
	long r = resolve(d, s, &v) && v.t == V_NUM ? (long)v.v : def;
	free(s);
	return r;
}

/* ---------------- fluxos ---------------- */

typedef struct {
	uint8_t fid;
	long data, len;
	bool flate, a85, ahx, other;
} strm_t;

static void filter_name(strm_t *st, const char *n)
{
	if (!strcmp(n, "FlateDecode") || !strcmp(n, "Fl")) st->flate = true;
	else if (!strcmp(n, "ASCIIHexDecode") || !strcmp(n, "AHx")) st->ahx = true;
	else if (!strcmp(n, "ASCII85Decode") || !strcmp(n, "A85")) st->a85 = true;
	else st->other = true;
}

/* Abre o fluxo do objecto num; extra: outras chaves do dicionário. */
static bool stream_open(pdf_t *d, int num, strm_t *st, const char *const *extra, val_t *xv, int nx)
{
	memset(st, 0, sizeof(*st));
	struct { src_t s; val_t vals[8], v; } *W = malloc(sizeof(*W));
	if (!W)
		return false;
	src_t *s = &W->s;
	bool ok = false;
	const char *keys[8] = { "Length", "Filter" };
	val_t *vals = W->vals;
	for (int i = 0; i < nx && i < 6; i++)
		keys[2 + i] = extra[i];
	if (!open_obj(d, num, s))
		goto out;
	next_val(s, &W->v);
	if (W->v.t != V_DICT)
		goto out;
	dict_get(s, keys, vals, 2 + nx);
	tok_t t;
	lex(s, &t);
	if (t.t != TK_KW || strcmp(t.s, "stream"))
		goto out;
	int c = sgetc(s);
	if (c == '\r') {
		if (sgetc(s) != '\n') sunget(s);
	} else if (c != '\n') {
		sunget(s);
	}
	st->fid = s->fid;
	st->data = spos(s);
	for (int i = 0; i < nx; i++)
		xv[i] = vals[2 + i];
	if (vals[1].t == V_NAME) {
		filter_name(st, vals[1].s);
	} else if (vals[1].t == V_ARR || vals[1].t == V_REF) {
		if (enter(d, &vals[1], s, V_ARR))
			for (int k = 0; k < 8; k++) {
				next_val(s, &W->v);
				if (W->v.t != V_NAME) break;
				filter_name(st, W->v.s);
			}
	}
	st->len = num_val(d, &vals[0], -1);
	ok = st->fid != 0 && !st->other && !(st->ahx && (st->flate || st->a85));
out:
	free(W);
	return ok;
}

typedef struct {
	FILE *f;
	long left;
} rlim_t;

static int stream_run(pdf_t *d, const strm_t *st, inf_write_fn w, void *ctx)
{
	FILE *f = fid_file(d, st->fid);
	if (!f || fseek(f, st->data, SEEK_SET) != 0)
		return -1;
	frd_t fr = { f, st->len };
	if (st->a85) {
		a85_t *ap = calloc(1, sizeof(*ap));
		if (!ap)
			return -1;
		ap->src = &fr;
		int e = 0;
		if (st->flate) {
			e = inflate_zlib(d->s, a85_read, ap, w, ctx);
		} else {
			uint8_t tmp[128];
			size_t k;
			while ((k = a85_read(ap, tmp, sizeof(tmp))) > 0)
				if (!w(ctx, tmp, k)) break;
		}
		free(ap);
		return e;
	}
	if (st->ahx && !st->flate) {
		/* ASCIIHexDecode (só, sem mais filtros) */
		uint8_t tmp[128], out[64];
		size_t k, on = 0;
		int hi = -1;
		bool end = false;
		while (!end && (k = frd(&fr, tmp, sizeof(tmp))) > 0) {
			for (size_t i = 0; i < k && !end; i++) {
				if (tmp[i] == '>') { end = true; break; }
				int v = hexd(tmp[i]);
				if (v < 0) continue;
				if (hi < 0) hi = v;
				else {
					out[on++] = (uint8_t)(hi << 4 | v);
					hi = -1;
					if (on == sizeof(out)) { if (!w(ctx, out, on)) return 0; on = 0; }
				}
			}
		}
		if (on) w(ctx, out, on);
		return 0;
	}
	if (st->flate)
		return inflate_zlib(d->s, frd, &fr, w, ctx);
	if (fr.left < 0)
		fr.left = 256 * 1024; /* sem comprimento conhecido: um limite */
	uint8_t tmp[128];
	size_t k;
	while ((k = frd(&fr, tmp, sizeof(tmp))) > 0)
		if (!w(ctx, tmp, k)) break;
	return 0;
}

/* ---------------- fontes ---------------- */

static uint32_t glyph_cp(const char *name)
{
	char n[40];
	snprintf(n, sizeof(n), "%s", name);
	char *dot = strchr(n, '.');
	if (dot && dot != n)
		*dot = 0;
	/* ligaduras "f_i" -> "fi" */
	if (strchr(n, '_')) {
		char *o = n;
		for (char *p = n; *p; p++)
			if (*p != '_') *o++ = *p;
		*o = 0;
	}
	size_t l = strlen(n);
	/* subconjuntos de fontes TrueType com nomes "gNN": o glifo 3 é quase
	 * sempre o espaço (Arial, Calibri, Cambria, Times New Roman...) */
	if (!strcmp(n, "g3") || !strcmp(n, "space"))
		return ' ';
	if (l == 7 && !strncmp(n, "uni", 3)) {
		char *e;
		unsigned long v = strtoul(n + 3, &e, 16);
		if (!*e) return (uint32_t)v;
	}
	if ((l == 5 || l == 6 || l == 7) && n[0] == 'u' && isxdigit((unsigned char)n[1])) {
		char *e;
		unsigned long v = strtoul(n + 1, &e, 16);
		if (!*e) return (uint32_t)v;
	}
	int lo = 0, hi = (int)(sizeof(PDF_GLYPHS) / sizeof(PDF_GLYPHS[0])) - 1;
	while (lo <= hi) {
		int m = (lo + hi) / 2;
		int c = strcmp(n, PDF_GLYPHS[m].name);
		if (!c) return PDF_GLYPHS[m].cp;
		if (c < 0) hi = m - 1;
		else lo = m + 1;
	}
	return 0;
}

/* Nomes sem significado ("g123", "cid45", "glyph7", "index9"): o código não
 * diz nada. Outros nomes desconhecidos ("C41" dos Type3) ficam com a base. */
static bool opaque_name(const char *n)
{
	static const char *const P[] = { "g", "cid", "glyph", "index", "G", "gid" };
	for (size_t i = 0; i < sizeof(P) / sizeof(P[0]); i++) {
		size_t l = strlen(P[i]);
		if (!strncmp(n, P[i], l) && isdigit((unsigned char)n[l])) {
			const char *q = n + l;
			while (isdigit((unsigned char)*q)) q++;
			if (!*q || *q == '.') return true;
		}
	}
	return false;
}

static void base_encoding(font_t *f, int which) /* 0 WinAnsi, 1 Standard, 2 MacRoman */
{
	for (int i = 0; i < 256; i++) {
		uint32_t cp;
		if (i < 0x80)
			cp = (which == 1 && i == 0x27) ? 0x2019 : (which == 1 && i == 0x60) ? 0x2018 : (uint32_t)i;
		else if (which == 1)
			cp = PDF_STD_HI[i - 0x80];
		else if (which == 2)
			cp = PDF_MAC_HI[i - 0x80];
		else
			cp = cp1252((uint8_t)i);
		f->one[i] = (uint16_t)cp;
	}
}

static void font_clear(pdf_t *d, font_t *f)
{
	free(f->w1);
	free(f->wr);
	free(f->one);
	free(f->r);
	free(f->pool);
	d->fbytes -= f->bytes;
	memset(f, 0, sizeof(*f));
	f->num = -1;
}

static bool font_grow(pdf_t *d, font_t *f, size_t add)
{
	if (d->fbytes + add > FONT_BUDGET)
		return false;
	d->fbytes += add;
	f->bytes += add;
	return true;
}

/* Sequência de vários caracteres: índice no pool com o bit 31. */
static uint32_t pool_add(pdf_t *d, font_t *f, const uint32_t *cps, int n)
{
	if (n > 8) n = 8;
	if (f->pn + n + 1 > f->pcap) {
		int nc = f->pcap ? f->pcap * 2 : 64;
		if (nc > 2048 || !font_grow(d, f, (size_t)(nc - f->pcap) * 4))
			return 0;
		uint32_t *np = realloc(f->pool, (size_t)nc * 4);
		if (!np)
			return 0;
		f->pool = np;
		f->pcap = nc;
	}
	uint32_t at = (uint32_t)f->pn;
	f->pool[f->pn++] = (uint32_t)n;
	for (int i = 0; i < n; i++)
		f->pool[f->pn++] = cps[i];
	return at | 0x80000000u;
}

static void font_put(pdf_t *d, font_t *f, uint32_t lo, uint32_t hi, const uint32_t *cps, int n)
{
	if (n <= 0 || hi < lo)
		return;
	uint32_t dst = cps[0];
	if (n > 1 && lo == hi) {
		dst = pool_add(d, f, cps, n);
		if (!dst)
			return;
	}
	if (!f->two) {
		if (dst & 0x80000000u) {
			if (f->npidx >= 32 || lo > 255)
				return;
			f->pidx[f->npidx] = dst;
			f->one[lo] = (uint16_t)(0xFDD0 + f->npidx++);
			return;
		}
		for (uint32_t c = lo; c <= hi && c < 256; c++)
			if (dst + (c - lo) <= 0xFFFF)
				f->one[c] = (uint16_t)(dst + (c - lo));
		return;
	}
	if (lo > 0xFFFF)
		return;
	if (hi > 0xFFFF) hi = 0xFFFF;
	if (f->rn == f->rcap) {
		int nc = f->rcap ? f->rcap * 2 : 64;
		if (nc > 4096 || !font_grow(d, f, (size_t)(nc - f->rcap) * sizeof(frange_t)))
			return;
		frange_t *nr = realloc(f->r, (size_t)nc * sizeof(frange_t));
		if (!nr)
			return;
		f->r = nr;
		f->rcap = nc;
	}
	f->r[f->rn++] = (frange_t){ (uint16_t)lo, (uint16_t)hi, dst };
}

static int frange_cmp(const void *a, const void *b)
{
	return (int)((const frange_t *)a)->lo - (int)((const frange_t *)b)->lo;
}

static void font_wput(pdf_t *d, font_t *f, long lo, long hi, double w)
{
	if (lo < 0 || hi < lo || lo > 0xFFFF)
		return;
	if (hi > 0xFFFF) hi = 0xFFFF;
	uint32_t wv = (uint32_t)(w < 0 ? 0 : w > 4000 ? 4000 : w);
	/* larguras iguais seguidas juntam-se num intervalo */
	if (f->wn && f->wr[f->wn - 1].hi + 1 == lo && f->wr[f->wn - 1].dst == wv) {
		f->wr[f->wn - 1].hi = (uint16_t)hi;
		return;
	}
	if (f->wn == f->wcap) {
		int nc = f->wcap ? f->wcap * 2 : 64;
		if (nc > 8192 || !font_grow(d, f, (size_t)(nc - f->wcap) * sizeof(frange_t)))
			return;
		frange_t *nr = realloc(f->wr, (size_t)nc * sizeof(frange_t));
		if (!nr)
			return;
		f->wr = nr;
		f->wcap = nc;
	}
	f->wr[f->wn++] = (frange_t){ (uint16_t)lo, (uint16_t)hi, wv };
}

/* --- CMap (ToUnicode) em fluxo --- */
typedef struct {
	pdf_t *d;
	font_t *f;
	int st;           /* 0 normal, 1 hex, 2 comentário, 3 nome, 4 cadeia */
	uint8_t hx[40];
	int hn, hhi, paren;
	char w[24];
	int wn;
	int mode;         /* 1 bfchar, 2 bfrange, 3 codespacerange */
	uint8_t op[2][8];
	uint8_t opn[2];
	int nops;
	bool arr;
	int ak;
	uint32_t alo;
} cm_t;

static uint32_t bytes_code(const uint8_t *b, int n)
{
	uint32_t c = 0;
	for (int i = 0; i < n && i < 4; i++)
		c = c << 8 | b[i];
	return c;
}

static int utf16_cps(const uint8_t *b, int n, uint32_t *out, int cap)
{
	int k = 0;
	for (int i = 0; i + 1 < n && k < cap; i += 2) {
		uint32_t u = (uint32_t)b[i] << 8 | b[i + 1];
		if (u >= 0xD800 && u < 0xDC00 && i + 3 < n) {
			uint32_t l = (uint32_t)b[i + 2] << 8 | b[i + 3];
			u = 0x10000 + ((u - 0xD800) << 10) + (l - 0xDC00);
			i += 2;
		}
		out[k++] = u;
	}
	return k;
}

static void cm_dst(cm_t *m, uint32_t lo, uint32_t hi, const uint8_t *dst, int dn)
{
	uint32_t cps[8];
	int n = utf16_cps(dst, dn, cps, 8);
	if (n == 1 || lo == hi) {
		font_put(m->d, m->f, lo, hi, cps, n);
	} else if (n > 1 && hi - lo < 256) {
		/* intervalo de sequências: o último carácter avança */
		for (uint32_t c = lo; c <= hi; c++) {
			font_put(m->d, m->f, c, c, cps, n);
			cps[n - 1]++;
		}
	}
}

static void cm_operand(cm_t *m, const uint8_t *b, int n, uint32_t glyph)
{
	if (m->arr) {
		/* bfrange com lista: cada elemento é o destino de um código */
		uint32_t c = m->alo + (uint32_t)m->ak++;
		if (glyph) font_put(m->d, m->f, c, c, &glyph, 1);
		else cm_dst(m, c, c, b, n);
		return;
	}
	if (m->mode == 1 && m->nops == 1) {
		uint32_t code = bytes_code(m->op[0], m->opn[0]);
		if (glyph) font_put(m->d, m->f, code, code, &glyph, 1);
		else cm_dst(m, code, code, b, n);
		m->nops = 0;
		return;
	}
	if (m->mode == 2 && m->nops == 2) {
		cm_dst(m, bytes_code(m->op[0], m->opn[0]), bytes_code(m->op[1], m->opn[1]), b, n);
		m->nops = 0;
		return;
	}
	if (m->nops < 2) {
		int k = n > 8 ? 8 : n;
		memcpy(m->op[m->nops], b, (size_t)k);
		m->opn[m->nops++] = (uint8_t)k;
	}
	if (m->mode == 3 && m->nops == 2)
		m->nops = 0;
}

static void cm_word(cm_t *m)
{
	m->w[m->wn] = 0;
	if (!strcmp(m->w, "beginbfchar")) m->mode = 1;
	else if (!strcmp(m->w, "beginbfrange")) m->mode = 2;
	else if (!strcmp(m->w, "begincodespacerange")) m->mode = 3;
	else if (!strncmp(m->w, "end", 3)) m->mode = 0;
	if (!strncmp(m->w, "begin", 5) || !strncmp(m->w, "end", 3))
		m->nops = 0;
	m->wn = 0;
}

static bool cm_write(void *ctx, const uint8_t *p, size_t n)
{
	cm_t *m = ctx;
	for (size_t i = 0; i < n; i++) {
		int c = p[i];
		switch (m->st) {
		case 1: /* <hex> */
			if (c == '>') {
				if (m->hhi >= 0 && m->hn < (int)sizeof(m->hx)) m->hx[m->hn++] = (uint8_t)(m->hhi << 4);
				m->st = 0;
				if (m->mode) cm_operand(m, m->hx, m->hn, 0);
			} else {
				int v = hexd(c);
				if (v < 0) break;
				if (m->hhi < 0) m->hhi = v;
				else {
					if (m->hn < (int)sizeof(m->hx)) m->hx[m->hn++] = (uint8_t)(m->hhi << 4 | v);
					m->hhi = -1;
				}
			}
			break;
		case 2:
			if (c == '\n' || c == '\r') m->st = 0;
			break;
		case 3: /* /nome de glifo como destino */
			if (is_ws(c) || is_delim(c)) {
				m->w[m->wn] = 0;
				m->st = 0;
				m->wn = 0;
				uint32_t g = glyph_cp(m->w);
				if (m->mode == 1 || m->arr) {
					if (g) cm_operand(m, NULL, 0, g);
					else if (m->arr) m->ak++;
					else m->nops = 0;
				}
				i--;
			} else if (m->wn < (int)sizeof(m->w) - 1) {
				m->w[m->wn++] = (char)c;
			}
			break;
		case 4:
			if (c == '(') m->paren++;
			else if (c == ')' && --m->paren == 0) m->st = 0;
			break;
		default:
			if (is_ws(c) || is_delim(c)) {
				if (m->wn) cm_word(m);
				if (c == '<') {
					m->st = 1;
					m->hn = 0;
					m->hhi = -1;
				} else if (c == '%') {
					m->st = 2;
				} else if (c == '/') {
					m->st = 3;
					m->wn = 0;
				} else if (c == '(') {
					m->st = 4;
					m->paren = 1;
				} else if (c == '[') {
					if (m->mode == 2 && m->nops == 2) {
						m->arr = true;
						m->ak = 0;
						m->alo = bytes_code(m->op[0], m->opn[0]);
					}
				} else if (c == ']') {
					if (m->arr) m->nops = 0;
					m->arr = false;
				}
			} else if (m->wn < (int)sizeof(m->w) - 1) {
				m->w[m->wn++] = (char)c;
			}
		}
	}
	return true;
}

/* Larguras: /FirstChar e /Widths (simples) ou /W e /DW da fonte
 * descendente (Type0). Sem elas, os espaços adivinham-se pelos saltos. */
static void font_widths(pdf_t *d, font_t *f, src_t *s, const val_t *v)
{
	static const char *const KD[] = { "W", "DW" };
	val_t x, w[2];
	if (!f->two) {
		long fc = num_val(d, &v[3], -1);
		if (fc < 0 || fc > 255 || !enter(d, &v[4], s, V_ARR))
			return;
		if (!font_grow(d, f, 512) || !(f->w1 = malloc(512)))
			return;
		uint16_t def = (uint16_t)(0.5 / f->wscale > 65535 ? 65535 : 0.5 / f->wscale); /* meio em */
		for (int i = 0; i < 256; i++)
			f->w1[i] = def;
		for (long c = fc; c < 256; c++) {
			next_val(s, &x);
			if (x.t == V_REF) {
				long r = num_val(d, &x, 500); /* raro: reabre a lista */
				(void)r;
				break;
			}
			if (x.t != V_NUM) break;
			f->w1[c] = (uint16_t)(x.v < 0 ? 0 : x.v > 65535 ? 65535 : x.v);
		}
		f->wid = true;
		return;
	}
	f->dw = 1000;
	if (!enter(d, &v[5], s, V_ARR))
		return;
	next_val(s, &x);
	if (x.t != V_REF || !open_obj(d, x.num, s))
		return;
	next_val(s, &x);
	if (x.t != V_DICT)
		return;
	dict_get(s, KD, w, 2);
	f->dw = (uint16_t)num_val(d, &w[1], 1000);
	f->wid = true;
	if (!enter(d, &w[0], s, V_ARR))
		return;
	/* c [w1 w2 ...]  ou  c1 c2 w */
	for (int guard = 0; guard < 65536; guard++) {
		next_val(s, &x);
		if (x.t != V_NUM) break;
		long c1 = (long)x.v;
		next_val(s, &x);
		if (x.t == V_ARR) {
			for (long c = c1;; c++) {
				next_val(s, &x);
				if (x.t != V_NUM) break;
				font_wput(d, f, c, c, x.v);
			}
		} else if (x.t == V_NUM) {
			long c2 = (long)x.v;
			next_val(s, &x);
			if (x.t != V_NUM) break;
			font_wput(d, f, c1, c2, x.v);
		} else {
			break;
		}
	}
	if (f->wn > 1) qsort(f->wr, (size_t)f->wn, sizeof(frange_t), frange_cmp);
}

static void font_load(pdf_t *d, font_t *f)
{
	static const char *const K[] = { "Subtype", "Encoding", "ToUnicode", "FirstChar", "Widths", "DescendantFonts",
		"FontMatrix" };
	static const char *const KE[] = { "BaseEncoding", "Differences" };
	struct { src_t s; val_t v[7], e[2], x; } *W = malloc(sizeof(*W));
	if (!W)
		return;
	src_t *s = &W->s;
	val_t *v = W->v, *e = W->e;
	if (!open_obj(d, f->num, s))
		goto out;
	next_val(s, &W->x);
	if (W->x.t != V_DICT)
		goto out;
	dict_get(s, K, v, 7);
	f->two = v[0].t == V_NAME && !strcmp(v[0].s, "Type0");
	f->wscale = 0.001;
	if (v[6].t == V_ARR || v[6].t == V_REF) {
		val_t fm = v[6];
		if (enter(d, &fm, s, V_ARR)) {
			next_val(s, &W->x);
			if (W->x.t == V_NUM && fabs(W->x.v) > 1e-6 && fabs(W->x.v) < 10) f->wscale = fabs(W->x.v);
		}
	}
	font_widths(d, f, s, v);
	if (!f->two) {
		if (!font_grow(d, f, 256 * 2) || !(f->one = malloc(256 * 2)))
			goto out;
		bool type1 = v[0].t == V_NAME && strcmp(v[0].s, "TrueType");
		base_encoding(f, type1 ? 1 : 0);
		f->map = true;
		const val_t *enc = &v[1];
		e[0].t = e[1].t = V_NONE;
		if (enc->t == V_REF || enc->t == V_DICT) {
			val_t ev = *enc;
			if (ev.t == V_REF && !resolve(d, s, &ev))
				ev.t = V_NONE;
			if (ev.t == V_NAME) {
				*(val_t *)&v[1] = ev;
			} else if (ev.t == V_DICT) {
				if (enc->t == V_DICT) {
					if (!enter(d, enc, s, V_DICT)) goto tounicode;
				}
				dict_get(s, KE, e, 2);
				enc = &e[0];
			}
		}
		if (enc->t == V_NAME) {
			if (!strcmp(enc->s, "WinAnsiEncoding")) base_encoding(f, 0);
			else if (!strcmp(enc->s, "MacRomanEncoding")) base_encoding(f, 2);
			else if (!strcmp(enc->s, "StandardEncoding")) base_encoding(f, 1);
		}
		if (e[1].t == V_ARR || e[1].t == V_REF) {
			if (enter(d, &e[1], s, V_ARR)) {
				int code = 0;
				for (int k = 0; k < 600; k++) {
					next_val(s, &W->x);
					if (W->x.t == V_NUM) code = (int)W->x.v;
					else if (W->x.t == V_NAME) {
						if (code >= 0 && code < 256) {
							uint32_t g = glyph_cp(W->x.s);
							if ((g || opaque_name(W->x.s)) && g <= 0xFFFF) f->one[code] = (uint16_t)g;
						}
						code++;
					} else break;
				}
			}
		}
	}
tounicode:
	if (v[2].t == V_REF) {
		strm_t st;
		if (stream_open(d, v[2].num, &st, NULL, NULL, 0)) {
			cm_t *m = calloc(1, sizeof(*m));
			if (m) {
				m->d = d;
				m->f = f;
				stream_run(d, &st, cm_write, m);
				free(m);
			}
		}
	}
	if (!f->two && f->w1 && f->one) {
		if (f->one[32] == ' ' && f->w1[32] > 0) f->spw = (float)code_width(f, 32);
		for (int c = 0; c < 256 && !f->spw; c++)
			if (f->one[c] == ' ' && f->w1[c] > 0) f->spw = (float)code_width(f, (uint32_t)c);
	}
#ifdef PDF_DEBUG
	fprintf(stderr, "fonte %d: two=%d tu=%d rn=%d wid=%d\n", f->num, f->two, v[2].t, f->rn, f->wid);
#endif
	if (f->two) {
		if (f->rn > 1) qsort(f->r, (size_t)f->rn, sizeof(frange_t), frange_cmp);
		f->ucs = !f->rn && v[1].t == V_NAME && (strstr(v[1].s, "UTF16") || strstr(v[1].s, "UCS2"));
		f->map = f->rn > 0 || f->ucs;
	}
out:
	free(W);
}

static font_t *font_get(pdf_t *d, int num)
{
	font_t *slot = NULL;
	for (int i = 0; i < MAXF; i++)
		if (d->fonts[i].num == num) {
			d->fonts[i].stamp = d->stamp;
			return &d->fonts[i];
		}
	for (int i = 0; i < MAXF && !slot; i++)
		if (d->fonts[i].num < 0)
			slot = &d->fonts[i];
	/* sem lugar: a mais antiga que não é desta página */
	if (!slot)
		for (int i = 0; i < MAXF; i++)
			if (d->fonts[i].stamp != d->stamp && (!slot || d->fonts[i].stamp < slot->stamp))
				slot = &d->fonts[i];
	if (!slot)
		return NULL;
	font_clear(d, slot);
	/* pouca memória: liberta fontes de outras páginas */
	for (int i = 0; i < MAXF && d->fbytes > FONT_BUDGET / 2; i++)
		if (d->fonts[i].num >= 0 && d->fonts[i].stamp != d->stamp)
			font_clear(d, &d->fonts[i]);
	slot->num = num;
	slot->stamp = d->stamp;
	font_load(d, slot);
	return slot;
}

static void emit_code(cp_t *c, font_t *f, uint32_t code)
{
	uint32_t v = 0;
	if (!f->two) {
		v = f->one[code & 0xFF];
		if (v >= 0xFDD0 && v < 0xFDD0 + 32)
			v = (int)(v - 0xFDD0) < f->npidx ? f->pidx[v - 0xFDD0] : 0;
	} else if (f->ucs) {
		v = code;
	} else {
		int lo = 0, hi = f->rn - 1, at = -1;
		while (lo <= hi) {
			int m = (lo + hi) / 2;
			if (f->r[m].lo <= code) { at = m; lo = m + 1; }
			else hi = m - 1;
		}
		/* intervalos sobrepostos: procura para trás */
		for (int k = at; k >= 0 && k > at - 8; k--)
			if (code >= f->r[k].lo && code <= f->r[k].hi) {
				v = f->r[k].dst & 0x80000000u ? f->r[k].dst : f->r[k].dst + (code - f->r[k].lo);
				break;
			}
	}
	if (v & 0x80000000u) {
		uint32_t at = v & 0x7FFFFFFFu;
		if (at < (uint32_t)f->pn) {
			uint32_t n = f->pool[at];
			for (uint32_t k = 0; k < n && at + 1 + k < (uint32_t)f->pn; k++)
				pend_cp(c, f->pool[at + 1 + k]);
		}
	} else if (v) {
		pend_cp(c, v);
	}
}

static bool widths(const cp_t *c)
{
	return c->pdf && c->font && c->font->map && c->font->wid;
}

static double code_width(const font_t *f, uint32_t code)
{
	if (!f->two)
		return f->w1 ? f->w1[code & 0xFF] * f->wscale * 1000.0 : 500;
	int lo = 0, hi = f->wn - 1;
	while (lo <= hi) {
		int m = (lo + hi) / 2;
		if (code < f->wr[m].lo) hi = m - 1;
		else if (code > f->wr[m].hi) lo = m + 1;
		else return f->wr[m].dst;
	}
	return f->dw;
}

static bool font_text(cp_t *c, const uint8_t *s, int n)
{
	font_t *f = c->font;
	if (!c->pdf || !f || !f->map)
		return false;
	if (f->wid) {
		/* espaço entre palavras: o texto começa longe de onde o anterior acabou */
		double ux = c->tm_e + c->tm_a * c->x;
		double em = fabs(c->fs * c->tm_a);
		/* metade do espaço da fonte, ou 0,18 em se não se sabe */
		double gap = f->spw > 0 && f->spw < 1000 * f->wscale * 1000 ? f->spw / 1000.0 * em * 0.5 : em * 0.18;
		if (c->have_end && fabs(c->cur_y - c->end_uy) < em * 0.5 + 0.01 && ux - c->end_ux > gap)
			pend_cp(c, ' ');
	}
	double adv = 0;
	int step = f->two ? 2 : 1;
	for (int i = 0; i + step - 1 < n; i += step) {
		uint32_t code = f->two ? ((uint32_t)s[i] << 8 | s[i + 1]) : s[i];
		emit_code(c, f, code);
		adv += code_width(f, code) / 1000.0 * c->fs + c->tc + (!f->two && code == 32 ? c->tw : 0);
	}
	c->x += adv;
	c->sadv += adv;
	c->end_ux = c->tm_e + c->tm_a * c->x;
	c->end_uy = c->cur_y;
	c->have_end = true;
	c->good++;
	return true;
}

static void on_font(cp_t *c)
{
	pdf_t *d = c->pdf;
	if (!d)
		return;
	c->font = NULL;
	for (int i = 0; i < d->nf; i++)
		if (!strcmp(d->fmap[i].name, c->name)) {
			c->font = d->fmap[i].f;
			return;
		}
}

static void on_do(cp_t *c)
{
	pdf_t *d = c->pdf;
	if (!d)
		return;
	for (int i = 0; i < d->nx; i++)
		if (!strcmp(d->xmap[i].name, c->name)) {
			int num = d->xmap[i].num;
			for (int k = 0; k < d->nxd; k++)
				if (d->xdone[k] == num) return;
			for (int k = 0; k < d->nxq; k++)
				if (d->xq[k] == num) return;
			if (d->nxq < 16) d->xq[d->nxq++] = num;
			return;
		}
}

/* Acrescenta ao fim do ficheiro lateral; devolve a posição (-1 se falhou). */
static long side_append(pdf_t *d, const void *p, size_t n)
{
	if (fseek(d->side, 0, SEEK_END) != 0)
		return -1;
	long at = ftell(d->side);
	return fwrite(p, 1, n, d->side) == n ? at : -1;
}

/* ---------------- títulos ----------------
 * O PDF não diz o que é título: adivinha-se pelo tamanho da letra. Cada
 * parágrafo fica registado (posição, tamanho, comprimento) num ficheiro
 * temporário; no fim, o tamanho mais usado é o do texto, e os parágrafos
 * curtos com letra bem maior são títulos (teclas H e C do leitor). */
static void par_close(pdf_t *d)
{
	if (!d->par_open)
		return;
	d->par_open = false;
	uint32_t len = d->o->chars - d->par_chars;
	uint8_t b[13];
	b[0] = 'H';
	memcpy(b + 1, &d->par_off, 4);
	memcpy(b + 5, &len, 4);
	memcpy(b + 9, &d->par_size, 4);
	side_append(d, b, 13);
}

static void on_par(cp_t *c)
{
	pdf_t *d = c->pdf;
	if (!d || !d->p2)
		return;
	par_close(d);
	d->par_open = true;
	d->par_off = d->o->par_start;
	d->par_chars = d->o->chars - 1;
	d->par_size = (float)fabs(c->fs * c->tm_a);
}

/* Próximo registo de parágrafo da zona da 2.ª passagem (salta as listas). */
static bool next_par(pdf_t *d, uint32_t *off, uint32_t *len, float *sz)
{
	uint8_t b[12];
	int tag;
	while ((tag = fgetc(d->side)) != EOF) {
		if (fread(b, 1, tag == 'H' ? 12 : 4, d->side) != (tag == 'H' ? 12u : 4u))
			return false;
		if (tag == 'H') {
			memcpy(off, b, 4);
			memcpy(len, b + 4, 4);
			memcpy(sz, b + 8, 4);
			return true;
		}
		uint32_t n;
		memcpy(&n, b, 4);
		if (tag != 'K' || fseek(d->side, (long)n * 4, SEEK_CUR) != 0)
			return false;
	}
	return false;
}

static __attribute__((noinline)) void headings(pdf_t *d)
{
	par_close(d);
	if (!d->o->idx || !d->p2)
		return;
	enum { NB = 48 };
	int *key = malloc(NB * sizeof(int));
	uint32_t *wgt = malloc(NB * sizeof(uint32_t));
	if (!key || !wgt) {
		free(key);
		free(wgt);
		return;
	}
	int nb = 0;
	uint32_t off, len;
	float sz;
	fflush(d->side);
	fseek(d->side, d->p2, SEEK_SET);
	while (next_par(d, &off, &len, &sz)) {
		int k = (int)(sz * 2 + 0.5f), i;
		for (i = 0; i < nb && key[i] != k; i++)
			;
		if (i == nb) {
			if (nb == NB) continue;
			key[nb] = k;
			wgt[nb++] = 0;
		}
		wgt[i] += len;
	}
	int best = -1;
	for (int i = 0; i < nb; i++)
		if (best < 0 || wgt[i] > wgt[best]) best = i;
	float body = best >= 0 ? key[best] / 2.0f : 0;
	free(key);
	free(wgt);
	if (body <= 0)
		return;
	fseek(d->side, d->p2, SEEK_SET);
	int n = 0;
	while (next_par(d, &off, &len, &sz) && n < 4096) {
		if (sz >= body * 1.15f && len >= 2 && len <= 160) {
			uint8_t o[4] = { (uint8_t)off, (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)(off >> 24) };
			if (fwrite(o, 1, 4, d->o->idx) != 4) break;
			d->o->heads++;
			n++;
		}
	}
}

/* Fontes e XObjects dos recursos (directos ou por referência). */
static void load_resources(pdf_t *d, const val_t *res)
{
	static const char *const K[] = { "Font", "XObject" };
	struct { src_t s; val_t v[2], k, x; } *W = malloc(sizeof(*W));
	d->nf = d->nx = 0;
	if (!W)
		return;
	src_t *s = &W->s;
	val_t *v = W->v;
	if (!enter(d, res, s, V_DICT))
		goto out;
	dict_get(s, K, v, 2);
	if (enter(d, &v[0], s, V_DICT)) {
		for (int g = 0; g < 256; g++) {
			next_val(s, &W->k);
			if (W->k.t != V_NAME) break;
			next_val(s, &W->x);
			if (W->x.t == V_REF && d->nf < MAXFMAP) {
				/* a fonte lê-se com outro leitor: guardar a posição */
				long at = spos(s);
				fmap_t *fm = &d->fmap[d->nf];
				snprintf(fm->name, sizeof(fm->name), "%s", W->k.s);
				d->nf++;
				fm->f = font_get(d, W->x.num);
				src_file(s, s->f, s->fid, at);
			} else {
				skip_val(s, &W->x);
			}
		}
	}
	if (enter(d, &v[1], s, V_DICT)) {
		for (int g = 0; g < 256; g++) {
			next_val(s, &W->k);
			if (W->k.t != V_NAME) break;
			next_val(s, &W->x);
			if (W->x.t == V_REF && d->nx < MAXXMAP) {
				snprintf(d->xmap[d->nx].name, sizeof(d->xmap[0].name), "%s", W->k.s);
				d->xmap[d->nx++].num = W->x.num;
			} else {
				skip_val(s, &W->x);
			}
		}
	}
out:
	free(W);
}

/* ---------------- páginas ---------------- */

static bool feed_stream(pdf_t *d, int num)
{
	strm_t st;
	if (!stream_open(d, num, &st, NULL, NULL, 0))
		return true;
	cp_t *c = d->c;
	cp_reset(c);
	c->pdf = d;
	cw_t w = { c, d->p, 0 };
	stream_run(d, &st, cwrite, &w);
	end_token(c);
	to_break(d->o);
	return !d->p->cancel;
}

static void do_forms(pdf_t *d, const val_t *page_res)
{
	static const char *const K[] = { "Subtype", "Resources" };
	for (int guard = 0; guard < 16 && d->nxq > 0; guard++) {
		int num = d->xq[--d->nxq];
		if (d->nxd < 16) d->xdone[d->nxd++] = num;
		strm_t st;
		val_t v[2];
		if (!stream_open(d, num, &st, K, v, 2) || v[0].t != V_NAME || strcmp(v[0].s, "Form"))
			continue;
		load_resources(d, v[1].t != V_NONE ? &v[1] : page_res);
		if (!feed_stream(d, num))
			return;
	}
}

static int do_page(pdf_t *d, const val_t *contents, const val_t *res)
{
	d->stamp++;
	d->nxq = d->nxd = 0;
	load_resources(d, res);
	int *list = malloc(MAXCONT * sizeof(int));
	if (!list)
		return CONV_ERR_NOMEM;
	int n = 0;
	src_t *s = snew();
	if (s) {
		val_t v = *contents, x;
		if (v.t == V_REF) {
			/* referência a um fluxo, ou a uma lista */
			if (open_obj(d, v.num, s)) {
				next_val(s, &x);
				if (x.t == V_DICT) list[n++] = v.num;
				else if (x.t == V_ARR) v.t = V_ARR, v.fid = x.fid, v.at = x.at;
			}
		}
		if (v.t == V_ARR && enter(d, &v, s, V_ARR))
			while (n < MAXCONT) {
				next_val(s, &x);
				if (x.t != V_REF) break;
				list[n++] = x.num;
			}
		free(s);
	}
	for (int i = 0; i < n; i++)
		if (!feed_stream(d, list[i]))
			break;
	free(list);
	if (d->nxq && !d->p->cancel)
		do_forms(d, res);
	if (d->p->cancel)
		return CONV_ERR_CANCEL;
	d->page_i++;
	long done = d->size * 2 / 5 + (d->pages > 0 ? d->size * 3 / 5 * (d->page_i > d->pages ? d->pages : d->page_i) / d->pages : 0);
	return prog_report(d->p, done) ? CONV_OK : CONV_ERR_CANCEL;
}

/* Percorre a árvore; res: recursos herdados. */
static int walk(pdf_t *d, int node, const val_t *res, int depth)
{
	static const char *const K[] = { "Type", "Kids", "Resources", "Contents" };
	if (depth > 24 || d->page_i >= MAXPAGES || ++d->visits > 4 * MAXPAGES)
		return CONV_OK;
	struct { src_t s; val_t v[4], x; } *W = malloc(sizeof(*W));
	if (!W)
		return CONV_ERR_NOMEM;
	src_t *s = &W->s;
	val_t *v = W->v;
	if (!open_obj(d, node, s)) {
		free(W);
		return CONV_OK;
	}
	next_val(s, &W->x);
	if (W->x.t != V_DICT) {
		free(W);
		return CONV_OK;
	}
	dict_get(s, K, v, 4);
	val_t myres = v[2].t != V_NONE ? v[2] : *res;
	bool is_node = v[1].t != V_NONE && !(v[0].t == V_NAME && !strcmp(v[0].s, "Page"));
	if (!is_node) {
		val_t cont = v[3];
		free(W);
		return cont.t != V_NONE ? do_page(d, &cont, &myres) : CONV_OK;
	}
	/* filhos: para o ficheiro lateral (a lista pode ser enorme) */
	uint8_t hdr[5] = { 'K', 0, 0, 0, 0 };
	long base = side_append(d, hdr, 5);
	uint32_t count = 0;
	if (base >= 0 && enter(d, &v[1], s, V_ARR)) {
		for (;;) {
			next_val(s, &W->x);
			if (W->x.t != V_REF) break;
			uint8_t b[4] = { (uint8_t)W->x.num, (uint8_t)(W->x.num >> 8), (uint8_t)(W->x.num >> 16), (uint8_t)(W->x.num >> 24) };
			if (side_append(d, b, 4) < 0) break;
			if (++count >= MAXPAGES) break;
		}
	}
	free(W);
	if (base < 0)
		return CONV_ERR_WRITE;
	fseek(d->side, base + 1, SEEK_SET);
	fwrite(&count, 1, 4, d->side);
	int r = CONV_OK;
	for (uint32_t i = 0; i < count && r == CONV_OK; i++) {
		uint8_t b[4];
		if (fseek(d->side, base + 5 + (long)i * 4, SEEK_SET) != 0 || fread(b, 1, 4, d->side) != 4)
			break;
		int kid = (int)((uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24);
		if (kid != node)
			r = walk(d, kid, &myres, depth + 1);
	}
	return r;
}

/* ---------------- 1.ª passagem ---------------- */

static void trailer_dict(pdf_t *d, const uint8_t *p, long n)
{
	static const char *const K[] = { "Root", "Encrypt" };
	src_t *s = snew();
	if (!s)
		return;
	val_t v[2], x;
	src_mem(s, p, n);
	next_val(s, &x);
	if (x.t == V_DICT) {
		dict_get(s, K, v, 2);
		if (v[0].t == V_REF) d->root = v[0].num;
		if (v[1].t != V_NONE) d->encrypted = true;
	}
	free(s);
}

static bool side_write(void *ctx, const uint8_t *p, size_t n)
{
	pdf_t *d = ctx;
	return fwrite(p, 1, n, d->side) == n;
}

/* Fluxo de objectos: descomprime para o ficheiro lateral e indexa. Devolve
 * os bytes comprimidos usados (0 se não deu). */
static long objstm(pdf_t *d, const uint8_t *dict, long dl, long data)
{
	static const char *const K[] = { "N", "First", "Filter" };
	src_t *s = snew();
	if (!s)
		return 0;
	val_t v[3], x;
	long used = 0;
	src_mem(s, dict, dl);
	next_val(s, &x);
	if (x.t != V_DICT)
		goto out;
	dict_get(s, K, v, 3);
	long nobj = v[0].t == V_NUM ? (long)v[0].v : -1, first = v[1].t == V_NUM ? (long)v[1].v : -1;
	if (nobj <= 0 || nobj > 100000 || first < 0 || v[2].t != V_NAME || strcmp(v[2].s, "FlateDecode"))
		goto out;
	fseek(d->side, 0, SEEK_END);
	long base = ftell(d->side);
	if (fseek(d->in, data, SEEK_SET) != 0)
		goto out;
	frd_t fr = { d->in, -1 };
	int e = inflate_zlib(d->s, frd, &fr, side_write, d);
	if (e != INF_OK)
		goto out;
	used = (long)inflate_consumed(d->s);
	fflush(d->side);
	src_file(s, d->side, 2, base);
	for (long i = 0; i < nobj; i++) {
		tok_t a, b;
		lex(s, &a);
		lex(s, &b);
		if (a.t != TK_NUM || b.t != TK_NUM)
			break;
		ix_set(d, (int)a.v, 2, (uint32_t)(base + first + (long)b.v));
	}
out:
	free(s);
	return used;
}

static int pass1(pdf_t *d)
{
	uint8_t *b = malloc(WIN);
	if (!b)
		return CONV_ERR_NOMEM;
	long pos = 0;
	bool fresh = true;
	int r = CONV_OK;
	for (;;) {
		if (fseek(d->in, pos, SEEK_SET) != 0)
			break;
		long n = (long)fread(b, 1, WIN, d->in);
		if (n < 8)
			break;
		bool last = pos + n >= d->size;
		long lim = last ? n : n - KEEP;
		long start = fresh ? 0 : 32;
		long resume = -1;
		/* "trailer << ... >>" (PDF com xref clássico) */
		for (long t = start; (t = find(b, n, "trailer", t)) >= 0 && t < lim; t += 7)
			trailer_dict(d, b + t + 7, n - t - 7);
		for (long i = start; (i = find(b, n, "obj", i)) >= 0 && i < lim; i += 3) {
			if (i + 3 < n && !is_ws(b[i + 3]) && !is_delim(b[i + 3]))
				continue;
			long j = i - 1;
			if (j < 0 || !is_ws(b[j])) continue;
			while (j >= 0 && is_ws(b[j])) j--;
			long ge = j;
			while (j >= 0 && isdigit(b[j])) j--;
			if (j == ge || j < 0 || !is_ws(b[j])) continue;
			while (j >= 0 && is_ws(b[j])) j--;
			long ne = j;
			while (j >= 0 && isdigit(b[j])) j--;
			if (j == ne || ne - j > 8) continue;
			if (j >= 0 && !is_ws(b[j]) && !is_delim(b[j])) continue;
			int num = atoi((const char *)b + j + 1);
			ix_set(d, num, 1, (uint32_t)(pos + j + 1));
			long so = find(b, n, "stream", i + 3), eo = find(b, n, "endobj", i + 3);
			bool is_stream = so >= 0 && (eo < 0 || so < eo);
			long dend = is_stream ? so : eo >= 0 ? eo : n;
			const uint8_t *dict = b + i + 3;
			long dl = dend - (i + 3);
			if (dl > KEEP) dl = KEEP;
			if (find(dict, dl, "/Catalog", 0) >= 0 && !d->catalog)
				d->catalog = num;
			if (is_stream && find(dict, dl, "/XRef", 0) >= 0)
				trailer_dict(d, dict, dl);
			if (is_stream && find(dict, dl, "/ObjStm", 0) >= 0) {
				long at = so + 6;
				if (at < n && b[at] == '\r') at++;
				if (at < n && b[at] == '\n') at++;
				long used = objstm(d, dict, dl, pos + at);
				if (used > 0) {
					resume = pos + at + used;
					break;
				}
			}
		}
		if (!prog_report(d->p, (resume > 0 ? resume : pos + lim) * 2 / 5)) {
			r = CONV_ERR_CANCEL;
			break;
		}
		if (resume > 0) {
			pos = resume;
			fresh = true;
			continue;
		}
		if (last)
			break;
		pos += lim - 32;
		fresh = false;
	}
	free(b);
	return r;
}

/* ---------------- entrada ---------------- */

static __attribute__((noinline)) int structured(pdf_t *d)
{
	int r = pass1(d);
	if (r != CONV_OK)
		return r;
	if (d->encrypted)
		return CONV_ERR_PROTECTED;
	fseek(d->side, 0, SEEK_END);
	d->p2 = ftell(d->side);
	if (d->p2 <= 0) {
		/* zona da 2.ª passagem nunca na posição 0 (0 = sem zona) */
		uint8_t z = 0;
		fwrite(&z, 1, 1, d->side);
		d->p2 = 1;
	}
	static const char *const K[] = { "Pages" };
	static const char *const KP[] = { "Count" };
	int roots[2] = { d->root, d->catalog };
	for (int k = 0; k < 2; k++) {
		if (!roots[k] || (k == 1 && roots[1] == roots[0]))
			continue;
		struct { src_t s; val_t v, x, cnt; } *W = malloc(sizeof(*W));
		if (!W)
			return CONV_ERR_NOMEM;
		src_t *s = &W->s;
		val_t *vp = &W->v;
		bool ok = open_obj(d, roots[k], s);
		if (ok) {
			next_val(s, &W->x);
			ok = W->x.t == V_DICT;
		}
		if (ok) {
			dict_get(s, K, vp, 1);
			ok = vp->t == V_REF;
		}
		if (ok && enter(d, vp, s, V_DICT)) {
			dict_get(s, KP, &W->cnt, 1);
			d->pages = num_val(d, &W->cnt, 0);
		}
		int pages_root = vp->num;
		free(W);
		if (!ok)
			continue;
		val_t nores = { .t = V_NONE };
		d->page_i = 0;
		r = walk(d, pages_root, &nores, 0);
		if (r != CONV_OK || d->page_i > 0)
			return r;
	}
	return CONV_ERR_FORMAT; /* sem páginas: método antigo */
}

int conv_pdf(FILE *in, tout_t *o, conv_prog_t *p, const char *tmpbase)
{
	char head[8];
	rewind(in);
	if (fread(head, 1, 5, in) != 5 || memcmp(head, "%PDF-", 5))
		return CONV_ERR_FORMAT;
	pdf_t *d = calloc(1, sizeof(*d));
	if (!d)
		return CONV_ERR_NOMEM;
	int r = CONV_ERR_NOMEM;
	d->in = in;
	fseek(in, 0, SEEK_END);
	d->size = ftell(in);
	rewind(in);
	d->o = o;
	d->p = p;
	for (int i = 0; i < MAXF; i++)
		d->fonts[i].num = -1;
	static const char *const EXT[2] = { ".pix", ".pob" };
	for (int i = 0; i < 2; i++)
		snprintf(d->path[i], sizeof(d->path[i]), "%s%s", tmpbase, EXT[i]);
	d->ix = fopen(d->path[0], "w+b");
	d->side = fopen(d->path[1], "w+b");
	d->s = inflate_new();
	d->c = calloc(1, sizeof(cp_t));
	if (d->ix && d->side && d->s && d->c) {
		d->c->o = o;
		uint32_t before = o->chars;
		r = structured(d);
		hyphen_out(d->c, false);
		if (r == CONV_OK)
			headings(d);
		if (r == CONV_OK && o->chars == before && !p->cancel)
			r = CONV_ERR_FORMAT;
	} else if (!d->ix || !d->side) {
		r = CONV_ERR_WRITE;
	}
	for (int i = 0; i < MAXF; i++)
		if (d->fonts[i].num >= 0) font_clear(d, &d->fonts[i]);
	inflate_free(d->s);
	free(d->c);
	if (d->ix) fclose(d->ix);
	if (d->side) fclose(d->side);
	for (int i = 0; i < 2; i++)
		remove(d->path[i]);
	free(d);
	if (r == CONV_ERR_FORMAT || r == CONV_ERR_NOMEM) {
		/* estrutura ilegível (ou sem texto pelas páginas): método antigo */
		if (p->cancel)
			return CONV_ERR_CANCEL;
		rewind(in);
		r = scan_all(in, o, p);
	}
	return r;
}
