/*
 * Leitor de PNG para as imagens das aventuras do cartão: lê o ficheiro aos
 * bocados (sem o carregar todo), reduz a imagem para caber numa área e
 * entrega linhas RGB565 já reduzidas. Código portátil (testado no PC contra
 * o Pillow, tests/host/test_png.c).
 *
 * Suporta todos os tipos de cor e profundidades do PNG, sem entrelaçamento
 * (Adam7). A transparência mistura-se com preto.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
	PNG_OK = 0,
	PNG_ERR_OPEN = -1,      /* o ficheiro não abre */
	PNG_ERR_FORMAT = -2,    /* não é PNG ou está estragado */
	PNG_ERR_INTERLACE = -3, /* PNG entrelaçado */
	PNG_ERR_TOO_BIG = -4,   /* linhas largas de mais para a memória */
	PNG_ERR_MEMORY = -5,
	PNG_ERR_STOPPED = -6,   /* row devolveu false */
};

/* Recebe a linha y (0 = a de cima da imagem reduzida), com w pixels. */
typedef bool (*png_row_fn)(void *ctx, int y, const uint16_t *rgb565, int w);

/* Lê o tamanho sem descomprimir. */
int png_size(const char *path, int *w, int *h);

/* Desenha a imagem reduzida para caber em maxw x maxh (mantém a proporção;
 * nunca aumenta). Escreve o tamanho final em *ow e *oh antes da primeira
 * linha (podem ser NULL). */
int png_decode(const char *path, int maxw, int maxh, png_row_fn row, void *ctx, int *ow, int *oh);

/* Frase para dizer ao utilizador. */
const char *png_error_text(int err);
