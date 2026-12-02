/*
 * Motor de aventuras do cartão (ver motor.h e docs/Escrever-jogos.md).
 *
 * Formato, em resumo: linhas "PALAVRA: valor", com a palavra-chave em
 * maiúsculas no início da linha. Blocos: JOGO, SALA, OBJECTO, TEMA,
 * QUANDO. Os textos (TEXTO, INTRODUCAO, SOBRE) podem continuar nas linhas
 * seguintes, até à próxima palavra-chave. Linhas começadas por # são
 * comentários. {o|a|e} escolhe conforme a personagem; {nome} é o nome dela.
 *
 * Identificadores (salas, objectos, temas, marcas e contadores) partilham
 * uma tabela de símbolos; o estado do jogo é um número por símbolo (val):
 * marcas 0/1, contadores, e a localização de cada objecto.
 */
#include "motor.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---------------- estruturas ---------------- */

enum { K_FLAG = 0, K_SALA, K_OBJ, K_TEMA, K_ACCAO, K_ANY, K_MIM };
/* símbolos reservados: * (qualquer) e mim (Usar em mim) */
#define SYM_ANY 1
#define SYM_MIM 2
enum { T_COISA, T_FIXO, T_PESSOA };
/* localização de um objecto (em val[]) */
#define LOC_NENHURES 0
#define LOC_MOCHILA (-1)
#define LOC_SALA(sym) ((int16_t)((sym) + 1))

/* verbos das regras: os do menu e dois acontecimentos */
enum { RV_ENTRAR = MV_COUNT, RV_DEPOIS };

typedef struct { uint32_t off; uint32_t len; uint16_t line; } txt_t;

typedef struct {
	uint16_t name;   /* no pool */
	uint8_t kind;
	uint8_t used_as; /* para os erros: como foi usado pela primeira vez */
	uint16_t line;   /* onde foi usado pela primeira vez */
	uint16_t idx;    /* índice em rooms/objs/topics */
} sym_t;

typedef struct { uint16_t sym, name; txt_t txt; uint16_t enter_snd; uint16_t line; } room_t;

/* imagens e sons de fundo de uma sala, com condições (a primeira que serve) */
enum { VAR_IMG, VAR_AMB };
typedef struct { uint16_t room, file, c0, nc; uint8_t kind; txt_t legend; uint16_t line; } variant_t;
typedef struct { uint16_t sym, name; txt_t txt; uint8_t type; uint16_t where; uint16_t line; } obj_t;
typedef struct { uint16_t sym, name; } topic_t;
typedef struct { uint16_t from, to, label, line; } exit_t;

enum { C_SALA, C_TEM, C_AQUI, C_FLAG, C_CMP, C_ACASO, C_PERSONAGEM };
enum { CMP_EQ, CMP_NE, CMP_LT, CMP_LE, CMP_GT, CMP_GE };
typedef struct { uint8_t op, neg, cmp; uint16_t a; int16_t n; } cond_t;

enum { A_MARCA, A_DESMARCA, A_SOMA, A_POE, A_PONTOS, A_GANHA, A_PERDE, A_COLOCA, A_VAI, A_SOM, A_MORRE,
	   A_VENCE, A_DESCREVE };
typedef struct { uint8_t op; uint16_t a, b; int16_t n; } act_t;

typedef struct {
	uint8_t verb;
	uint16_t a, b;        /* símbolos (0 = nenhum) */
	uint16_t c0, nc, a0, na;
	txt_t txt;
	uint16_t label;       /* NOME: (Tentar) no pool, 0 = nenhum */
	uint16_t line;
} rule_t;

#define MAX_SYMS 1000

struct motor {
	FILE *f;
	long fsize;
	char *pool;
	size_t pool_n, pool_cap;
	sym_t *syms;
	int nsym, cap_sym;
	room_t *rooms;
	int nroom, cap_room;
	obj_t *objs;
	int nobj, cap_obj;
	topic_t *topics;
	int ntopic, cap_topic;
	exit_t *exits;
	int nexit, cap_exit;
	rule_t *rules;
	int nrule, cap_rule;
	variant_t *vars;
	int nvar, cap_var;
	cond_t *conds;
	int ncond, cap_cond;
	act_t *acts;
	int nact, cap_act;
	/* cabeçalho */
	uint16_t title, author, chars[3], base;
	bool no_lists, any_image;
	int nchars;
	uint16_t start;
	int max_score;
	txt_t intro, about;
	/* estado */
	int16_t *val;
	uint16_t room;
	uint8_t character;
	int16_t score;
	uint16_t moves;
	uint32_t rnd;
	int result; /* durante motor_act */
	bool used[MV_COUNT];
};

/* ---------------- memória ---------------- */

static bool grow(void **p, int *cap, int n, size_t sz)
{
	if (n < *cap)
		return true;
	int nc = *cap ? *cap * 2 : 16;
	void *q = realloc(*p, (size_t)nc * sz);
	if (!q)
		return false;
	*p = q;
	*cap = nc;
	return true;
}
/* encolhe para n elementos (sem nada se falhar: fica o que estava) */
static void shrink(void **p, size_t n, size_t sz)
{
	if (*p && n) {
		void *q = realloc(*p, n * sz);
		if (q)
			*p = q;
	}
}
#define SHRINK(p, n, sz) shrink((void **)&(p), (size_t)(n), (sz))
#define GROW(m, arr, n, cap) grow((void **)&(m)->arr, &(m)->cap, (m)->n, sizeof(*(m)->arr))

static uint16_t pool_add(motor_t *m, const char *s)
{
	size_t l = strlen(s) + 1;
	if (m->pool_n + l > 65535)
		return 0;
	if (m->pool_n + l > m->pool_cap) {
		size_t nc = m->pool_cap ? m->pool_cap * 2 : 1024;
		while (nc < m->pool_n + l) nc *= 2;
		if (nc > 65536) nc = 65536;
		char *q = realloc(m->pool, nc);
		if (!q)
			return 0;
		m->pool = q;
		m->pool_cap = nc;
	}
	memcpy(m->pool + m->pool_n, s, l);
	uint16_t r = (uint16_t)m->pool_n;
	m->pool_n += l;
	return r;
}

static const char *P(const motor_t *m, uint16_t o) { return m->pool + o; }

/* ---------------- texto ---------------- */

/* Minúsculas só no ASCII e nas vogais acentuadas mais comuns (UTF-8 C3 xx) */
static void lower_id(char *s)
{
	for (unsigned char *p = (unsigned char *)s; *p; p++) {
		if (*p >= 'A' && *p <= 'Z')
			*p = (unsigned char)(*p + 32);
		else if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0x9E && p[1] != 0x97) {
			p[1] = (unsigned char)(p[1] + 0x20);
			p++;
		}
	}
}

static char *trim(char *s)
{
	while (*s == ' ' || *s == '\t') s++;
	size_t n = strlen(s);
	while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = 0;
	return s;
}

/* palavra seguinte (separada por espaços); devolve NULL no fim */
static char *word(char **p)
{
	char *s = *p;
	while (*s == ' ' || *s == '\t') s++;
	if (!*s)
		return NULL;
	char *w = s;
	while (*s && *s != ' ' && *s != '\t') s++;
	if (*s)
		*s++ = 0;
	*p = s;
	return w;
}

/* ---------------- símbolos ---------------- */

static int sym_find(const motor_t *m, const char *id)
{
	for (int i = 1; i < m->nsym; i++)
		if (!strcmp(P(m, m->syms[i].name), id))
			return i;
	return 0;
}

/* Símbolo de um identificador (cria se não existe). 0 se falhar. */
static int sym_get(motor_t *m, const char *raw, int line)
{
	char id[100];
	snprintf(id, sizeof(id), "%s", raw);
	lower_id(id);
	int s = sym_find(m, id);
	if (s)
		return s;
	if (m->nsym >= MAX_SYMS || !GROW(m, syms, nsym, cap_sym))
		return 0;
	uint16_t n = pool_add(m, id);
	if (!n)
		return 0;
	m->syms[m->nsym] = (sym_t){ n, K_FLAG, 0, (uint16_t)line, 0 };
	return m->nsym++;
}

int motor_find(const motor_t *m, const char *id);
static bool cond_ok(motor_t *m, const cond_t *c);

/* ---------------- leitura do ficheiro ---------------- */

typedef struct {
	FILE *f;
	char buf[512];
	int pos, len;
	long off; /* posição do próximo byte */
} rd_t;

static int rd_get(rd_t *r)
{
	if (r->pos >= r->len) {
		r->len = (int)fread(r->buf, 1, sizeof(r->buf), r->f);
		r->pos = 0;
		if (r->len <= 0)
			return -1;
	}
	r->off++;
	return (unsigned char)r->buf[r->pos++];
}

/* Lê uma linha (no máximo cap-1 bytes guardados; o resto descarta-se).
 * Devolve false no fim do ficheiro. */
static bool rd_line(rd_t *r, char *line, size_t cap, long *start)
{
	*start = r->off;
	size_t n = 0;
	int c;
	bool any = false;
	while ((c = rd_get(r)) >= 0) {
		any = true;
		if (c == '\n')
			break;
		if (n + 1 < cap)
			line[n++] = (char)c;
	}
	line[n] = 0;
	if (n && line[n - 1] == '\r')
		line[--n] = 0;
	return any;
}

/* Palavra-chave no início da linha: letras maiúsculas (com acentos) e ':'.
 * Escreve-a sem acentos em kw e devolve o resto da linha, ou NULL. */
