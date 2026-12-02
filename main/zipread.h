/*
 * Leitura de ficheiros ZIP (EPUB, DOCX, ODT) sem os carregar para a RAM:
 * percorre o directório central e descomprime uma entrada de cada vez.
 * Código portátil (testado no PC).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "inflate.h"

typedef struct {
	FILE *f;
	long size;
	uint32_t cd_off, cd_size;
	uint32_t count;
} zip_t;

typedef struct {
	uint32_t off;      /* cabeçalho local */
	uint32_t csize, usize;
	uint16_t method, flags;
} zip_entry_t;

enum {
	ZIP_OK = 0,
	ZIP_ERR_FORMAT = -10,
	ZIP_ERR_METHOD = -11,
	ZIP_ERR_ENCRYPTED = -12,
	ZIP_ERR_IO = -13,
};

bool zip_open(zip_t *z, FILE *f);

/* Chama fn para cada entrada (nome sem terminador, com o comprimento);
 * fn devolve false para parar. */
typedef bool (*zip_iter_fn)(void *ctx, const char *name, size_t nlen, const zip_entry_t *e);
bool zip_foreach(zip_t *z, zip_iter_fn fn, void *ctx);

/* Procura uma entrada pelo nome exacto. */
bool zip_find(zip_t *z, const char *name, zip_entry_t *e);

/* Descomprime a entrada para wr. Devolve ZIP_OK, INF_STOPPED ou um erro. */
int zip_extract(zip_t *z, const zip_entry_t *e, inflate_t *s, inf_write_fn wr, void *wctx);

/* Hash FNV-1a de 32 bits (para comparar nomes sem os guardar). */
uint32_t zip_hash(const char *s, size_t n);
