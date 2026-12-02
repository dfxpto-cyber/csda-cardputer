/*
 * Saída de áudio com mistura.
 *
 * Uma só tarefa (audio_out) é dona do I2S e mistura três fontes:
 *  - a voz: o eSpeak escreve as amostras num stream buffer (audio_write);
 *  - os efeitos: bips, som de arranque e sons dos jogos, gerados aqui a
 *    partir de uma fila de tons (sfx_play, audio_beep);
 *  - a música (player.c), noutro stream buffer, que baixa enquanto há voz.
 * Para gravar, a tarefa larga o I2S (o microfone usa o mesmo pino G43).
 * Assim um bip nunca espera pelo fim de uma frase, nem a interface fica
 * presa à espera do altifalante.
 */
#include "audio.h"
#include <math.h>
#include <stdatomic.h>
#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "esp_random.h"
#include "sfx.h"

static const char *TAG = "audio";
static i2s_chan_handle_t s_tx;
static bool s_ready;
static uint32_t s_rate;
static volatile int s_gain = 200; /* o altifalante é baixo; começa com ganho 2x */

#define FRAMES 256
/* ~93 ms de voz em espera: pouco atraso quando se interrompe a fala */
#define VOICE_BYTES 4096

static StreamBufferHandle_t s_voice, s_music;
static QueueHandle_t s_sfxq;
/* ~186 ms de música à frente: chega para um frame MP3 e uma ida ao cartão */
#define MUSIC_BYTES 4096 /* 93 ms a 22 kHz, mais os 70 ms do I2S */
static atomic_bool s_music_on;
static volatile int s_music_level = 70;
static atomic_bool s_suspend;
static SemaphoreHandle_t s_susp_done, s_resume;

/* ---------------- efeitos ---------------- */

enum { SFX_BELL = 100 }; /* interno: nota de sino (som de arranque) */

typedef struct {
	uint8_t wave, vol;
	uint16_t f0, f1, ms;
} tone_t;

static atomic_int s_sfx_pending;   /* tons na fila + tom em curso */
static atomic_bool s_sfx_cut;      /* sfx_flush: acabar já o tom em curso */

typedef struct {
	tone_t t;
	int pos, total, ramp;
	float ph, env, decay, held;
	uint32_t noise;
	bool on;
} gen_t;

static gen_t g;

static bool gen_next(void)
{
	if (!xQueueReceive(s_sfxq, &g.t, 0))
		return false;
	g.pos = 0;
	g.total = s_rate * g.t.ms / 1000;
	g.ramp = s_rate / 400; /* 2,5 ms para não estalar */
	g.ph = 0;
	g.env = 1;
	g.decay = g.total ? expf(logf(0.05f) / g.total) : 1;
	g.noise = esp_random() | 1;
	g.on = true;
	return true;
}

/* Próxima amostra dos efeitos (0 se não há nada). */
static inline int sfx_sample(void)
{
	if (!g.on && !gen_next())
		return 0;
	if (atomic_load(&s_sfx_cut)) {
		/* acabar depressa, com rampa curta */
		if (g.total - g.pos > g.ramp)
			g.total = g.pos + g.ramp;
		atomic_store(&s_sfx_cut, false);
	}
	tone_t *t = &g.t;
	int i = g.pos;
	float f = t->f0 + (float)(t->f1 - t->f0) * i / (g.total ? g.total : 1);
	float env = i < g.ramp ? (float)i / g.ramp : (g.total - i < g.ramp ? (float)(g.total - i) / g.ramp : 1);
	float v = 0;
	if (t->f0 == 0) {
		v = 0; /* pausa */
	} else if (t->wave == SFX_NOISE) {
		g.ph += f / s_rate;
		if (g.ph >= 1) {
			g.ph -= 1;
			g.noise ^= g.noise << 13; g.noise ^= g.noise >> 17; g.noise ^= g.noise << 5;
			g.held = (int16_t)g.noise / 32768.0f;
		}
		v = g.held;
	} else if (t->wave == SFX_BELL) {
		float w = 2.0f * (float)M_PI * f * i / s_rate;
		v = (sinf(w) + 0.3f * sinf(2 * w) + 0.1f * sinf(3 * w)) * 0.7f * g.env;
		g.env *= g.decay;
	} else {
		g.ph += f / s_rate;
		if (g.ph >= 1) g.ph -= 1;
		v = t->wave == SFX_SINE ? sinf(2 * (float)M_PI * g.ph) : (g.ph < 0.5f ? 0.6f : -0.6f);
	}
	if (++g.pos >= g.total) {
		g.on = false;
		atomic_fetch_sub(&s_sfx_pending, 1);
	}
	return (int)(v * env * 9000.0f * t->vol / 100);
}