static char *keyword(char *line, char *kw, size_t cap)
{
	unsigned char *p = (unsigned char *)line;
	size_t n = 0;
	while (*p) {
		char c = 0;
		if (*p >= 'A' && *p <= 'Z') {
			c = (char)*p;
			p++;
		} else if (*p == 0xC3 && p[1]) {
			switch (p[1]) {
			case 0x80: case 0x81: case 0x82: case 0x83: c = 'A'; break;
			case 0x87: c = 'C'; break;
			case 0x89: case 0x8A: c = 'E'; break;
			case 0x8D: c = 'I'; break;
			case 0x93: case 0x94: case 0x95: c = 'O'; break;
			case 0x9A: c = 'U'; break;
			default: return NULL;
			}
			p += 2;
		} else {
			break;
		}
		if (n + 1 < cap)
			kw[n++] = c;
	}
	kw[n] = 0;
	if (n < 2 || *p != ':')
		return NULL;
	return (char *)p + 1;
}

/* ---------------- carregar ---------------- */

typedef struct {
	motor_t *m;
	char *err;
	size_t errcap;
	bool failed;
	int line;
} ld_t;

static void fail(ld_t *L, int line, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void fail(ld_t *L, int line, const char *fmt, ...)
{
	if (L->failed)
		return;
	L->failed = true;
	int n = snprintf(L->err, L->errcap, "Linha %d: ", line);
	if (n < 0 || (size_t)n >= L->errcap)
		return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(L->err + n, L->errcap - (size_t)n, fmt, ap);
	va_end(ap);
}

static const char *const VERB_WORDS[] = { "olhar", "falar", "apanhar", "usar", "dar", "ir", "tentar", "mochila",
	                                      "entrar", "depois" };

static int verb_of(const char *w)
{
	char b[32];
	snprintf(b, sizeof(b), "%s", w);
	lower_id(b);
	for (int i = 0; i < (int)(sizeof(VERB_WORDS) / sizeof(VERB_WORDS[0])); i++)
		if (!strcmp(b, VERB_WORDS[i]))
			return i == MV_MOCHILA ? -1 : i;
	if (!strcmp(b, "examinar") || !strcmp(b, "ver"))
		return MV_OLHAR;
	if (!strcmp(b, "pegar") || !strcmp(b, "levar"))
		return MV_APANHAR;
	return -1;
}

/* número inteiro com sinal; false se não é número */
static bool num(const char *s, int *out)
{
	char *e;
	long v = strtol(s, &e, 10);
	if (e == s || *e)
		return false;
	if (v < -30000) v = -30000;
	if (v > 30000) v = 30000;
	*out = (int)v;
	return true;
}

/* Condições: "tem chave; não porta_aberta; sala igreja; vezes >= 3" */
/* Uma condição ("tem chave", "não porta_aberta", "vezes >= 3"...). Com
 * create, os nomes novos viram símbolos (marcas); sem create (no meio de um
 * texto, durante o jogo), um nome desconhecido é erro. Devolve NULL ou o
 * erro. */
static const char *cond_parse1(motor_t *m, char *p, cond_t *out, bool create, int line)
{
	static char e[120];
	cond_t c = { 0 };
	char *w = word(&p);
	if (!w)
		return "condição vazia.";
	char lw[40];
	snprintf(lw, sizeof(lw), "%s", w);
	lower_id(lw);
	if (!strcmp(lw, "não") || !strcmp(lw, "nao")) {
		c.neg = 1;
		w = word(&p);
		if (!w)
			return "falta o que vem depois de não.";
		snprintf(lw, sizeof(lw), "%s", w);
		lower_id(lw);
	}
	if (!strcmp(lw, "sala") || !strcmp(lw, "tem") || !strcmp(lw, "aqui") || !strcmp(lw, "personagem") ||
	    !strcmp(lw, "acaso")) {
		char *x = word(&p);
		if (!x) {
			snprintf(e, sizeof(e), "falta o nome depois de %s.", lw);
			return e;
		}
		if (!strcmp(lw, "acaso") || !strcmp(lw, "personagem")) {
			int n;
			if (!num(x, &n)) {
				snprintf(e, sizeof(e), "%s precisa de um número, por exemplo %s 2.", lw, lw);
				return e;
			}
			c.op = lw[0] == 'a' ? C_ACASO : C_PERSONAGEM;
			c.n = (int16_t)n;
		} else {
			c.op = lw[0] == 's' ? C_SALA : lw[0] == 't' ? C_TEM : C_AQUI;
			c.a = (uint16_t)(create ? sym_get(m, x, line) : motor_find(m, x));
		}
	} else {
		/* marca ou comparação: "pontos_da_banda >= 3" */
		c.a = (uint16_t)(create ? sym_get(m, w, line) : motor_find(m, w));
		char *op = word(&p);
		if (op) {
			static const char *const OPS[] = { "=", "!=", "<", "<=", ">", ">=" };
			int k = -1;
			for (int i = 0; i < 6; i++)
				if (!strcmp(op, OPS[i])) k = i;
			char *nv = word(&p);
			int n;
			if (k < 0 || !nv || !num(nv, &n))
				return "comparação inválida: escreva por exemplo vezes >= 3.";
			c.op = C_CMP;
			c.cmp = (uint8_t)k;
			c.n = (int16_t)n;
		} else {
			c.op = C_FLAG;
		}
	}
	if (word(&p))
		return "condição com palavras a mais: separe as condições com ponto e vírgula.";
	if (!c.a && c.op != C_ACASO && c.op != C_PERSONAGEM)
		return create ? "memória insuficiente." : "nome desconhecido.";
	*out = c;
	return NULL;
}

static void parse_conds(ld_t *L, uint16_t *pc0, uint16_t *pnc, char *s)
{
	motor_t *m = L->m;
	*pc0 = (uint16_t)m->ncond;
	for (char *part = strtok(s, ";,"); part && !L->failed; part = strtok(NULL, ";,")) {
		char *p = trim(part);
		if (!*p)
			continue;
		if (!GROW(m, conds, ncond, cap_cond)) {
			fail(L, L->line, "memória insuficiente.");
			return;
		}
		cond_t c;
		const char *e = cond_parse1(m, p, &c, true, L->line);
		if (e) {
			fail(L, L->line, "%s", e);
			return;
		}
		m->conds[m->ncond++] = c;
	}
	*pnc = (uint16_t)(m->ncond - *pc0);
}

static void parse_acts(ld_t *L, rule_t *r, char *s)
{
	motor_t *m = L->m;
	r->a0 = (uint16_t)m->nact;
	for (char *part = strtok(s, ";,"); part && !L->failed; part = strtok(NULL, ";,")) {
		char *p = trim(part);
		if (!*p)
			continue;
		if (!GROW(m, acts, nact, cap_act)) {
			fail(L, L->line, "memória insuficiente.");
			return;
		}
		act_t a = { 0 };
		char lw[40];
		snprintf(lw, sizeof(lw), "%s", word(&p));
		lower_id(lw);
		static const struct { const char *w; int op, args; } A[] = {
			{ "marca", A_MARCA, 1 }, { "desmarca", A_DESMARCA, 1 }, { "soma", A_SOMA, 2 }, { "põe", A_POE, 2 },
			{ "poe", A_POE, 2 }, { "pontos", A_PONTOS, 1 }, { "ganha", A_GANHA, 1 }, { "perde", A_PERDE, 1 },
			{ "coloca", A_COLOCA, 2 }, { "vai", A_VAI, 1 }, { "som", A_SOM, 1 }, { "morre", A_MORRE, 0 },
			{ "vence", A_VENCE, 0 }, { "descreve", A_DESCREVE, 0 },
		};
		int k = -1;
		for (size_t i = 0; i < sizeof(A) / sizeof(A[0]); i++)
			if (!strcmp(lw, A[i].w)) k = (int)i;
		if (k < 0) {
			fail(L, L->line, "acção desconhecida: %s. As acções são marca, desmarca, soma, põe, pontos, ganha, "
			                 "perde, coloca, vai, som, morre, vence e descreve.", lw);
			return;
		}
		a.op = (uint8_t)A[k].op;
		char *x = A[k].args ? word(&p) : NULL;
		char *y = A[k].args > 1 ? word(&p) : NULL;
		if ((A[k].args && !x) || (A[k].args > 1 && !y)) {
			fail(L, L->line, "faltam palavras na acção %s.", lw);
			return;
		}
		int n;
		switch (a.op) {
		case A_PONTOS:
			if (!num(x, &n)) {
				fail(L, L->line, "pontos precisa de um número.");
				return;
			}
			a.n = (int16_t)n;
			break;
		case A_SOMA:
		case A_POE:
			a.a = (uint16_t)sym_get(m, x, L->line);
			if (!num(y, &n)) {
				fail(L, L->line, "%s precisa de um número no fim, por exemplo %s vezes 1.", lw, lw);
				return;
			}
			a.n = (int16_t)n;
			break;
		case A_SOM: {
			char snd[100];
			snprintf(snd, sizeof(snd), "%s", x);
			if (!strchr(snd, '.'))
				lower_id(snd); /* nomes dos sons do aparelho; ficheiros ficam como estão */
			a.a = pool_add(m, snd);
			break;
		}
		case A_COLOCA:
			a.a = (uint16_t)sym_get(m, x, L->line);
			if (!strcasecmp(y, "em") && !(y = word(&p))) {
				fail(L, L->line, "coloca precisa do objecto e da sala: coloca chave igreja.");
				return;
			}
			a.b = (uint16_t)sym_get(m, y, L->line);
			break;
		default:
			if (x)
				a.a = (uint16_t)sym_get(m, x, L->line);
			break;
		}
		if (word(&p)) {
			fail(L, L->line, "acção %s com palavras a mais: separe as acções com ponto e vírgula.", lw);
			return;
		}
		m->acts[m->nact++] = a;
	}
	r->na = (uint16_t)(m->nact - r->a0);
}

/* Verifica o tipo de um símbolo usado num sítio. */
static void need(ld_t *L, int s, int kind, int line, const char *what)
{
	if (L->failed || !s)
		return;
	sym_t *y = &L->m->syms[s];
	if (y->kind == kind || y->kind == K_ANY)
		return;
	const char *name = P(L->m, y->name);
	if (y->kind == K_FLAG)
		fail(L, line, "%s %s não existe.", what, name);
	else
		fail(L, line, "%s não é %s.", name, what);
}

/* caminho de um ficheiro da pasta do jogo */
static void file_path(const motor_t *m, const char *name, char *out, size_t cap)
{
	snprintf(out, cap, "%s/%s", P(m, m->base), name);
}

static void file_ok(ld_t *L, const char *name, int line)
{
	char p[300];
	file_path(L->m, name, p, sizeof(p));
	FILE *f = fopen(p, "rb");
	if (f)
		fclose(f);
	else
		fail(L, line, "o ficheiro %s não está na pasta do jogo.", name);
}

/* o maior texto entre chavetas, {…}, que se consegue ler (em bytes) */
#define TMPL_CAP 600

/* Verifica as chavetas de um texto e as condições {?…|…} lá dentro. */
static void check_text(ld_t *L, txt_t t, int line)
{
	motor_t *m = L->m;
	if (!t.len || L->failed)
		return;
	if (t.line)
		line = t.line;
	char *buf = malloc(t.len + 1);
	if (!buf) {
		fail(L, line, "memória insuficiente.");
		return;
	}
	if (fseek(m->f, (long)t.off, SEEK_SET) || fread(buf, 1, t.len, m->f) != t.len) {
		free(buf);
		fail(L, line, "não foi possível ler o texto.");
		return;
	}
	buf[t.len] = 0;
	/* tira as linhas de comentário */
	for (char *p = buf; *p;) {
		char *nl = strchr(p, '\n');
		if (*p == '#')
			memset(p, ' ', nl ? (size_t)(nl - p) : strlen(p));
		if (!nl)
			break;
		p = nl + 1;
	}
	int depth = 0;
	char *top = NULL; /* a chaveta de fora que está aberta */
	for (char *p = buf; *p && !L->failed; p++) {
		if (*p == '{') {
			if (!depth)
				top = p;
			depth++;
			if (p[1] == '?') {
				char *q = p + 2;
				size_t k = strcspn(q, "|}");
				if (q[k] != '|') {
					fail(L, line, "no texto, {? precisa de uma barra: {?condição|texto se sim|texto se não}.");
					break;
				}
				char c[120], shown[120];
				snprintf(c, sizeof(c), "%.*s", (int)(k < 119 ? k : 119), q);
				snprintf(shown, sizeof(shown), "%s", trim(c));
				cond_t cc;
				const char *e = cond_parse1(m, trim(c), &cc, true, line);
				if (e)
					fail(L, line, "no texto, a condição {?%s}: %s", shown, e);
				else if ((cc.op == C_SALA && m->syms[cc.a].kind != K_SALA) ||
				         ((cc.op == C_TEM || cc.op == C_AQUI) && m->syms[cc.a].kind != K_OBJ))
					fail(L, line, "no texto, a condição {?%s} fala de uma sala ou de um objecto que não existe.", shown);
			}
		} else if (*p == '}') {
			if (--depth < 0) {
				fail(L, line, "no texto há uma chaveta } sem a { do princípio.");
				break;
			}
			/* o que está entre chavetas lê-se de uma vez, num espaço de TMPL_CAP */
			if (!depth && top && p - top - 1 > TMPL_CAP - 2) {
				fail(L, line,
				     "no texto há uma chaveta {…} com demasiado texto lá dentro (%d caracteres; o máximo são %d, "
				     "e cada letra com acento conta por dois): divida-o em várias chavetas seguidas.",
				     (int)(p - top - 1), TMPL_CAP - 2);
				break;
			}
		} else if (*p == '\n' && p[1] == '\n' && depth) {
			break; /* o parágrafo acaba: a chaveta ficou aberta */
		}
	}
	if (!L->failed && depth > 0)
		fail(L, line, "no texto há uma chaveta { sem a } do fim (não pode passar de um parágrafo para outro).");
	free(buf);
}

static void check(ld_t *L)
{
	motor_t *m = L->m;
	if (!m->nroom) {
		fail(L, L->line, "o jogo não tem nenhuma SALA.");
		return;
	}
	if (!m->start)
		m->start = m->rooms[0].sym;
	need(L, m->start, K_SALA, 1, "a sala de INICIO");
	for (int i = 0; i < m->nexit && !L->failed; i++)
		need(L, m->exits[i].to, K_SALA, m->exits[i].line, "a sala");
	for (int i = 0; i < m->nobj && !L->failed; i++) {
		uint16_t w = m->objs[i].where;
		if (w && w != 0xFFFF)
			need(L, w, K_SALA, m->objs[i].line, "a sala");
	}
	check_text(L, m->intro, 1);
	check_text(L, m->about, 1);
	for (int i = 0; i < m->nroom; i++)
		check_text(L, m->rooms[i].txt, m->rooms[i].line);
	for (int i = 0; i < m->nobj; i++)
		check_text(L, m->objs[i].txt, m->objs[i].line);
	for (int i = 0; i < m->nrule; i++)
		check_text(L, m->rules[i].txt, m->rules[i].line);
	for (int i = 0; i < m->nvar; i++)
		check_text(L, m->vars[i].legend, m->vars[i].line);
	for (int i = 0; i < m->nvar && !L->failed; i++) {
		variant_t *v = &m->vars[i];
		for (int k = 0; k < v->nc && !L->failed; k++) {
			cond_t *c = &m->conds[v->c0 + k];
			if (c->op == C_SALA)
				need(L, c->a, K_SALA, v->line, "a sala");
			else if (c->op == C_TEM || c->op == C_AQUI)
				need(L, c->a, K_OBJ, v->line, "o objecto");
		}
		if (v->kind == VAR_IMG && !v->legend.len)
			fail(L, v->line, "a imagem %s precisa de LEGENDA: uma descrição para quem não vê o ecrã.", P(m, v->file));
		if (!L->failed && strchr(P(m, v->file), '.'))
			file_ok(L, P(m, v->file), v->line);
	}
	for (int i = 0; i < m->nroom && !L->failed; i++)
		if (strchr(P(m, m->rooms[i].enter_snd), '.'))
			file_ok(L, P(m, m->rooms[i].enter_snd), m->rooms[i].line);
	for (int i = 0; i < m->nrule && !L->failed; i++) {
		rule_t *r = &m->rules[i];
		int ln = r->line;
		for (int k = 0; k < r->na && !L->failed; k++)
			if (m->acts[r->a0 + k].op == A_SOM && strchr(P(m, m->acts[r->a0 + k].a), '.'))
				file_ok(L, P(m, m->acts[r->a0 + k].a), ln);
		switch (r->verb) {
		case MV_OLHAR:
		case MV_APANHAR:
			need(L, r->a, K_OBJ, ln, "o objecto");
			break;
		case MV_FALAR:
			need(L, r->a, K_OBJ, ln, "o objecto");
			need(L, r->b, K_TEMA, ln, "o tema");
			break;
		case MV_USAR:
		case MV_DAR:
			need(L, r->a, K_OBJ, ln, "o objecto");
			if (!(r->verb == MV_USAR && r->b == SYM_MIM))
				need(L, r->b, K_OBJ, ln, "o objecto");
			break;
		case MV_IR:
		case RV_ENTRAR:
			need(L, r->a, K_SALA, ln, "a sala");
			break;
		}
		for (int k = 0; k < r->nc && !L->failed; k++) {
			cond_t *c = &m->conds[r->c0 + k];
			if (c->op == C_SALA)
				need(L, c->a, K_SALA, ln, "a sala");
			else if (c->op == C_TEM || c->op == C_AQUI)
				need(L, c->a, K_OBJ, ln, "o objecto");
			else if ((c->op == C_FLAG || c->op == C_CMP) && m->syms[c->a].kind != K_FLAG)
				fail(L, ln, "%s é uma sala, um objecto ou um tema, não uma marca: use tem, aqui ou sala.",
				     P(m, m->syms[c->a].name));
		}
		for (int k = 0; k < r->na && !L->failed; k++) {
			act_t *a = &m->acts[r->a0 + k];
			switch (a->op) {
			case A_GANHA:
			case A_PERDE:
				need(L, a->a, K_OBJ, ln, "o objecto");
				break;
			case A_COLOCA:
				need(L, a->a, K_OBJ, ln, "o objecto");
				need(L, a->b, K_SALA, ln, "a sala");
				break;
			case A_VAI:
				need(L, a->a, K_SALA, ln, "a sala");
				break;
			case A_MARCA:
			case A_DESMARCA:
			case A_SOMA:
			case A_POE:
				if (m->syms[a->a].kind != K_FLAG)
					fail(L, ln, "%s não é uma marca nem um contador.", P(m, m->syms[a->a].name));
				break;
			}
		}
	}
}

/* Define um símbolo como sala/objecto/tema; erro se já estava definido. */
static int define(ld_t *L, const char *id, int kind, const char *what)
{
	int s = sym_get(L->m, id, L->line);
	if (!s) {
		fail(L, L->line, "memória insuficiente.");
		return 0;
	}
	if (s == SYM_ANY || s == SYM_MIM) {
		fail(L, L->line, "%s é uma palavra reservada: escolha outro identificador.", id);
		return 0;
	}
	if (L->m->syms[s].kind != K_FLAG) {
		fail(L, L->line, "%s já foi definido antes.", id);
		return 0;
	}
	if (strchr(id, ' ') || !*id) {
		fail(L, L->line, "o identificador d%s não pode ter espaços: use sublinhados, como porta_da_igreja.", what);
		return 0;
	}
	L->m->syms[s].kind = (uint8_t)kind;
	return s;
}

motor_t *motor_load(const char *path, char *err, size_t errcap)
{
	if (err && errcap)
		err[0] = 0;
	char dummy[8];
	if (!err || !errcap) {
		err = dummy;
		errcap = sizeof(dummy);
	}
	FILE *f = fopen(path, "rb");
	if (!f) {
		snprintf(err, errcap, "Não foi possível abrir o ficheiro.");
		return NULL;
	}
	motor_t *m = calloc(1, sizeof(*m));
	rd_t *R = malloc(sizeof(rd_t));
	char *line = malloc(400);
	if (!m || !R || !line) {
		free(m);
		free(R);
		free(line);
		fclose(f);
		snprintf(err, errcap, "Memória insuficiente.");
		return NULL;
	}
	m->f = f;
	*R = (rd_t){ .f = f };
	pool_add(m, "");                 /* nome 0: vazio */
	sym_get(m, "*nada*", 0);         /* símbolo 0 não se usa: o primeiro é o 1 */
	m->nsym = 1;
	m->syms[0].kind = 0xFF;
	if (sym_get(m, "*", 0) != SYM_ANY || sym_get(m, "mim", 0) != SYM_MIM) {
		fail_early:
		motor_free(m);
		free(R);
		free(line);
		snprintf(err, errcap, "Memória insuficiente.");
		return NULL;
	}
	m->syms[SYM_ANY].kind = K_ANY;
	m->syms[SYM_MIM].kind = K_MIM;
	{
		/* pasta do jogo: as imagens e os sons estão ao lado do ficheiro */
		char dir[200];
		snprintf(dir, sizeof(dir), "%s", path);
		char *sl = strrchr(dir, '/');
		if (sl)
			*sl = 0;
		else
			snprintf(dir, sizeof(dir), ".");
		m->base = pool_add(m, dir);
		if (!m->base)
			goto fail_early;
	}
	ld_t L = { m, err, errcap, false, 0 };

	enum { B_NONE, B_JOGO, B_SALA, B_OBJ, B_TEMA, B_QUANDO } blk = B_NONE;
	txt_t *open_txt = NULL; /* texto que continua nas linhas seguintes */
	long start;
	while (!L.failed && rd_line(R, line, 400, &start)) {
		L.line++;
		if (L.line == 1 && (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB) {
			memmove(line, line + 3, strlen(line + 3) + 1); /* BOM do UTF-8 */
			start += 3;
		}
		if (line[0] == '#')
			continue;
		char kw[24];
		char *v = keyword(line, kw, sizeof(kw));
		if (!v)
			continue; /* continuação de um texto, ou linha vazia */
		if (open_txt) {
			open_txt->len = (uint32_t)(start - open_txt->off);
			open_txt = NULL;
		}
		long voff = start + (v - line); /* início do valor no ficheiro */
		/* o texto começa depois dos espaços a seguir aos dois pontos */
		{
			char *q = v;
			while (*q == ' ' || *q == '\t') q++;
			voff = start + (q - line);
		}
		char *val = trim(v);
		int s;
		if (!strcmp(kw, "JOGO")) {
			blk = B_JOGO;
			m->title = pool_add(m, val);
		} else if (!strcmp(kw, "SALA")) {
			blk = B_SALA;
			lower_id(val);
			if (!(s = define(&L, val, K_SALA, "a sala")))
				break;
			if (!GROW(m, rooms, nroom, cap_room)) {
				fail(&L, L.line, "memória insuficiente.");
				break;
			}
			m->syms[s].idx = (uint16_t)m->nroom;
			m->rooms[m->nroom++] = (room_t){ .sym = (uint16_t)s, .name = m->syms[s].name, .line = (uint16_t)L.line };
		} else if (!strcmp(kw, "OBJECTO") || !strcmp(kw, "OBJETO") || !strcmp(kw, "PESSOA")) {
			blk = B_OBJ;
			lower_id(val);
			if (!(s = define(&L, val, K_OBJ, "o objecto")))
				break;
			if (!GROW(m, objs, nobj, cap_obj)) {
				fail(&L, L.line, "memória insuficiente.");
				break;
			}
			m->syms[s].idx = (uint16_t)m->nobj;
			m->objs[m->nobj++] = (obj_t){ .sym = (uint16_t)s, .name = m->syms[s].name,
				                          .type = kw[0] == 'P' ? T_PESSOA : T_COISA, .line = (uint16_t)L.line };
		} else if (!strcmp(kw, "TEMA")) {
			blk = B_TEMA;
			lower_id(val);
			if (!(s = define(&L, val, K_TEMA, "o tema")))
				break;
			if (!GROW(m, topics, ntopic, cap_topic)) {
				fail(&L, L.line, "memória insuficiente.");
				break;
			}
			m->syms[s].idx = (uint16_t)m->ntopic;
			m->topics[m->ntopic++] = (topic_t){ (uint16_t)s, m->syms[s].name };
		} else if (!strcmp(kw, "QUANDO")) {
			blk = B_QUANDO;
			if (!GROW(m, rules, nrule, cap_rule)) {
				fail(&L, L.line, "memória insuficiente.");
				break;
			}
			rule_t r = { .line = (uint16_t)L.line };
			char *p = val;
			char *w = word(&p);
			int vb = w ? verb_of(w) : -1;
			if (vb < 0) {
				fail(&L, L.line, "QUANDO precisa de um verbo: olhar, falar, apanhar, usar, dar, ir, tentar, "
				                 "entrar ou depois.");
				break;
			}
			r.verb = (uint8_t)vb;
			char *x = word(&p), *y = word(&p);
			if (y && (!strcasecmp(y, "em") || !strcasecmp(y, "a") || !strcasecmp(y, "ao") || !strcasecmp(y, "à") ||
			          !strcasecmp(y, "sobre") || !strcasecmp(y, "com")))
				y = word(&p);
			if (word(&p)) {
				fail(&L, L.line, "QUANDO com palavras a mais.");
				break;
			}
			if (vb == RV_DEPOIS && x) {
				fail(&L, L.line, "QUANDO depois não leva mais nada.");
				break;
			}
			if ((vb == MV_APANHAR || vb == MV_USAR || vb == MV_DAR || vb == MV_IR || vb == MV_TENTAR ||
			     vb == MV_FALAR || vb == RV_ENTRAR) && !x) {
				fail(&L, L.line, "falta o alvo do verbo %s.", w);
				break;
			}
			if (y && vb != MV_USAR && vb != MV_DAR && vb != MV_FALAR) {
				fail(&L, L.line, "o verbo %s só leva um alvo.", w);
				break;
			}
			if (vb == MV_DAR && !y) {
				fail(&L, L.line, "dar precisa do objecto e da pessoa: QUANDO: dar flores padre.");
				break;
			}
			if (x) {
				if (vb == MV_TENTAR) {
					char id[100];
					snprintf(id, sizeof(id), "%s", x);
					lower_id(id);
					s = sym_get(m, id, L.line);
					if (s && m->syms[s].kind == K_FLAG)
						m->syms[s].kind = K_ACCAO;
					else if (s && m->syms[s].kind != K_ACCAO) {
						fail(&L, L.line, "%s já é outra coisa; dê outro nome a esta tentativa.", id);
						break;
					}
				} else {
					s = sym_get(m, x, L.line);
				}
				r.a = (uint16_t)s;
			}
			if (y)
				r.b = (uint16_t)sym_get(m, y, L.line);
			r.c0 = (uint16_t)m->ncond;
			r.a0 = (uint16_t)m->nact;
			m->rules[m->nrule++] = r;
		} else {
			/* campos */
			rule_t *r = blk == B_QUANDO ? &m->rules[m->nrule - 1] : NULL;
			room_t *rm = blk == B_SALA ? &m->rooms[m->nroom - 1] : NULL;
			obj_t *ob = blk == B_OBJ ? &m->objs[m->nobj - 1] : NULL;
			topic_t *tp = blk == B_TEMA ? &m->topics[m->ntopic - 1] : NULL;
			bool is_text = !strcmp(kw, "TEXTO") || !strcmp(kw, "INTRODUCAO") || !strcmp(kw, "SOBRE") ||
			               !strcmp(kw, "DESCRICAO");
			txt_t *t = NULL;
			if (is_text) {
				if (!strcmp(kw, "INTRODUCAO") && blk == B_JOGO) t = &m->intro;
				else if (!strcmp(kw, "SOBRE") && blk == B_JOGO) t = &m->about;
				else if (r) t = &r->txt;
				else if (rm) t = &rm->txt;
				else if (ob) t = &ob->txt;
				if (!t) {
					fail(&L, L.line, "%s fora do sítio.", kw);
					break;
				}
				t->off = (uint32_t)voff;
				t->line = (uint16_t)L.line;
				open_txt = t;
			} else if (blk == B_JOGO && !strcmp(kw, "AUTOR")) {
				m->author = pool_add(m, val);
			} else if (blk == B_JOGO && !strcmp(kw, "VERSAO")) {
				/* só informativo */
			} else if (blk == B_JOGO && !strcmp(kw, "PERSONAGENS")) {
				m->nchars = 0;
				for (char *c = strtok(val, ",|"); c && m->nchars < 3; c = strtok(NULL, ",|"))
					m->chars[m->nchars++] = pool_add(m, trim(c));
			} else if (blk == B_JOGO && !strcmp(kw, "INICIO")) {
				m->start = (uint16_t)sym_get(m, val, L.line);
			} else if (blk == B_JOGO && !strcmp(kw, "PONTOS")) {
				if (!num(val, &m->max_score)) {
					fail(&L, L.line, "PONTOS precisa de um número.");
					break;
				}
			} else if (!strcmp(kw, "NOME") && (rm || ob || tp || r)) {
				uint16_t n = pool_add(m, val);
				if (rm) rm->name = n;
				else if (ob) ob->name = n;
				else if (tp) tp->name = n;
				else r->label = n;
			} else if (rm && !strcmp(kw, "SAIDA")) {
				/* SAIDA: destino Texto do menu */
				char *p = val;
				char *to = word(&p);
				if (!to) {
					fail(&L, L.line, "SAIDA precisa da sala de destino.");
					break;
				}
				if (!GROW(m, exits, nexit, cap_exit)) {
					fail(&L, L.line, "memória insuficiente.");
					break;
				}
				char *lab = trim(p);
				if (*lab == '=' || *lab == '-' || *lab == ':') lab = trim(lab + 1);
				m->exits[m->nexit++] = (exit_t){ (uint16_t)rm->sym, (uint16_t)sym_get(m, to, L.line),
					                             *lab ? pool_add(m, lab) : 0, (uint16_t)L.line };
			} else if (ob && !strcmp(kw, "ONDE")) {
				lower_id(val);
				if (!strcmp(val, "mochila"))
					ob->where = 0xFFFF;
				else if (!strcmp(val, "nenhures") || !strcmp(val, "nenhum") || !*val)
					ob->where = 0;
				else
					ob->where = (uint16_t)sym_get(m, val, L.line);
			} else if (ob && !strcmp(kw, "TIPO")) {
				lower_id(val);
				if (!strcmp(val, "coisa")) ob->type = T_COISA;
				else if (!strcmp(val, "fixo") || !strcmp(val, "fixa")) ob->type = T_FIXO;
				else if (!strcmp(val, "pessoa") || !strcmp(val, "animal")) ob->type = T_PESSOA;
				else {
					fail(&L, L.line, "TIPO pode ser coisa, fixo ou pessoa.");
					break;
				}
			} else if (r && !strcmp(kw, "SE")) {
				if (r->nc) {
					fail(&L, L.line, "a regra já tem SE: junte as condições numa só linha, separadas por ponto e vírgula.");
					break;
				}
				parse_conds(&L, &r->c0, &r->nc, val);
			} else if (rm && !strcmp(kw, "SE")) {
				if (!m->nvar || m->vars[m->nvar - 1].room != rm->sym) {
					fail(&L, L.line, "numa SALA, o SE vem a seguir a uma IMAGEM ou a um AMBIENTE.");
					break;
				}
				variant_t *vv = &m->vars[m->nvar - 1];
				parse_conds(&L, &vv->c0, &vv->nc, val);
			} else if (rm && (!strcmp(kw, "IMAGEM") || !strcmp(kw, "AMBIENTE"))) {
				if (!GROW(m, vars, nvar, cap_var)) {
					fail(&L, L.line, "memória insuficiente.");
					break;
				}
				bool img = kw[0] == 'I';
				if (!img)
					lower_id(val);
				if (img && !strchr(val, '.')) {
					fail(&L, L.line, "IMAGEM precisa do nome do ficheiro, por exemplo praca.png.");
					break;
				}
				m->vars[m->nvar++] = (variant_t){ .room = rm->sym, .file = pool_add(m, val),
					                              .kind = (uint8_t)(img ? VAR_IMG : VAR_AMB), .line = (uint16_t)L.line };
				if (img)
					m->any_image = true;
			} else if (rm && !strcmp(kw, "LEGENDA")) {
				if (!m->nvar || m->vars[m->nvar - 1].room != rm->sym || m->vars[m->nvar - 1].kind != VAR_IMG) {
					fail(&L, L.line, "LEGENDA vem a seguir a uma IMAGEM.");
					break;
				}
				m->vars[m->nvar - 1].legend.off = (uint32_t)voff;
				m->vars[m->nvar - 1].legend.line = (uint16_t)L.line;
				open_txt = &m->vars[m->nvar - 1].legend;
			} else if (rm && !strcmp(kw, "SOM")) {
				lower_id(val);
				rm->enter_snd = pool_add(m, val);
			} else if (blk == B_JOGO && !strcmp(kw, "LISTAS")) {
				lower_id(val);
				m->no_lists = !strcmp(val, "não") || !strcmp(val, "nao");
			} else if (r && !strcmp(kw, "FAZ")) {
				parse_acts(&L, r, val);
			} else {
				fail(&L, L.line, "palavra-chave desconhecida ou fora do sítio: %s.", kw);
				break;
			}
		}
	}
	if (open_txt)
		open_txt->len = (uint32_t)(R->off - open_txt->off);
	m->fsize = R->off;
	free(R);
	free(line);
	if (!L.failed && !m->title)
		fail(&L, 1, "o ficheiro tem de começar por JOGO: e o título.");
	if (!L.failed)
		check(&L);
	/* as regras de SE e FAZ têm de estar seguidas (c0/a0 contíguos):
	 * parse_conds/acts escrevem no fim, por isso um SE depois de um FAZ de
	 * outra regra não acontece (cada QUANDO fecha a anterior) */
	if (!L.failed) {
		m->val = calloc((size_t)m->nsym, sizeof(int16_t));
		if (!m->val)
			fail(&L, 0, "memória insuficiente.");
	}
	if (L.failed) {
		motor_free(m);
		return NULL;
	}
	for (int i = 0; i < m->nrule; i++)
		if (m->rules[i].verb < MV_COUNT)
			m->used[m->rules[i].verb] = true;
	for (int i = 0; i < m->nobj; i++) {
		if (m->objs[i].type == T_PESSOA) m->used[MV_FALAR] = true;
		if (m->objs[i].type == T_COISA) m->used[MV_APANHAR] = true;
	}
	m->used[MV_OLHAR] = m->used[MV_IR] = m->used[MV_MOCHILA] = true;
	/* as tabelas cresceram para o dobro: devolve-se o que sobra (sem PSRAM,
	 * cada KB conta para a música e as imagens) */
	SHRINK(m->pool, m->pool_n, 1);
	SHRINK(m->syms, m->nsym, sizeof(*m->syms));
	SHRINK(m->rooms, m->nroom, sizeof(*m->rooms));
	SHRINK(m->objs, m->nobj, sizeof(*m->objs));
	SHRINK(m->topics, m->ntopic, sizeof(*m->topics));
	SHRINK(m->exits, m->nexit, sizeof(*m->exits));
	SHRINK(m->rules, m->nrule, sizeof(*m->rules));
	SHRINK(m->vars, m->nvar, sizeof(*m->vars));
	SHRINK(m->conds, m->ncond, sizeof(*m->conds));
	SHRINK(m->acts, m->nact, sizeof(*m->acts));
	m->pool_cap = m->pool_n;
	m->cap_sym = m->nsym; m->cap_room = m->nroom; m->cap_obj = m->nobj;
	m->cap_topic = m->ntopic; m->cap_exit = m->nexit; m->cap_rule = m->nrule;
	m->cap_var = m->nvar; m->cap_cond = m->ncond; m->cap_act = m->nact;
	motor_new(m, 0);
	return m;
}

void motor_free(motor_t *m)
{
	if (!m)
		return;
	if (m->f)
		fclose(m->f);
	free(m->pool);
	free(m->syms);
	free(m->rooms);
	free(m->objs);
	free(m->topics);
	free(m->exits);
	free(m->rules);
	free(m->conds);
	free(m->acts);
	free(m->vars);
	free(m->val);
	free(m);
}

bool motor_peek_title(const char *path, char *title, size_t cap)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	char line[200], kw[24];
	bool ok = false;
	for (int n = 0; n < 40 && fgets(line, sizeof(line), f); n++) {
		char *l = line;
		if (n == 0 && (unsigned char)l[0] == 0xEF && (unsigned char)l[1] == 0xBB)
			l += 3;
		if (l[0] == '#' || !*trim(l))
			continue;
		char *v = keyword(l, kw, sizeof(kw));
		if (v && !strcmp(kw, "JOGO")) {
			snprintf(title, cap, "%s", trim(v));
			ok = title[0] != 0;
		}
		break;
	}
	fclose(f);
	return ok;
}

/* ---------------- estado ---------------- */

void motor_new(motor_t *m, int character)
{
	memset(m->val, 0, (size_t)m->nsym * sizeof(int16_t));
	for (int i = 0; i < m->nobj; i++) {
		uint16_t w = m->objs[i].where;
		m->val[m->objs[i].sym] = w == 0xFFFF ? LOC_MOCHILA : w ? LOC_SALA(w) : LOC_NENHURES;
	}
	m->room = m->start;
	m->character = (uint8_t)(character < 0 || character >= (m->nchars ? m->nchars : 1) ? 0 : character);
	m->score = 0;
	m->moves = 0;
	m->rnd = 12345u + (uint32_t)character;
}

/* ---------------- saída de texto ---------------- */


typedef struct {
	motor_t *m;
	const motor_io_t *io;
	char out[700];
	size_t n;
	bool space;          /* há um espaço pendente */
	char tmpl[TMPL_CAP]; /* {…} a ser lido */
	int tn;              /* -1 fora de chaveta */
	int depth;           /* chavetas dentro da chaveta */
	int nest;            /* chavetas resolvidas umas dentro das outras */
} em_t;

static void em_flush(em_t *e)
{
	while (e->n && e->out[e->n - 1] == ' ') e->n--;
	if (!e->n)
		return;
	e->out[e->n] = 0;
	if (e->io && e->io->say)
		e->io->say(e->io->ctx, e->out);
	e->n = 0;
	e->space = false;
}

static void em_char(em_t *e, char c)
{
	if (c == ' ' || c == '\t' || c == '\n') {
		if (e->n)
			e->space = true;
		return;
	}
	if (e->space && e->n) {
		/* um bocado grande: corta a seguir a uma frase */
		char p = e->out[e->n - 1];
		if (e->n > 450 && (p == '.' || p == '!' || p == '?' || p == ':'))
			em_flush(e);
		else if (e->n > 640)
			em_flush(e);
		if (e->n)
			e->out[e->n++] = ' ';
	}
	e->space = false;
	if (e->n < sizeof(e->out) - 1)
		e->out[e->n++] = c;
}

static void char_name(const motor_t *m, char *out, size_t cap)
{
	if (m->nchars)
		snprintf(out, cap, "%s", P(m, m->chars[m->character < m->nchars ? m->character : 0]));
	else
		snprintf(out, cap, "tu");
}

static void em_src(em_t *e, char c);

/* Partes de {a|b|c} ao primeiro nível (as chavetas lá dentro não contam). */
static int split_top(char *t, char **parts, int max)
{
	int n = 0, d = 0;
	parts[n++] = t;
	for (char *p = t; *p; p++) {
		if (*p == '{') d++;
		else if (*p == '}') d--;
		else if (*p == '|' && d == 0 && n < max) {
			*p = 0;
			parts[n++] = p + 1;
		}
	}
	return n;
}

static void em_feed(em_t *e, const char *s)
{
	for (; *s; s++) em_src(e, *s);
}

static void em_template(em_t *e)
{
	e->tmpl[e->tn] = 0;
	e->tn = -1;
	if (e->nest > 4)
		return;
	char *t = malloc(TMPL_CAP);
	if (!t)
		return;
	memcpy(t, e->tmpl, TMPL_CAP);
	e->nest++;
	char *parts[8];
	if (!strcasecmp(t, "nome")) {
		char nm[64];
		char_name(e->m, nm, sizeof(nm));
		for (char *p = nm; *p; p++) em_char(e, *p);
	} else if (t[0] == '?') {
		/* {?condição|se sim|se não} */
		int n = split_top(t + 1, parts, 3);
		cond_t c;
		if (n >= 2 && !cond_parse1(e->m, trim(parts[0]), &c, false, 0))
			em_feed(e, cond_ok(e->m, &c) ? parts[1] : n > 2 ? parts[2] : "");
	} else {
		/* {o|a|e}: escolhe pela personagem (a última se não houver tantas) */
		int n = split_top(t, parts, 8);
		int k = e->m->character < n ? e->m->character : n - 1;
		em_feed(e, parts[k]);
	}
	e->nest--;
	free(t);
}

/* chaveta sem fecho: o que se leu sai tal como estava */
static void em_unclosed(em_t *e)
{
	if (e->tn < 0)
		return;
	int n = e->tn;
	e->tn = -1;
	e->depth = 0;
	em_char(e, '{');
	for (int i = 0; i < n; i++) em_char(e, e->tmpl[i]);
}

/* um carácter do texto original (trata {…} e quebras de linha) */
static void em_src(em_t *e, char c)
{
	if (e->tn >= 0) {
		if (c == '}' && e->depth == 0) {
			em_template(e);
		} else if (e->tn >= TMPL_CAP - 2) {
			em_unclosed(e); /* {… sem fecho: não engolir o resto do texto */
			em_char(e, c);
		} else {
			if (c == '{') e->depth++;
			if (c == '}') e->depth--;
			e->tmpl[e->tn++] = c == '\n' ? ' ' : c;
		}
		return;
	}
	if (c == '{') {
		e->tn = 0;
		e->depth = 0;
		return;
	}
	if (c == '\r')
		return;
	em_char(e, c);
}

static void em_init(em_t *e, motor_t *m, const motor_io_t *io)
{
	e->m = m;
	e->io = io;
	e->n = 0;
	e->space = false;
	e->tn = -1;
	e->depth = 0;
	e->nest = 0;
}

/* Diz um texto do ficheiro: comentários fora, linha vazia = parágrafo. */
static void say_txt(motor_t *m, const motor_io_t *io, txt_t t)
{
	if (!t.len || !m->f)
		return;
	em_t *e = malloc(sizeof(em_t));
	if (!e)
		return;
	em_init(e, m, io);
	if (fseek(m->f, (long)t.off, SEEK_SET) == 0) {
		char buf[128];
		uint32_t left = t.len;
		bool bol = true, comment = false;
		int nl = 0;
		while (left) {
			size_t k = left < sizeof(buf) ? left : sizeof(buf);
			k = fread(buf, 1, k, m->f);
			if (!k)
				break;
			left -= (uint32_t)k;
			for (size_t i = 0; i < k; i++) {
				char c = buf[i];
				if (c == '\r')
					continue;
				if (bol && c == '#')
					comment = true;
				if (c == '\n') {
					if (!comment) {
						nl++;
						if (nl >= 2) {
							em_unclosed(e);
							em_flush(e); /* linha vazia: parágrafo */
						} else {
							em_src(e, '\n');
						}
					}
					bol = true;
					comment = false;
					continue;
				}
				if (comment)
					continue;
				if (bol && (c == ' ' || c == '\t'))
					continue;
				bol = false;
				nl = 0;
				em_src(e, c);
			}
		}
	}
	em_unclosed(e);
	em_flush(e);
	free(e);
}

/* Texto da memória (nomes, mensagens do motor), com {…}. */
static void expand(motor_t *m, const char *s, char *out, size_t cap)
{
	em_t *e = malloc(sizeof(em_t));
	if (!e) {
		snprintf(out, cap, "%s", s);
		return;
	}
	em_init(e, m, NULL);
	for (; *s; s++) em_src(e, *s);
	em_unclosed(e);
	while (e->n && e->out[e->n - 1] == ' ') e->n--;
	e->out[e->n] = 0;
	snprintf(out, cap, "%s", e->out);
	free(e);
}

static void sayf(motor_t *m, const motor_io_t *io, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void sayf(motor_t *m, const motor_io_t *io, const char *fmt, ...)
{
	char raw[400], out[400];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(raw, sizeof(raw), fmt, ap);
	va_end(ap);
	expand(m, raw, out, sizeof(out));
	if (out[0] >= 'a' && out[0] <= 'z')
		out[0] = (char)(out[0] - 32); /* "o revisor não tem..." → "O revisor..." */
	if (io && io->say && out[0])
		io->say(io->ctx, out);
}

static void sound(const motor_io_t *io, const char *s)
{
	if (io && io->sound)
		io->sound(io->ctx, s);
}

static void obj_name(motor_t *m, int sym, char *out, size_t cap)
{
	expand(m, P(m, m->objs[m->syms[sym].idx].name), out, cap);
}

/* ---------------- regras ---------------- */

static uint32_t rnd(motor_t *m)
{
	m->rnd = m->rnd * 1103515245u + 12345u;
	return (m->rnd >> 16) & 0x7FFF;
}

static bool here(const motor_t *m, int obj)
{
	int16_t v = m->val[obj];
	return v == LOC_MOCHILA || v == LOC_SALA(m->room);
}

static bool cond_ok(motor_t *m, const cond_t *c)
{
	bool r = false;
	switch (c->op) {
	case C_SALA: r = m->room == c->a; break;
	case C_TEM: r = m->val[c->a] == LOC_MOCHILA; break;
	case C_AQUI: r = here(m, c->a); break;
	case C_FLAG: r = m->val[c->a] != 0; break;
	case C_ACASO: r = (int)(rnd(m) % 100) < c->n; break;
	case C_PERSONAGEM: r = m->character + 1 == c->n; break;
	case C_CMP: {
		int v = m->val[c->a], n = c->n;
		switch (c->cmp) {
		case CMP_EQ: r = v == n; break;
		case CMP_NE: r = v != n; break;
		case CMP_LT: r = v < n; break;
		case CMP_LE: r = v <= n; break;
		case CMP_GT: r = v > n; break;
		default: r = v >= n; break;
		}
		break;
	}
	}
	return c->neg ? !r : r;
}

static bool rule_ok(motor_t *m, const rule_t *r)
{
	for (int i = 0; i < r->nc; i++)
		if (!cond_ok(m, &m->conds[r->c0 + i]))
			return false;
	return true;
}

/* * serve para qualquer alvo (mas não para "nenhum") */
static bool slot(int r, int x)
{
	return r == x || (r == SYM_ANY && x > 0);
}

/* Primeira regra que serve; -1 se nenhuma. As regras com o alvo escrito
 * passam à frente das que têm *, seja qual for a ordem no ficheiro. */
static int find_rule(motor_t *m, int verb, int a, int b)
{
	for (int pass = 0; pass < 2; pass++)
		for (int i = 0; i < m->nrule; i++) {
			const rule_t *r = &m->rules[i];
			if (r->verb != verb)
				continue;
			bool exact = r->a == a && r->b == b;
			bool match = pass == 0 ? exact : !exact && slot(r->a, a) && slot(r->b, b);
			if (match && rule_ok(m, r))
				return i;
		}
	return -1;
}

static bool any_rule(const motor_t *m, int verb, int a, int b)
{
	for (int i = 0; i < m->nrule; i++) {
		const rule_t *r = &m->rules[i];
		if (r->verb == verb && slot(r->a, a) && r->b == b)
			return true;
	}
	return false;
}

/* Som pelo nome (do aparelho) ou ficheiro da pasta do jogo (tem ponto). */
static void play(const motor_t *m, const motor_io_t *io, const char *name)
{
	if (!name || !*name || !io || !io->sound)
		return;
	if (strchr(name, '.')) {
		char p[300];
		file_path(m, name, p, sizeof(p));
		io->sound(io->ctx, p);
	} else {
		io->sound(io->ctx, name);
	}
}

static void enter_room(motor_t *m, int room, const motor_io_t *io);
static void look(motor_t *m, const motor_io_t *io);

/* in_look: regra "olhar" (em volta) chamada pela descrição da sala: sem
 * "vai" nem "descreve", que voltariam a descrever */
static void run_rule_x(motor_t *m, int ri, const motor_io_t *io, bool in_look)
{
	rule_t r = m->rules[ri];
	say_txt(m, io, r.txt);
	for (int i = 0; i < r.na; i++) {
		const act_t *a = &m->acts[r.a0 + i];
		if (in_look && (a->op == A_VAI || a->op == A_DESCREVE))
			continue;
		switch (a->op) {
		case A_MARCA: m->val[a->a] = 1; break;
		case A_DESMARCA: m->val[a->a] = 0; break;
		case A_SOMA: m->val[a->a] = (int16_t)(m->val[a->a] + a->n); break;
		case A_POE: m->val[a->a] = a->n; break;
		case A_PONTOS:
			m->score = (int16_t)(m->score + a->n);
			if (a->n > 0) {
				sound(io, "pontos");
				sayf(m, io, a->n == 1 ? "Mais %d ponto." : "Mais %d pontos.", a->n);
			}
			break;
		case A_GANHA: m->val[a->a] = LOC_MOCHILA; break;
		case A_PERDE: m->val[a->a] = LOC_NENHURES; break;
		case A_COLOCA: m->val[a->a] = LOC_SALA(a->b); break;
		case A_VAI:
			enter_room(m, a->a, io);
			break;
		case A_SOM: play(m, io, P(m, a->a)); break;
		case A_DESCREVE: look(m, io); break;
		case A_MORRE:
			if (!(m->result & (MOTOR_MORREU | MOTOR_GANHOU))) {
				m->result |= MOTOR_MORREU;
				sound(io, "morte");
				sayf(m, io, "Fim do jogo. Fizeste %d pontos de %d. Podes começar de novo.", m->score, m->max_score);
			}
			break;
		case A_VENCE:
			if (!(m->result & (MOTOR_MORREU | MOTOR_GANHOU))) {
				m->result |= MOTOR_GANHOU;
				sound(io, "vitoria");
				sayf(m, io, "Ganhaste! Fizeste %d pontos de %d, em %d jogadas.", m->score, m->max_score, m->moves);
			}
			break;
		}
		if (m->result & (MOTOR_MORREU | MOTOR_GANHOU))
			break;
	}
}

static void run_rule(motor_t *m, int ri, const motor_io_t *io)
{
	run_rule_x(m, ri, io, false);
}

/* ---------------- salas ---------------- */

static const room_t *cur_room(const motor_t *m)
{
	return &m->rooms[m->syms[m->room].idx];
}

void motor_room_name(const motor_t *m, char *out, size_t cap)
{
	expand((motor_t *)m, P(m, cur_room(m)->name), out, cap);
}

static const variant_t *cur_var(motor_t *m, int kind)
{
	for (int i = 0; i < m->nvar; i++) {
		const variant_t *v = &m->vars[i];
		if (v->room != m->room || v->kind != kind)
			continue;
		bool ok = true;
		for (int k = 0; k < v->nc && ok; k++)
			ok = cond_ok(m, &m->conds[v->c0 + k]);
		if (ok)
			return v;
	}
	return NULL;
}

bool motor_ambient(motor_t *m, char *out, size_t cap)
{
	const variant_t *v = cur_var(m, VAR_AMB);
	out[0] = 0;
	if (!v)
		return false;
	const char *n = P(m, v->file);
	if (strchr(n, '.'))
		file_path(m, n, out, cap);
	else
		snprintf(out, cap, "%s", n);
	return out[0] != 0;
}

bool motor_has_images(const motor_t *m) { return m->any_image; }

bool motor_image(motor_t *m, char *out, size_t cap)
{
	const variant_t *v = cur_var(m, VAR_IMG);
	if (!v)
		return false;
	file_path(m, P(m, v->file), out, cap);
	return true;
}

bool motor_describe_image(motor_t *m, const motor_io_t *io)
{
	const variant_t *v = cur_var(m, VAR_IMG);
	if (!v)
		return false;
	say_txt(m, io, v->legend);
	return true;
}
int motor_room(const motor_t *m) { return m->room; }
int motor_score(const motor_t *m) { return m->score; }
int motor_max_score(const motor_t *m) { return m->max_score; }
int motor_moves(const motor_t *m) { return m->moves; }
const char *motor_title(const motor_t *m) { return P(m, m->title); }
const char *motor_author(const motor_t *m) { return P(m, m->author); }
int motor_characters(const motor_t *m) { return m->nchars; }
int motor_character(const motor_t *m) { return m->character; }

void motor_character_name(const motor_t *m, int i, char *out, size_t cap)
{
	snprintf(out, cap, "%s", i >= 0 && i < m->nchars ? P(m, m->chars[i]) : "");
}

/* Lista "a, b e c" */
static void join_names(motor_t *m, const int *syms, int n, char *out, size_t cap)
{
	size_t o = 0;
	out[0] = 0;
	for (int i = 0; i < n && o < cap; i++) {
		char nm[100];
		obj_name(m, syms[i], nm, sizeof(nm));
		int k = snprintf(out + o, cap - o, "%s%s", i == 0 ? "" : i == n - 1 ? " e " : ", ", nm);
		if (k < 0)
			break;
		o += (size_t)k;
	}
}

static void look(motor_t *m, const motor_io_t *io)
{
	int r = find_rule(m, MV_OLHAR, 0, 0);
	if (r >= 0)
		run_rule_x(m, r, io, true); /* a descrição muda conforme o estado */
	else
		say_txt(m, io, cur_room(m)->txt);
	if (m->no_lists)
		return;
	int things[MOTOR_MAX_OPTS], people[MOTOR_MAX_OPTS], nt = 0, np = 0;
	for (int i = 0; i < m->nobj; i++) {
		const obj_t *o = &m->objs[i];
		if (m->val[o->sym] != LOC_SALA(m->room))
			continue;
		if (o->type == T_COISA && nt < MOTOR_MAX_OPTS)
			things[nt++] = o->sym;
		else if (o->type == T_PESSOA && np < MOTOR_MAX_OPTS)
			people[np++] = o->sym;
	}
	char list[400];
	if (np) {
		join_names(m, people, np, list, sizeof(list));
		sayf(m, io, "%s aqui %s.", np == 1 ? "Está" : "Estão", list);
	}
	if (nt) {
		join_names(m, things, nt, list, sizeof(list));
		sayf(m, io, "Vês: %s.", list);
	}
}

static void enter_room(motor_t *m, int room, const motor_io_t *io)
{
	m->room = (uint16_t)room;
	m->result |= MOTOR_MUDOU_SALA;
	look(m, io);
	int r = find_rule(m, RV_ENTRAR, room, 0);
	if (r >= 0)
		run_rule(m, r, io);
}

void motor_look(motor_t *m, const motor_io_t *io)
{
	look(m, io);
}

void motor_intro(motor_t *m, const motor_io_t *io)
{
	say_txt(m, io, m->intro);
}

bool motor_about(motor_t *m, const motor_io_t *io)
{
	if (!m->about.len)
		return false;
	say_txt(m, io, m->about);
	return true;
}

void motor_say_score(motor_t *m, const motor_io_t *io)
{
	if (m->max_score)
		sayf(m, io, "Tens %d pontos de %d, em %d %s.", m->score, m->max_score, m->moves,
		     m->moves == 1 ? "jogada" : "jogadas");
	else
		sayf(m, io, "%d %s.", m->moves, m->moves == 1 ? "jogada" : "jogadas");
}

/* ---------------- menus ---------------- */

const char *motor_verb_name(mverb_t v)
{
	static const char *const N[] = { "Olhar", "Falar", "Apanhar", "Usar", "Dar", "Ir", "Tentar", "Mochila" };
	return v < MV_COUNT ? N[v] : "";
}

bool motor_verb_used(const motor_t *m, mverb_t v)
{
	return v < MV_COUNT && m->used[v];
}

static int add_opt(motor_t *m, mopt_t *out, int n, int max, int id, const char *raw)
{
	if (n >= max)
		return n;
	for (int i = 0; i < n; i++)
		if (out[i].id == id)
			return n;
	out[n].id = id;
	expand(m, raw, out[n].name, sizeof(out[n].name));
	return n + 1;
}

static int add_objs(motor_t *m, mopt_t *out, int n, int max, int where, int type_mask, int except)
{
	for (int i = 0; i < m->nobj; i++) {
		const obj_t *o = &m->objs[i];
		if (o->sym == except || m->val[o->sym] != where || !(type_mask & (1 << o->type)))
			continue;
		n = add_opt(m, out, n, max, o->sym, P(m, o->name));
	}
	return n;
}

#define ALL ((1 << T_COISA) | (1 << T_FIXO) | (1 << T_PESSOA))
#define THINGS ((1 << T_COISA) | (1 << T_FIXO))
#define PEOPLE (1 << T_PESSOA)

static void pretty(const char *id, char *out, size_t cap)
{
	snprintf(out, cap, "%s", id);
	for (char *p = out; *p; p++)
		if (*p == '_') *p = ' ';
	if (out[0] >= 'a' && out[0] <= 'z')
		out[0] = (char)(out[0] - 32);
}

int motor_options(motor_t *m, mverb_t v, mopt_t *out, int max)
{
	int n = 0;
	int here_loc = LOC_SALA(m->room);
	switch (v) {
	case MV_OLHAR:
		n = add_opt(m, out, n, max, 0, "Em volta");
		n = add_objs(m, out, n, max, here_loc, ALL, -1);
		n = add_objs(m, out, n, max, LOC_MOCHILA, ALL, -1);
		break;
	case MV_FALAR:
		n = add_objs(m, out, n, max, here_loc, PEOPLE, -1);
		break;
	case MV_APANHAR:
		n = add_objs(m, out, n, max, here_loc, THINGS, -1);
		break;
	case MV_USAR:
	case MV_DAR:
	case MV_MOCHILA:
		n = add_objs(m, out, n, max, LOC_MOCHILA, ALL, -1);
		break;
	case MV_IR:
		for (int i = 0; i < m->nexit; i++) {
			const exit_t *e = &m->exits[i];
			if (e->from != m->room)
				continue;
			const char *lab = e->label ? P(m, e->label) : P(m, m->rooms[m->syms[e->to].idx].name);
			n = add_opt(m, out, n, max, e->to, lab);
		}
		break;
	case MV_TENTAR:
		for (int i = 0; i < m->nrule; i++) {
			const rule_t *r = &m->rules[i];
			if (r->verb != MV_TENTAR || !rule_ok(m, r))
				continue;
			char lab[100];
			if (r->label)
				snprintf(lab, sizeof(lab), "%s", P(m, r->label));
			else
				pretty(P(m, m->syms[r->a].name), lab, sizeof(lab));
			n = add_opt(m, out, n, max, r->a, lab);
		}
		break;
	default:
		break;
	}
	return n;
}

int motor_options2(motor_t *m, mverb_t v, int a, mopt_t *out, int max)
{
	int n = 0;
	int here_loc = LOC_SALA(m->room);
	switch (v) {
	case MV_FALAR:
		for (int i = 0; i < m->nrule; i++) {
			const rule_t *r = &m->rules[i];
			if (r->verb != MV_FALAR || !slot(r->a, a) || !r->b || r->b == SYM_ANY || !rule_ok(m, r))
				continue;
			n = add_opt(m, out, n, max, r->b, P(m, m->topics[m->syms[r->b].idx].name));
		}
		break;
	case MV_USAR:
		if (any_rule(m, MV_USAR, a, 0))
			return 0; /* usa-se sozinho */
		if (any_rule(m, MV_USAR, a, SYM_MIM))
			n = add_opt(m, out, n, max, SYM_MIM, "Em mim");
		n = add_objs(m, out, n, max, here_loc, ALL, a);
		n = add_objs(m, out, n, max, LOC_MOCHILA, ALL, a);
		break;
	case MV_DAR:
		n = add_objs(m, out, n, max, here_loc, PEOPLE, a);
		break;
	default:
		break;
	}
	return n;
}

/* ---------------- acções ---------------- */

int motor_act(motor_t *m, mverb_t v, int a, int b, const motor_io_t *io)
{
	if (b < 0)
		b = 0;
	m->result = MOTOR_OK;
	if (m->moves < 65000)
		m->moves++;
	int verb = v == MV_MOCHILA ? MV_OLHAR : (int)v;
	int r = find_rule(m, verb, a, b);
	char nm[100], nm2[100];
	if (r >= 0) {
		run_rule(m, r, io);
	} else {
		if (a > 0 && a < m->nsym && m->syms[a].kind == K_OBJ)
			obj_name(m, a, nm, sizeof(nm));
		else
			nm[0] = 0;
		switch (verb) {
		case MV_OLHAR:
			if (a == 0)
				look(m, io);
			else if (m->objs[m->syms[a].idx].txt.len)
				say_txt(m, io, m->objs[m->syms[a].idx].txt);
			else
				sayf(m, io, "Nada de especial.");
			break;
		case MV_FALAR:
			if (b)
				sayf(m, io, "%s não tem nada a dizer sobre isso.", nm);
			else
				sayf(m, io, "%s olha para ti e encolhe os ombros.", nm);
			break;
		case MV_APANHAR: {
			const obj_t *o = &m->objs[m->syms[a].idx];
			if (o->type == T_COISA) {
				m->val[a] = LOC_MOCHILA;
				sayf(m, io, "Guardaste na mochila: %s.", nm);
			} else {
				sayf(m, io, "Isso não sai do sítio.");
			}
			break;
		}
		case MV_USAR:
			if (b) {
				obj_name(m, b, nm2, sizeof(nm2));
				sayf(m, io, "Usar %s em %s não dá nada.", nm, nm2);
			} else {
				sayf(m, io, "Não sabes o que fazer com isso aqui.");
			}
			break;
		case MV_DAR:
			if (b) {
				obj_name(m, b, nm2, sizeof(nm2));
				sayf(m, io, "%s não quer isso.", nm2);
			} else {
				sayf(m, io, "Não há aqui ninguém a quem dar.");
			}
			break;
		case MV_IR:
			if (a > 0 && m->syms[a].kind == K_SALA) {
				const char *snd = P(m, m->rooms[m->syms[a].idx].enter_snd);
				play(m, io, *snd ? snd : "passos");
				enter_room(m, a, io);
			}
			break;
		default:
			sayf(m, io, "Nada acontece.");
			break;
		}
	}
	/* QUANDO: depois (todas as que servem, uma vez cada) */
	for (int i = 0; i < m->nrule && !(m->result & (MOTOR_MORREU | MOTOR_GANHOU)); i++)
		if (m->rules[i].verb == RV_DEPOIS && rule_ok(m, &m->rules[i]))
			run_rule(m, i, io);
	return m->result;
}

/* ---------------- gravação ---------------- */

#define SAVE_MAGIC 0x3154474Du /* "MGT1" */

typedef struct {
	uint32_t magic;
	int32_t fsize;
	uint16_t nsym, room;
	uint8_t character, pad;
	int16_t score;
	uint16_t moves;
	uint16_t pad2;
	uint32_t rnd;
} save_hdr_t;

bool motor_save(const motor_t *m, const char *path)
{
	FILE *f = fopen(path, "wb");
	if (!f)
		return false;
	save_hdr_t h = { SAVE_MAGIC, (int32_t)m->fsize, (uint16_t)m->nsym, m->room, m->character, 0, m->score,
		             m->moves, 0, m->rnd };
	bool ok = fwrite(&h, sizeof(h), 1, f) == 1 &&
	          fwrite(m->val, sizeof(int16_t), (size_t)m->nsym, f) == (size_t)m->nsym;
	ok &= fclose(f) == 0;
	return ok;
}

bool motor_restore(motor_t *m, const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	save_hdr_t h;
	bool ok = fread(&h, sizeof(h), 1, f) == 1 && h.magic == SAVE_MAGIC && h.fsize == (int32_t)m->fsize &&
	          h.nsym == m->nsym && h.room < m->nsym && m->syms[h.room].kind == K_SALA;
	int16_t *v = ok ? malloc((size_t)m->nsym * sizeof(int16_t)) : NULL;
	ok = ok && v && fread(v, sizeof(int16_t), (size_t)m->nsym, f) == (size_t)m->nsym;
	fclose(f);
	if (ok) {
		memcpy(m->val, v, (size_t)m->nsym * sizeof(int16_t));
		m->room = h.room;
		m->character = h.character;
		m->score = h.score;
		m->moves = h.moves;
		m->rnd = h.rnd;
	}
	free(v);
	return ok;
}

int motor_find(const motor_t *m, const char *id)
{
	char b[100];
	snprintf(b, sizeof(b), "%s", id);
	lower_id(b);
	return sym_find(m, b);
}
