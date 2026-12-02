/*
 * Descompressão DEFLATE (RFC 1951) em fluxo, com janela de 32 KB.
 * Código portátil (testado no PC contra o zlib). Usado pelos ZIP (EPUB,
 * DOCX, ODT) e pelos PDF (FlateDecode).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Lê até cap bytes comprimidos; devolve 0 no fim. */
typedef size_t (*inf_read_fn)(void *ctx, uint8_t *buf, size_t cap);
/* Recebe bytes descomprimidos; devolve false para parar. */
typedef bool (*inf_write_fn)(void *ctx, const uint8_t *p, size_t n);

enum {
	INF_OK = 0,
	INF_STOPPED = 1,    /* o escritor pediu para parar */
	INF_ERR_DATA = -1,  /* dados inválidos */
	INF_ERR_EOF = -2,   /* dados acabaram antes do fim */
};

#define INF_WIN 32768
/* a janela vai em 16 blocos de 2 KB: sem PSRAM, a heap raramente tem 32 KB
 * seguidos livres, e com música a tocar nem sempre tem 8 KB (uma imagem
 * de jogo, 240x64 com 16 cores, precisa de 7,7 KB de janela: 4 blocos) */
#define INF_CHUNK_BITS 11
#define INF_CHUNK (1 << INF_CHUNK_BITS)
#define INF_CHUNKS (INF_WIN / INF_CHUNK)

typedef struct {
	inf_read_fn rd;
	void *rctx;
	inf_write_fn wr;
	void *wctx;
	uint8_t in[512];
	size_t in_n, in_p;
	uint32_t in_total;      /* bytes lidos de rd */
	uint32_t bitbuf;
	int bitcnt;
	uint32_t out_total;
	size_t wpos, wflush;
	bool stop;
	short lencnt[16], lensym[288];
	short distcnt[16], distsym[30];
	uint8_t *win[INF_CHUNKS];
	size_t wcap; /* bytes de janela reservados (INF_WIN, ou menos) */
} inflate_t;

/* Cria o estado (~2 KB + 32 KB de janela em blocos). NULL sem memória. */
inflate_t *inflate_new(void);
/* Igual, mas para fluxos que nunca dão mais de max_out bytes (PNG): a
 * janela fica com o mínimo de blocos. Saída a mais pára a descompressão. */
inflate_t *inflate_new_cap(size_t max_out);
void inflate_free(inflate_t *s);

/* Descomprime um fluxo DEFLATE puro (sem cabeçalho zlib). */
int inflate_run(inflate_t *s, inf_read_fn rd, void *rctx, inf_write_fn wr, void *wctx);
/* Igual, mas salta o cabeçalho zlib de 2 bytes (PDF). */
int inflate_zlib(inflate_t *s, inf_read_fn rd, void *rctx, inf_write_fn wr, void *wctx);
/* Bytes comprimidos efectivamente usados (depois de inflate_*). */
uint32_t inflate_consumed(const inflate_t *s);