static void queue_tone(int wave, int f0, int f1, int ms, int vol)
{
	if (!s_sfxq || ms <= 0)
		return;
	tone_t t = { .wave = wave, .vol = vol < 0 ? 0 : vol > 100 ? 100 : vol, .f0 = f0, .f1 = f1, .ms = ms };
	atomic_fetch_add(&s_sfx_pending, 1);
	if (xQueueSend(s_sfxq, &t, 0) != pdTRUE)
		atomic_fetch_sub(&s_sfx_pending, 1);
}

void sfx_init(void)
{
	/* nada: os efeitos são gerados pela tarefa de saída (audio_init) */
}

void sfx_play(sfx_wave_t w, int f0, int f1, int ms, int vol)
{
	queue_tone(w, f0, f1, ms, vol);
}

void sfx_pause(int ms)
{
	queue_tone(SFX_SQUARE, 0, 0, ms, 0);
}

void sfx_flush(void)
{
	tone_t t;
	while (s_sfxq && xQueueReceive(s_sfxq, &t, 0) == pdTRUE)
		atomic_fetch_sub(&s_sfx_pending, 1);
	atomic_store(&s_sfx_cut, true);
}

int sfx_idle(void)
{
	return atomic_load(&s_sfx_pending) == 0;
}

void audio_beep(int freq_hz, int ms)
{
	queue_tone(SFX_SINE, freq_hz, freq_hz, ms, 66);
}

/* Som de arranque: arpejo ascendente de dó maior, tipo sino. */
void audio_startup_sound(void)
{
	static const uint16_t hz[] = { 523, 659, 784, 1047 }, ms[] = { 120, 120, 120, 420 };
	for (int i = 0; i < 4; i++)
		queue_tone(SFX_BELL, hz[i], hz[i], ms[i], 60);
}

void audio_startup_sound_wait(void)
{
	for (int i = 0; i < 300 && !sfx_idle(); i++)
		vTaskDelay(pdMS_TO_TICKS(10));
}

/* ---------------- tarefa de saída ---------------- */

#ifndef CSDA_QEMU
static void i2s_start(void)
{
	i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
	cc.dma_desc_num = 6;
	cc.dma_frame_num = 256;
	cc.auto_clear = true; /* silêncio quando não há dados (evita zumbido) */
	ESP_ERROR_CHECK(i2s_new_channel(&cc, &s_tx, NULL));

	i2s_std_config_t sc = {
		.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(s_rate),
		.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
		.gpio_cfg = {
			.mclk = I2S_GPIO_UNUSED,
			.bclk = PIN_I2S_BCLK,
			.ws = PIN_I2S_WS,
			.dout = PIN_I2S_DOUT,
			.din = I2S_GPIO_UNUSED,
		},
	};
	/* mono duplicado nos dois canais: o NS4168 escolhe o canal pelo pino CTRL */
	sc.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
	ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &sc));
	ESP_ERROR_CHECK(i2s_channel_enable(s_tx));
}

static void i2s_stop(void)
{
	i2s_channel_disable(s_tx);
	i2s_del_channel(s_tx);
	s_tx = NULL;
}
#endif

