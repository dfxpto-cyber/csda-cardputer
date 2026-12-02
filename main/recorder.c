/* Gravação do microfone (recorder.h). */
#include "recorder.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "audiosrc.h"
#include "board.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#ifndef CSDA_QEMU
#include "driver/i2s_pdm.h"
#else
#include <math.h>
#endif

static const char *TAG = "gravar";

#define BLOCK 256
#define SPB ((BLOCK - 4) * 2 + 1)
#define GAIN 8

static FILE *s_f;
static TaskHandle_t s_task;
static volatile bool s_stop, s_failed;
static volatile uint32_t s_samples, s_bytes;
static volatile int s_level;
#ifndef CSDA_QEMU
static i2s_chan_handle_t s_rx;
#endif

static void task(void *arg)
{
	(void)arg;
	static int16_t pcm[SPB];
	static uint8_t blk[BLOCK];
	adpcm_state_t st = { 0, 0 };
	int32_t dc_x = 0, dc_y = 0; /* filtro que tira a componente contínua */
	int filled = 0, peak = 0, peak_n = 0;
#ifdef CSDA_QEMU
	uint32_t t = 0;
#endif
	while (!s_stop) {
		int16_t raw[256];
		size_t got = 0;
#ifndef CSDA_QEMU
		if (i2s_channel_read(s_rx, raw, sizeof(raw), &got, pdMS_TO_TICKS(200)) != ESP_OK)
			continue;
		got /= 2;
#else
		/* o emulador não tem microfone: um tom de 300 Hz que sobe e desce */
		for (int i = 0; i < 256; i++, t++)
			raw[i] = (int16_t)(1500 * sinf(2 * 3.14159f * 300 * t / REC_RATE) * (0.5f + 0.5f * sinf(t / 8000.0f)));
		got = 256;
		vTaskDelay(pdMS_TO_TICKS(16));
#endif
		for (size_t i = 0; i < got; i++) {
			int32_t x = raw[i];
			/* y = x - x[-1] + 0,995 y[-1] */
			int32_t y = x - dc_x + (dc_y * 1019 >> 10);
			dc_x = x;
			dc_y = y;
			int32_t v = y * GAIN;
			if (v > 32767) v = 32767;
			if (v < -32768) v = -32768;
			pcm[filled++] = (int16_t)v;
			int a = v < 0 ? -v : v;
			if (a > peak) peak = a;
			if (++peak_n >= REC_RATE / 10) {
				s_level = peak * 100 / 32768;
				peak = peak_n = 0;
			}
			if (filled == SPB) {
				adpcm_encode_block(&st, pcm, SPB, blk, BLOCK);
				if (fwrite(blk, 1, BLOCK, s_f) != BLOCK) {
					s_failed = true;
					s_stop = true;
					break;
				}
				s_samples += SPB;
				s_bytes += BLOCK;
				filled = 0;
			}
		}
	}
	s_task = NULL;
	vTaskDelete(NULL);
}

bool rec_start(const char *path)
{
	if (s_task)
		return false;
	s_f = fopen(path, "wb");
	if (!s_f)
		return false;
	uint8_t h[60];
	wav_adpcm_header(h, REC_RATE, BLOCK, 0, 0);
	if (fwrite(h, 1, sizeof(h), s_f) != sizeof(h)) {
		fclose(s_f);
		s_f = NULL;
		return false;
	}
	s_stop = s_failed = false;
	s_samples = s_bytes = 0;
	s_level = 0;
	audio_suspend();
#ifndef CSDA_QEMU
	i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
	cc.dma_desc_num = 4;
	cc.dma_frame_num = 256;
	i2s_pdm_rx_config_t pc = {
		.clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(REC_RATE),
		.slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
		.gpio_cfg = { .clk = PIN_MIC_CLK, .din = PIN_MIC_DATA },
	};
	if (i2s_new_channel(&cc, NULL, &s_rx) != ESP_OK || i2s_channel_init_pdm_rx_mode(s_rx, &pc) != ESP_OK ||
	    i2s_channel_enable(s_rx) != ESP_OK) {
		ESP_LOGE(TAG, "microfone não arranca");
		if (s_rx) i2s_del_channel(s_rx);
		s_rx = NULL;
		audio_resume();
		fclose(s_f);
		s_f = NULL;
		remove(path);
		return false;
	}
#endif
	if (xTaskCreatePinnedToCore(task, "gravar", 4096, NULL, 6, &s_task, 0) != pdPASS) {
		rec_stop();
		return false;
	}
	ESP_LOGI(TAG, "a gravar %s", path);
	return true;
}

bool rec_running(void)
{
	return s_task != NULL && !s_stop;
}

uint32_t rec_ms(void)
{
	return (uint32_t)((uint64_t)s_samples * 1000 / REC_RATE);
}

int rec_level(void)
{
	return s_level;
}

uint32_t rec_stop(void)
{
	s_stop = true;
	for (int i = 0; i < 100 && s_task; i++)
		vTaskDelay(pdMS_TO_TICKS(10));
#ifndef CSDA_QEMU
	if (s_rx) {
		i2s_channel_disable(s_rx);
		i2s_del_channel(s_rx);
		s_rx = NULL;
	}
#endif
	audio_resume();
	uint32_t ms = rec_ms();
	if (s_f) {
		uint8_t h[60];
		wav_adpcm_header(h, REC_RATE, BLOCK, s_bytes, s_samples);
		fseek(s_f, 0, SEEK_SET);
		fwrite(h, 1, sizeof(h), s_f);
		if (fclose(s_f) != 0)
			s_failed = true;
		s_f = NULL;
	}
	ESP_LOGI(TAG, "gravado: %u ms%s", (unsigned)ms, s_failed ? " (erro de escrita)" : "");
	return s_failed ? 0 : ms;
}
