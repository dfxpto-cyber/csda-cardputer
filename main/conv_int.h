/* Peças internas dos conversores (convert.h). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include "convert.h"

/* ---------------- saída de texto ---------------- */

typedef struct {
	FILE *f, *idx;
	uint32_t off;         /* bytes escritos */
	int pend;             /* 0 nada, 1 espaço, 2 mudança de linha, 3 parágrafo */
	bool par_has_text;    /* o parágrafo actual já tem texto */
	bool par_heading;     /* o parágrafo actual é título (ou será) */
	bool par_marked;      /* título já registado no índice */
	uint32_t par_start;
	uint32_t chars;       /* caracteres visíveis escritos */
	uint32_t heads;
	bool err;
	size_t bn;
	char buf[512];
} tout_t;

void to_init(tout_t *o, FILE *f, FILE *idx);
void to_cp(tout_t *o, uint32_t cp);           /* um carácter (espaços juntam-se) */
void to_str(tout_t *o, const char *utf8);     /* texto UTF-8 */
void to_space(tout_t *o);
void to_break(tout_t *o);                     /* mudança de linha */
void to_par(tout_t *o);                       /* fim de parágrafo */
void to_heading(tout_t *o);                   /* o parágrafo actual é título */
bool to_finish(tout_t *o);                    /* despeja; false se houve erro */

/* ---------------- caracteres ---------------- */

uint32_t cp1252(uint8_t b);                   /* Windows-1252 -> Unicode */

typedef struct {
	uint32_t cp;
	int need;
	bool latin1;
} u8dec_t;
/* Devolve um carácter completo, ou -1 se ainda faltam bytes. */
int32_t u8_feed(u8dec_t *d, uint8_t b);

/* Entidade HTML/XML sem & e ; ("amp", "#233", "#xE9"); 0 se desconhecida. */
uint32_t entity_lookup(const char *name);

/* ---------------- HTML / XML ---------------- */

typedef struct markup markup_t;
/* name: nome da etiqueta em minúsculas (com o prefixo, p. ex. "w:p");
 * attrs: texto dos atributos tal como vem. */
typedef void (*mk_tag_fn)(markup_t *m, const char *name, const char *attrs, bool closing, bool selfclose);

struct markup {
	int st;
	char tag[48];
	int tl;
	char attrs[384];
	int al;
	char quote;
	char ent[16];
	int el;
	int dash;             /* comentários: contagem de '-' / ']' */
	u8dec_t dec;
	tout_t *out;          /* NULL: só etiquetas */
	int skip;             /* >0: texto ignorado */
	bool text_on;         /* false: texto ignorado (DOCX fora de w:t) */
	int pre;              /* >0: respeitar mudanças de linha */
	mk_tag_fn tag_cb;
	void *user;
	bool closing;
};

void mk_init(markup_t *m, tout_t *out, mk_tag_fn cb, void *user, bool latin1);
void mk_feed(markup_t *m, const uint8_t *p, size_t n);

/* Valor de um atributo (com ou sem aspas); false se não existe. */
bool mk_attr(const char *attrs, const char *name, char *out, size_t cap);

/* Etiquetas de HTML/XHTML (HTML simples e EPUB). */
void html_tag(markup_t *m, const char *name, const char *attrs, bool closing, bool selfclose);

/* ---------------- conversores ---------------- */

typedef struct {
	conv_progress_fn progress;
	void *ctx;
	long total, done;
	int last_pct;
	bool cancel;
} conv_prog_t;

/* Devolve false se o utilizador cancelou. */
bool prog_report(conv_prog_t *p, long done);

int conv_markdown(FILE *in, tout_t *o, conv_prog_t *p);
int conv_html(FILE *in, tout_t *o, conv_prog_t *p);
int conv_rtf(FILE *in, tout_t *o, conv_prog_t *p);
/* tmpbase: prefixo para ficheiros temporários (índice dos objectos). */
int conv_pdf(FILE *in, tout_t *o, conv_prog_t *p, const char *tmpbase);
int conv_zip(doc_fmt_t fmt, FILE *in, tout_t *o, conv_prog_t *p);