static void out_task(void *arg)
{
	(void)arg;
	static int16_t voice[FRAMES], music[FRAMES], out[FRAMES];
	int duck = 0;       /* amostras que faltam com a música baixa */
	int mgain = 256;    /* ganho actual da música (256 = nível escolhido) */
#ifdef CSDA_QEMU
	uint32_t acc = 0;
#endif
	for (;;) {
		if (atomic_load(&s_suspend)) {
#ifndef CSDA_QEMU
			i2s_stop();
#endif
			xSemaphoreGive(s_susp_done);
			xSemaphoreTake(s_resume, portMAX_DELAY);
#ifndef CSDA_QEMU
			i2s_start();
#endif
			atomic_store(&s_suspend, false);
			continue;
		}
		bool fx = !sfx_idle();
		bool mus = atomic_load(&s_music_on);
		int n, m = 0;
		if (mus) {
			/* a música marca o passo; a voz entra sem esperar */
			bool v = xStreamBufferBytesAvailable(s_voice) > 0;
			m = xStreamBufferReceive(s_music, music, sizeof(music), (v || fx) ? 0 : pdMS_TO_TICKS(20)) / 2;
			n = xStreamBufferReceive(s_voice, voice, sizeof(voice), 0) / 2;
		} else {
			/* sem efeitos, espera pela voz; com efeitos, não pode esperar */
			n = xStreamBufferReceive(s_voice, voice, sizeof(voice), fx ? 0 : pdMS_TO_TICKS(20)) / 2;
		}
		int frames = n > m ? n : m;
		if (fx && frames < FRAMES)
			frames = FRAMES;
		if (frames == 0)
			continue;
		int gain = s_gain;
		if (n > 0)
			duck = s_rate / 3; /* a música fica baixa até 1/3 s depois da voz */
		int target = (duck > 0 ? 80 : 256) * s_music_level / 100;
		for (int i = 0; i < frames; i++) {
			int v = (i < n ? voice[i] : 0) + (fx ? sfx_sample() : 0);
			if (i < m) {
				if (mgain < target) mgain++;
				else if (mgain > target) mgain--;
				v += music[i] * mgain / 256;
			}
			v = v * gain / 100;
			out[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
		}
		duck -= frames;
		if (duck < 0)
			duck = 0;
#ifdef CSDA_QEMU
		/* o emulador não tem I2S: só se simula o tempo de reprodução */
		acc += frames;
		if (acc >= s_rate / 100) {
			vTaskDelay(pdMS_TO_TICKS(acc * 1000 / s_rate));
			acc = 0;
		}
#else
		size_t written;
		i2s_channel_write(s_tx, out, frames * sizeof(int16_t), &written, portMAX_DELAY);
#endif
	}
}

esp_err_t audio_init(uint32_t sample_rate)
{
	if (s_ready) {
		if (sample_rate != s_rate) {
			ESP_LOGE(TAG, "I2S já a %lu Hz, pedido %lu Hz", (unsigned long)s_rate, (unsigned long)sample_rate);
			return ESP_ERR_INVALID_STATE;
		}
		return ESP_OK;
	}
	s_rate = sample_rate;
#ifndef CSDA_QEMU
	i2s_start();
#endif
	s_voice = xStreamBufferCreate(VOICE_BYTES, 2);
	/* a fila da música nunca se liberta: cria-se já, com a memória ainda
	 * inteira (à primeira música, com a memória partida, podia não haver
	 * 8 KB seguidos) */
	s_music = xStreamBufferCreate(MUSIC_BYTES, 2);
	s_sfxq = xQueueCreate(48, sizeof(tone_t));
	s_susp_done = xSemaphoreCreateBinary();
	s_resume = xSemaphoreCreateBinary();
	/* núcleo 1, acima da voz (5): o altifalante nunca fica sem dados */
	xTaskCreatePinnedToCore(out_task, "audio", 3072, NULL, 7, NULL, 1);
	s_ready = true;
	ESP_LOGI(TAG, "I2S a %lu Hz", (unsigned long)sample_rate);
	return ESP_OK;
}

void audio_set_gain(int percent)
{
	if (percent < 10) percent = 10;
	if (percent > 400) percent = 400;
	s_gain = percent;
}

int audio_get_gain(void)
{
	return s_gain;
}

void audio_write(const int16_t *samples, size_t n)
{
	/* só a tarefa da voz escreve aqui (um stream buffer tem um só escritor) */
	if (s_ready)
		xStreamBufferSend(s_voice, samples, n * sizeof(int16_t), portMAX_DELAY);
}

/* ---------------- música ---------------- */

size_t audio_music_write(const int16_t *samples, size_t n, int ms)
{
	if (!s_music) {
		/* sem fila não se toca, mas espera-se na mesma: quem escreve em
		 * ciclo não pode ficar a girar sem largar o processador */
		vTaskDelay(pdMS_TO_TICKS(ms > 0 ? ms : 1));
		return 0;
	}
	return xStreamBufferSend(s_music, samples, n * sizeof(int16_t), pdMS_TO_TICKS(ms)) / sizeof(int16_t);
}

bool audio_music_enable(bool on)
{
	if (on && !s_music)
		s_music = xStreamBufferCreate(MUSIC_BYTES, 2);
	if (!s_music)
		return false;
	atomic_store(&s_music_on, on);
	if (!on) {
		/* a tarefa de saída pode estar a meio de uma leitura: dar-lhe tempo */
		for (int i = 0; i < 10; i++) {
			vTaskDelay(pdMS_TO_TICKS(10));
			if (xStreamBufferReset(s_music) == pdPASS)
				break;
		}
	}
	return true;
}

void audio_music_level(int percent)
{
	s_music_level = percent < 10 ? 10 : percent > 100 ? 100 : percent;
}

int audio_music_get_level(void)
{
	return s_music_level;
}

/* ---------------- gravação ---------------- */

void audio_suspend(void)
{
	if (!s_ready || atomic_load(&s_suspend))
		return;
	atomic_store(&s_suspend, true);
	xSemaphoreTake(s_susp_done, pdMS_TO_TICKS(1000));
}

void audio_resume(void)
{
	if (s_ready)
		xSemaphoreGive(s_resume);
}
