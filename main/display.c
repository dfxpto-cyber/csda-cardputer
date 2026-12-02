#include "display.h"
#include <string.h>
#include "board.h"
#include "font8x16.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "ecra";

static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_done;
static int s_scale = 1, s_bright = 80;
/* buffer de uma linha de texto na escala máxima (2x): 240 x 32 px */
static uint16_t s_line[LCD_W * FONT_H * 2];

static inline uint16_t swap16(uint16_t c)
{
	/* SPI envia MSB primeiro: trocar bytes do RGB565 */
	return (uint16_t)((c >> 8) | (c << 8));
}

static bool on_flush(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
	BaseType_t hp = pdFALSE;
	xSemaphoreGiveFromISR(s_done, &hp);
	return hp == pdTRUE;
}

/* Retroiluminação como na biblioteca M5GFX para o Cardputer: PWM a 256 Hz
 * no GPIO38 (canal 7), com um mínimo de 16/255 para o ecrã nunca ficar
 * escuro de mais. A 5 kHz, como estava, o circuito pode não acender. */
#define BL_FREQ   256
#define BL_BITS   LEDC_TIMER_10_BIT
#define BL_MAX    1024
#define BL_OFFSET 64   /* 16/255 em 10 bits */

static void bl_apply(void)
{
	uint32_t duty = 0;
	if (s_bright >= 100)
		duty = BL_MAX; /* sempre ligado */
	else if (s_bright > 0)
		duty = BL_OFFSET + (uint32_t)(BL_MAX - BL_OFFSET) * s_bright / 100;
	ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, duty);
	ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7);
}

void display_set_brightness(int p)
{
	s_bright = p < 0 ? 0 : p > 100 ? 100 : p;
	if (!s_panel)
		return; /* ainda não iniciado: display_init aplica o valor */
	bl_apply();
}

void display_backlight_full(bool on)
{
#ifndef CSDA_QEMU
	if (on) {
		/* sem PWM: o pino fica simplesmente em nível alto */
		ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, 1);
	} else {
		bl_apply();
	}
#endif
}

int display_get_brightness(void)
{
	return s_bright;
}

void display_init(void)
{
	s_done = xSemaphoreCreateBinary();
#ifdef CSDA_QEMU
	return;
#endif

	ledc_timer_config_t lt = { .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = BL_BITS,
	                           .timer_num = LEDC_TIMER_3, .freq_hz = BL_FREQ, .clk_cfg = LEDC_AUTO_CLK };
	esp_err_t e = ledc_timer_config(&lt);
	if (e != ESP_OK)
		ESP_LOGE(TAG, "retroiluminação: ledc_timer_config %s", esp_err_to_name(e));
	ledc_channel_config_t lc = { .gpio_num = PIN_LCD_BL, .speed_mode = LEDC_LOW_SPEED_MODE,
	                             .channel = LEDC_CHANNEL_7, .timer_sel = LEDC_TIMER_3, .duty = 0 };
	e = ledc_channel_config(&lc);
	if (e != ESP_OK)
		ESP_LOGE(TAG, "retroiluminação: ledc_channel_config %s", esp_err_to_name(e));

	spi_bus_config_t bus = {
		.mosi_io_num = PIN_LCD_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_LCD_SCLK,
		.quadwp_io_num = -1, .quadhd_io_num = -1,
		.max_transfer_sz = sizeof(s_line),
	};
	ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

	esp_lcd_panel_io_handle_t io;
	esp_lcd_panel_io_spi_config_t io_cfg = {
		.dc_gpio_num = PIN_LCD_DC, .cs_gpio_num = PIN_LCD_CS,
		.pclk_hz = 40 * 1000 * 1000, .lcd_cmd_bits = 8, .lcd_param_bits = 8,
		.spi_mode = 0, .trans_queue_depth = 4,
		.on_color_trans_done = on_flush,
	};
	ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_cfg, &io));

	esp_lcd_panel_dev_config_t pc = {
		.reset_gpio_num = PIN_LCD_RST,
		.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
		.bits_per_pixel = 16,
	};
	ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &pc, &s_panel));
	esp_lcd_panel_reset(s_panel);
	esp_lcd_panel_init(s_panel);
	esp_lcd_panel_invert_color(s_panel, true);
	esp_lcd_panel_swap_xy(s_panel, LCD_SWAP_XY);
	esp_lcd_panel_mirror(s_panel, LCD_MIRROR_X, LCD_MIRROR_Y);
	esp_lcd_panel_set_gap(s_panel, LCD_GAP_X, LCD_GAP_Y);
	display_clear();
	esp_lcd_panel_disp_on_off(s_panel, true);
	display_set_brightness(s_bright);
}

