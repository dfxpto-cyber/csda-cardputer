/*
 * CSDA: Canivete Suíço Digital Acessível para o M5Stack Cardputer v1.1
 * (ESP-IDF). Voz portuguesa com eSpeak NG, sem PSRAM: os dados de voz são
 * lidos directamente da flash.
 *
 * Arranque: som de arranque logo que o altifalante está pronto (sinal de
 * que o aparelho ligou), depois as boas-vindas faladas quando tudo arrancou.
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "audio.h"
#include "board.h"
#include "display.h"
#include "home.h"
#include "keyboard.h"
#include "sdcard.h"
#include "settings.h"
#include "tts.h"
#include "ui.h"

static const char *TAG = "main";

/* Sem voz, o erro é dado por três bips graves (e no ecrã). */
static void fatal(const char *l1, const char *l2)
{
	display_clear();
	display_line(0, l1, COL_FG, COL_BG);
	display_line(1, l2, COL_FG, COL_BG);
	for (;;) {
		for (int i = 0; i < 3; i++) {
			audio_beep(220, 200);
			vTaskDelay(pdMS_TO_TICKS(350));
		}
		vTaskDelay(pdMS_TO_TICKS(10000));
	}
}

static void centred(int y, const char *t, uint16_t fg, int scale)
{
	int w = display_text_len(t) * 8 * scale;
	if (w > 240) w = 240;
	display_text((240 - w) / 2, y, w, t, fg, COL_BG, scale);
}

void app_main(void)
{
	esp_err_t err = nvs_flash_init();
	if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		nvs_flash_erase();
		nvs_flash_init();
	}
	board_init();
	settings_load();

	audio_init(AUDIO_RATE);
	if (settings_boot_sound())
		audio_startup_sound();

	display_init();
	display_text(0, 0, 240, "CSDA", COL_FG, RGB565(0, 40, 120), 1);
	centred(UI_TOP + 8, "Canivete Suíço", COL_HI_BG, 2);
	centred(UI_TOP + 44, "Digital Acessível", COL_FG, 1);
	centred(UI_TOP + 84, "A arrancar...", COL_DIM, 1);

	ESP_LOGI(TAG, "a iniciar a voz");
	if (tts_init() != ESP_OK) {
		ESP_LOGE(TAG, "TTS indisponível");
		fatal("ERRO: dados de voz", "Ver README (flash)");
	}
	keyboard_init();
	ESP_LOGI(TAG, "a montar o microSD");
	sdcard_mount();
	ui_init();

	audio_startup_sound_wait();
	vTaskDelay(pdMS_TO_TICKS(600)); /* separar o som de arranque das boas-vindas */
	ESP_LOGI(TAG, "heap livre: %u B (maior bloco %u B)",
	         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
	         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
	tts_say("Bem-vindo ao Canivete Suíço Digital Acessível.", true);
	if (display_get_brightness() == 0)
		tts_say("O ecrã está desligado: Opt e depois L para o ligar.", false);
	home_run(true);
}
