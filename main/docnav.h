/*
 * Navegação num ficheiro de texto por frases e parágrafos, sem carregar o
 * ficheiro todo para a RAM. Código portátil (testado no PC).
 */
#pragma once
#include <stdbool.h>
#include <stdio.h>
#include "textutil.h"

#define DOC_BLK 2048

typedef struct {
	FILE *f;
	long size;
	bool latin1;                    /* codificação detectada no início */
	char buf[DOC_BLK + 1];
	char speech[SEG_MAX * 3 + 8];   /* último segmento, pronto a falar */
} doc_t;

/* Abre e detecta a codificação. Devolve false se não conseguir abrir. */
bool doc_open(doc_t *d, const char *path);
void doc_close(doc_t *d);

/* Segmento (frase) que começa em `at` ou a seguir (salta espaços).
 * Preenche d->speech. *par = o segmento fecha um parágrafo. */
bool doc_segment(doc_t *d, long at, long *start, long *end, bool *par);
/* Maior início de parágrafo estritamente antes de `pos`. */
long doc_par_start_before(doc_t *d, long pos);
/* Início da frase anterior à que começa em `pos`. */
long doc_prev_segment(doc_t *d, long pos);
/* Início do parágrafo seguinte, ou -1 se não houver. */
long doc_next_paragraph(doc_t *d, long pos);