void display_set_scale(int s)
{
	s_scale = s >= 2 ? 2 : 1;
}

int display_get_scale(void)
{
	return s_scale;
}

int display_cols(void)
{
	return LCD_W / (FONT_W * s_scale);
}

int display_rows(void)
{
	return LCD_H / (FONT_H * s_scale);
}

#ifdef CSDA_QEMU
/* O emulador não tem ecrã: guarda-se uma cópia para display_qemu_dump(). */
#include <stdio.h>
#include <stdlib.h>
static uint16_t *s_fb;

void display_qemu_dump(const char *name)
{
	if (!s_fb)
		return;
	/* uma linha por fila de pixels, em corridas "cor*n" (RGB565 trocado) */
	printf("SNAP %s\n", name);
	for (int y = 0; y < LCD_H; y++) {
		printf("R%d:", y);
		const uint16_t *row = s_fb + y * LCD_W;
		for (int x = 0; x < LCD_W;) {
			int n = 1;
			while (x + n < LCD_W && row[x + n] == row[x]) n++;
			printf("%x*%d,", row[x], n);
			x += n;
		}
		printf("\n");
	}
	printf("ENDSNAP\n");
	fflush(stdout);
}
#endif

static void flush(int x0, int y0, int x1, int y1)
{
#ifdef CSDA_QEMU
	if (!s_fb)
		s_fb = calloc(LCD_W * LCD_H, 2);
	if (s_fb)
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++)
				s_fb[y * LCD_W + x] = s_line[(y - y0) * (x1 - x0) + (x - x0)];
	return;
#endif
	esp_lcd_panel_draw_bitmap(s_panel, x0, y0, x1, y1, s_line);
	/* com tempo limite: um problema no ecrã nunca deve bloquear a voz */
	xSemaphoreTake(s_done, pdMS_TO_TICKS(200));
}

void display_clear(void)
{
	uint16_t b = swap16(COL_BG);
	for (size_t i = 0; i < sizeof(s_line) / 2; i++)
		s_line[i] = b;
	int h = FONT_H * 2;
	for (int y = 0; y < LCD_H; y += h)
		flush(0, y, LCD_W, y + h > LCD_H ? LCD_H : y + h);
}

