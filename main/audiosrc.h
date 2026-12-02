/*
 * Fontes de áudio para a Música e as Notas áudio: MP3 (minimp3) e WAV
 * (PCM 16 bits ou IMA ADPCM), lidos em fluxo e entregues em mono 16 bits;
 * conversão de frequência para a saída; codificação IMA ADPCM (gravação).
 * Código portátil (testado no PC).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum { ASRC_NONE, ASRC_MP3, ASRC_WAV_PCM, ASRC_WAV_ADPCM };

typedef struct {
	FILE *f;
	int type;
	uint32_t rate;
	int channels;
	long data_start, data_end;
	uint32_t dur_ms;          /* 0 se desconhecida */
	uint64_t pos;             /* amostras (por canal) já entregues */
	char title[96], artist[64];
	/* MP3 */
	void *dec;
	uint8_t *in;
	size_t in_n;
	int16_t *pcm;             /* um frame descodificado (mono) */
	int pcm_n, pcm_p;
	int bitrate;
	bool vbr;
	uint32_t frames;          /* do cabeçalho Xing/Info (0 se não há) */
	uint8_t toc[100];
	bool has_toc;
	/* WAV */
	uint16_t block_align;
	int spb;                  /* amostras por bloco ADPCM */
	uint8_t *blk;
} asrc_t;

/* Abre (lê etiquetas ID3 e cabeçalhos). false se não é suportado. */
bool asrc_open(asrc_t *s, const char *path);
void asrc_close(asrc_t *s);
/* Reserva já a área de trabalho do MP3 (16 KB), antes de outras reservas
 * pequenas partirem o único bloco onde cabe. Liberta-a asrc_close. */
bool asrc_reserve_mp3(void);
/* Lê até cap amostras mono à frequência da fonte; 0 no fim. */
size_t asrc_read(asrc_t *s, int16_t *out, size_t cap);
/* Posição e salto, em milissegundos. */
uint32_t asrc_pos_ms(const asrc_t *s);
bool asrc_seek_ms(asrc_t *s, uint32_t ms);

/* ---------------- conversão de frequência ---------------- */

typedef struct {
	uint32_t in_rate, out_rate;
	uint32_t step;            /* in/out em 16.16 */
	uint32_t frac;
	int16_t prev, cur;
	bool have;
	int32_t lp1, lp2;         /* filtro passa-baixo antes de reduzir */
	bool filter;
} resampler_t;

void rs_init(resampler_t *r, uint32_t in_rate, uint32_t out_rate);
/* Converte n amostras; devolve quantas escreveu em out (cap chega para
 * n * out_rate / in_rate + 2). */
size_t rs_process(resampler_t *r, const int16_t *in, size_t n, int16_t *out, size_t cap);

/* ---------------- IMA ADPCM ---------------- */

typedef struct {
	int predictor;
	int index;
} adpcm_state_t;

/* Codifica um bloco WAV IMA ADPCM mono: 4 bytes de cabeçalho e depois
 * 2 amostras por byte. n = 2 * (block - 4) + 1 amostras. */
void adpcm_encode_block(adpcm_state_t *st, const int16_t *in, int n, uint8_t *out, int block);
int adpcm_decode_block(const uint8_t *in, int block, int16_t *out);

/* Cabeçalho WAV IMA ADPCM mono (60 bytes); samples = total de amostras. */
size_t wav_adpcm_header(uint8_t *h, uint32_t rate, int block, uint32_t data_bytes, uint32_t samples);
