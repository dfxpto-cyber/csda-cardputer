#include "tts.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include <espeak-ng/speak_lib.h>
#include "espeak_pack.h"
#include "audio.h"

static const char *TAG = "tts";

#define TTS_STACK   (32 * 1024) /* o eSpeak usa buffers grandes na pilha */
#define TTS_QUEUE   8

typedef struct {
	char *text;
	uint32_t gen;  /* geração: itens de gerações antigas são descartados */
	bool ssml;
} tts_item_t;

static QueueHandle_t s_q;
static atomic_uint s_gen;          /* incrementa a cada interrupção */
static atomic_int s_pending;       /* itens na fila + item em curso */
static uint32_t s_cur_gen;
static volatile int s_rate = 175, s_pitch = 50;
static int s_applied_rate = -1, s_applied_pitch = -1;
static volatile bool s_enabled = true;

static int synth_cb(short *wav, int n, espeak_EVENT *ev)
{
	(void)ev;
	if (s_cur_gen != atomic_load(&s_gen))
		return 1; /* aborta a síntese */
	if (wav && n > 0)
		audio_write(wav, n);
	return 0;
}

static void tts_task(void *arg)
{
	(void)arg;
	tts_item_t it;
	for (;;) {
		if (xQueueReceive(s_q, &it, portMAX_DELAY) != pdTRUE)
			continue;
		s_cur_gen = it.gen;
		if (it.gen == atomic_load(&s_gen)) {
			if (s_applied_rate != s_rate) {
				espeak_SetParameter(espeakRATE, s_rate, 0);
				s_applied_rate = s_rate;
			}
			if (s_applied_pitch != s_pitch) {
				espeak_SetParameter(espeakPITCH, s_pitch, 0);
				s_applied_pitch = s_pitch;
			}
			unsigned flags = espeakCHARS_UTF8 | (it.ssml ? espeakSSML : 0);
			espeak_Synth(it.text, strlen(it.text) + 1, 0, POS_CHARACTER, 0, flags, NULL, NULL);
		}
		free(it.text);
		atomic_fetch_sub(&s_pending, 1);
	}
}

esp_err_t tts_init(void)
{
	esp_err_t err = espeak_pack_mount();
	if (err != ESP_OK)
		return err;
	int64_t t0 = esp_timer_get_time();
	int rate = espeak_Initialize(AUDIO_OUTPUT_SYNCHRONOUS, 100, ESPEAK_PACK_MOUNT, 0);
	if (rate <= 0) {
		ESP_LOGE(TAG, "espeak_Initialize falhou (%d)", rate);
		return ESP_FAIL;
	}
	if (espeak_SetVoiceByName("roa/pt") != EE_OK) {
		ESP_LOGE(TAG, "voz roa/pt não encontrada");
		return ESP_FAIL;
	}
	espeak_SetSynthCallback(synth_cb);
	ESP_LOGI(TAG, "eSpeak NG pronto: %d Hz em %lld ms, heap livre %u B",
	         rate, (esp_timer_get_time() - t0) / 1000,
	         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
	if (audio_init(rate) != ESP_OK)
		return ESP_FAIL;
	s_q = xQueueCreate(TTS_QUEUE, sizeof(tts_item_t));
	/* núcleo 1: o teclado e a interface ficam no núcleo 0 */
	xTaskCreatePinnedToCore(tts_task, "tts", TTS_STACK, NULL, 5, NULL, 1);
	return ESP_OK;
}

static void enqueue(char *text, bool interrupt, bool ssml, bool force)
{
	if (!text)
		return;
#ifdef CSDA_QEMU
	ESP_LOGI("FALA", "%s%s%s", interrupt ? "[!] " : "", (!s_enabled && !force) ? "(calada) " : "", text);
#endif
	if (interrupt) {
		atomic_fetch_add(&s_gen, 1);
		tts_item_t old;
		while (xQueueReceive(s_q, &old, 0) == pdTRUE) {
			free(old.text);
			atomic_fetch_sub(&s_pending, 1);
		}
	}
	if (!s_enabled && !force) {
		free(text);
		return;
	}
	tts_item_t it = { .text = text, .gen = atomic_load(&s_gen), .ssml = ssml };
	atomic_fetch_add(&s_pending, 1);
	if (xQueueSend(s_q, &it, pdMS_TO_TICKS(2000)) != pdTRUE) {
		free(text);
		atomic_fetch_sub(&s_pending, 1);
	}
}

void tts_say(const char *text, bool interrupt)
{
	enqueue(strdup(text), interrupt, false, false);
}

void tts_say_always(const char *text, bool interrupt)
{
	enqueue(strdup(text), interrupt, false, true);
}

void tts_set_enabled(bool on)
{
	if (!on)
		tts_stop();
	s_enabled = on;
}

bool tts_get_enabled(void)
{
	return s_enabled;
}

void tts_sayf(bool interrupt, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	char *s = NULL;
	if (vasprintf(&s, fmt, ap) < 0)
		s = NULL;
	va_end(ap);
	enqueue(s, interrupt, false, false);
}

void tts_say_char(const char *c, bool interrupt)
{
	char *s = NULL;
	const char *esc = NULL;
	if (c[0] == '<') esc = "&lt;";
	else if (c[0] == '&') esc = "&amp;";
	else if (c[0] == '>') esc = "&gt;";
	if (asprintf(&s, "<speak><say-as interpret-as=\"characters\">%s</say-as></speak>",
	             esc ? esc : c) < 0)
		s = NULL;
	enqueue(s, interrupt, true, false);
}

void tts_stop(void)
{
	atomic_fetch_add(&s_gen, 1);
	tts_item_t old;
	while (xQueueReceive(s_q, &old, 0) == pdTRUE) {
		free(old.text);
		atomic_fetch_sub(&s_pending, 1);
	}
}

bool tts_idle(void)
{
	return atomic_load(&s_pending) == 0;
}

void tts_set_rate(int wpm)
{
	s_rate = wpm < 80 ? 80 : wpm > 450 ? 450 : wpm;
}

int tts_get_rate(void)
{
	return s_rate;
}

void tts_set_pitch(int p)
{
	s_pitch = p < 0 ? 0 : p > 100 ? 100 : p;
}

int tts_get_pitch(void)
{
	return s_pitch;
}
