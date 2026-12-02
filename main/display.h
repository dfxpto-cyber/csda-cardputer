#pragma once
#include <stdbool.h>
#include <stdint.h>

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define COL_BG    RGB565(0, 0, 0)
#define COL_FG    RGB565(255, 255, 255)
#define COL_HI_BG RGB565(255, 220, 0)   /* selecção: amarelo, alto contraste */
#define COL_HI_FG RGB565(0, 0, 0)
#define COL_DIM   RGB565(150, 150, 150)

void display_init(void);
/* Escala do texto: 1 = 30x8 caracteres, 2 = 15x4 (letra grande). */
void display_set_scale(int scale);
int display_get_scale(void);
int display_cols(void);
int display_rows(void);
void display_clear(void);
/* Escreve uma linha de texto UTF-8 (cortada à largura). */
void display_line(int row, const char *utf8, uint16_t fg, uint16_t bg);
/* Caixa de texto numa posição livre: pinta a largura `w` inteira com o
 * fundo e escreve o texto cortado à largura. `scale` 1 ou 2. */
void display_text(int x, int y, int w, const char *utf8, uint16_t fg, uint16_t bg, int scale);
/* Número de caracteres visíveis de um texto UTF-8. */
int display_text_len(const char *utf8);
void display_fill(int x, int y, int w, int h, uint16_t color);
/* Imagem de 1 bit (MSB à esquerda); shrink = 2 desenha a metade do tamanho. */
void display_bitmap(int x, int y, int w, int h, const uint8_t *bits, int shrink,
                    uint16_t fg, uint16_t bg);
/* Uma linha de pixels RGB565 (imagens PNG das aventuras do cartão). */
void display_rgb565_row(int x, int y, int w, const uint16_t *px);
/* Imagem de 16 cores comprimida (tools/make_scenes.py). */
void display_image_rle4(int x, int y, int w, int h, const uint16_t *pal, const uint8_t *rle);
#ifdef CSDA_QEMU
void display_qemu_dump(const char *name);
#endif
/* Teste: retroiluminação no máximo sem PWM (true) ou de volta ao brilho
 * das definições (false). */
void display_backlight_full(bool on);
/* Brilho 0-100 (0 desliga a retroiluminação). */
void display_set_brightness(int percent);
int display_get_brightness(void);
