/*
 * Emissor de infravermelhos do Cardputer (G44): NEC, Samsung, Sony (SIRC
 * de 12 bits) e Philips RC5.
 *
 * A portadora de 38 kHz vem do LEDC (o mesmo periférico da luz do ecrã,
 * noutro temporizador e canal); as marcas e os espaços fazem-se ligando o
 * pino ao sinal do LEDC ou a um nível baixo, contra o relógio, com a tarefa
 * na prioridade máxima. Assim não se gasta RAM com o driver do RMT (cerca
 * de 3 KB, que fariam falta em todo o firmware).
 *
 * NEC: 9 ms de marca, 4,5 ms de espaço, 32 bits (endereço, endereço
 * invertido ou byte alto do endereço estendido, comando, comando
 * invertido; bit menos significativo primeiro: marca de 560 µs e espaço de
 * 560 µs para 0 ou 1690 µs para 1) e a marca final. 38 kHz.
 * Samsung: igual, mas o cabeçalho é 4,5 + 4,5 ms e o endereço vai duas
 * vezes. Sony: 2,4 ms de marca, depois 7 bits do comando e 5 do endereço
 * (espaço de 600 µs e marca de 1200 µs para 1 ou 600 µs para 0), a 40 kHz,
 * três vezes, de 45 em 45 ms. RC5: código de Manchester, 889 µs por meia
 * célula, 14 bits (2 de início, alternância, 5 de endereço, 6 de comando),
 * a 36 kHz; o segundo bit de início é o 7.º bit do comando, invertido.
 */
#include "ir_tx.h"
#include "board.h"
#include "esp_log.h"

static const char *TAG = "ir";

#ifdef CSDA_QEMU
bool ir_tx_send(remote_proto_t proto, uint16_t addr, uint8_t cmd)
{
	ESP_LOGI(TAG, "%s endereço 0x%04X comando 0x%02X (emulador)", remote_proto_name(proto), addr, cmd);
	return true;
}
void ir_tx_end(void)
{
}
#else
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "soc/gpio_sig_map.h"

#define IR_TIMER   LEDC_TIMER_2
#define IR_CHANNEL LEDC_CHANNEL_6

static bool s_ready;
static uint32_t s_hz;
static bool s_toggle; /* RC5 */

static void carrier(bool on)
{
	if (on)
		esp_rom_gpio_connect_out_signal(PIN_IR_TX, LEDC_LS_SIG_OUT0_IDX + IR_CHANNEL, false, false);
	else {
		esp_rom_gpio_connect_out_signal(PIN_IR_TX, SIG_GPIO_OUT_IDX, false, false);
		gpio_set_level(PIN_IR_TX, 0);
	}
}

static bool init(uint32_t hz)
{
	if (s_ready && s_hz == hz)
		return true;
	if (s_ready) {
		if (ledc_set_freq(LEDC_LOW_SPEED_MODE, IR_TIMER, hz) != ESP_OK)
			return false;
		s_hz = hz;
		return true;
	}
	ledc_timer_config_t t = { .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT,
		                  .timer_num = IR_TIMER, .freq_hz = hz, .clk_cfg = LEDC_AUTO_CLK };
	ledc_channel_config_t c = { .gpio_num = PIN_IR_TX, .speed_mode = LEDC_LOW_SPEED_MODE,
		                    .channel = IR_CHANNEL, .timer_sel = IR_TIMER, .duty = 85 /* 33 % */ };
	esp_err_t e = ledc_timer_config(&t);
	if (e == ESP_OK)
		e = ledc_channel_config(&c);
	if (e != ESP_OK) {
		ESP_LOGE(TAG, "LEDC: %s", esp_err_to_name(e));
		return false;
	}
	gpio_set_direction(PIN_IR_TX, GPIO_MODE_OUTPUT);
	carrier(false);
	s_ready = true;
	s_hz = hz;
	return true;
}

void ir_tx_end(void)
{
	if (!s_ready)
		return;
	carrier(false);
	ledc_stop(LEDC_LOW_SPEED_MODE, IR_CHANNEL, 0);
	ledc_timer_rst(LEDC_LOW_SPEED_MODE, IR_TIMER);
	s_ready = false;
}

static inline void until(int64_t t)
{
	while (esp_timer_get_time() < t)
		;
}

bool ir_tx_send(remote_proto_t proto, uint16_t addr, uint8_t cmd)
{
	static int32_t fr[160];
	int n = remote_ir_frame(proto, addr, cmd, s_toggle, fr, 160);
	if (proto == RP_RC5)
		s_toggle = !s_toggle;
	if (n <= 0 || !init(remote_ir_carrier(proto)))
		return false;
	TaskHandle_t me = xTaskGetCurrentTaskHandle();
	UBaseType_t prio = uxTaskPriorityGet(me);
	vTaskPrioritySet(me, configMAX_PRIORITIES - 1);
	vTaskDelay(1); /* começa logo a seguir a um tique: a trama corre de seguida */
	int64_t t = esp_timer_get_time() + 50;
	until(t);
	for (int i = 0; i < n; i++) {
		carrier(fr[i] > 0);
		until(t += fr[i] > 0 ? fr[i] : -fr[i]);
	}
	carrier(false);
	vTaskPrioritySet(me, prio);
	ESP_LOGI(TAG, "%s 0x%X 0x%02X: %d durações", remote_proto_name(proto), addr, cmd, n);
	return true;
}
#endif