/* Descodifica o próximo carácter UTF-8 e devolve o índice do glifo. */
static int next_glyph(const char **p)
{
	const unsigned char *s = (const unsigned char *)*p;
	uint32_t cp;
	if (s[0] < 0x80) {
		cp = s[0];
		*p += 1;
	} else if ((s[0] & 0xE0) == 0xC0 && s[1]) {
		cp = ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
		*p += 2;
	} else if ((s[0] & 0xF0) == 0xE0 && s[1] && s[2]) {
		cp = ((s[0] & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
		*p += 3;
		/* aspas e travessões tipográficos */
		if (cp == 0x2018 || cp == 0x2019) cp = '\'';
		else if (cp == 0x201C || cp == 0x201D) cp = '"';
		else if (cp == 0x2013 || cp == 0x2014) cp = '-';
		else if (cp == 0x2026) cp = '.';
	} else {
		cp = '?';
		*p += 1;
		while ((**p & 0xC0) == 0x80) (*p)++;
	}
	if (cp >= 0x20 && cp <= 0x7E) return cp - 0x20;
	if (cp >= 0xA0 && cp <= 0xFF) return cp - 0xA0 + 95;
	return '?' - 0x20;
}

int display_text_len(const char *text)
{
	int n = 0;
	for (const char *p = text ? text : ""; *p; n++)
		next_glyph(&p);
	return n;
}

void display_text(int x, int y, int w, const char *text, uint16_t fg, uint16_t bg, int sc)
{
	sc = sc >= 2 ? 2 : 1;
	int cw = FONT_W * sc, ch = FONT_H * sc;
	if (x < 0) x = 0;
	if (x + w > LCD_W) w = LCD_W - x;
	if (w <= 0 || y < 0 || y + ch > LCD_H)
		return;
	uint16_t f = swap16(fg), b = swap16(bg);
	for (int i = 0; i < w * ch; i++)
		s_line[i] = b;
	const char *p = text ? text : "";
	for (int col = 0; *p && (col + 1) * cw <= w; col++) {
		const uint8_t *g = font8x16[next_glyph(&p)];
		for (int gy = 0; gy < FONT_H; gy++)
			for (int gx = 0; gx < FONT_W; gx++)
				if (g[gy] & (0x80 >> gx))
					for (int dy = 0; dy < sc; dy++)
						for (int dx = 0; dx < sc; dx++)
							s_line[(gy * sc + dy) * w + col * cw + gx * sc + dx] = f;
	}
	flush(x, y, x + w, y + ch);
}

void display_line(int row, const char *text, uint16_t fg, uint16_t bg)
{
	display_text(0, row * FONT_H * s_scale, LCD_W, text, fg, bg, s_scale);
}

void display_fill(int x, int y, int w, int h, uint16_t color)
{
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > LCD_W) w = LCD_W - x;
	if (y + h > LCD_H) h = LCD_H - y;
	if (w <= 0 || h <= 0)
		return;
	uint16_t c = swap16(color);
	int max_rows = (int)(sizeof(s_line) / 2) / w;
	for (int i = 0; i < w * (h < max_rows ? h : max_rows); i++)
		s_line[i] = c;
	for (int y0 = y; y0 < y + h; y0 += max_rows) {
		int y1 = y0 + max_rows > y + h ? y + h : y0 + max_rows;
		flush(x, y0, x + w, y1);
	}
}

void display_image_rle4(int x, int y, int w, int h, const uint16_t *pal, const uint8_t *rle)
{
	/* corridas de 4 bits: cada byte = (n-1)<<4 | cor; desenha-se em faixas
	 * do tamanho do buffer de linhas */
	if (w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > LCD_W || y + h > LCD_H)
		return;
	int band = (int)(sizeof(s_line) / 2) / w;
	int run = 0;
	uint16_t col = 0;
	for (int y0 = 0; y0 < h; y0 += band) {
		int bh = h - y0 < band ? h - y0 : band;
		for (int i = 0; i < bh * w; i++) {
			if (run == 0) {
				uint8_t b = *rle++;
				run = (b >> 4) + 1;
				col = swap16(pal[b & 15]);
			}
			s_line[i] = col;
			run--;
		}
		flush(x, y + y0, x + w, y + y0 + bh);
	}
}

void display_rgb565_row(int x, int y, int w, const uint16_t *px)
{
	/* uma linha de pixels RGB565 (ordem normal; troca-se aqui para o ecrã) */
	if (w <= 0 || x < 0 || y < 0 || y >= LCD_H || x + w > LCD_W || w > (int)(sizeof(s_line) / 2))
		return;
	for (int i = 0; i < w; i++)
		s_line[i] = swap16(px[i]);
	flush(x, y, x + w, y + 1);
}

void display_bitmap(int x, int y, int w, int h, const uint8_t *bits, int shrink,
                    uint16_t fg, uint16_t bg)
{
	/* bits: 1 bit por pixel, linhas de (w+7)/8 bytes, MSB à esquerda.
	 * shrink = 2 desenha a metade do tamanho (um pixel aceso em 2x2 basta). */
	shrink = shrink >= 2 ? 2 : 1;
	int ow = w / shrink, oh = h / shrink, stride = (w + 7) / 8;
	if (ow * oh > (int)(sizeof(s_line) / 2) || x < 0 || y < 0 || x + ow > LCD_W || y + oh > LCD_H)
		return;
	uint16_t f = swap16(fg), b = swap16(bg);
	for (int oy = 0; oy < oh; oy++)
		for (int ox = 0; ox < ow; ox++) {
			bool on = false;
			for (int dy = 0; dy < shrink && !on; dy++)
				for (int dx = 0; dx < shrink && !on; dx++) {
					int sx = ox * shrink + dx, sy = oy * shrink + dy;
					on = bits[sy * stride + sx / 8] & (0x80 >> (sx % 8));
				}
			s_line[oy * ow + ox] = on ? f : b;
		}
	flush(x, y, x + ow, y + oh);
}
