#include "board.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_log.h"

static const char *TAG = "board";
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static adc_channel_t s_chan;

void board_init(void)
{
#ifdef CSDA_QEMU
	return; /* o emulador não tem o ADC da bateria */
#endif
	adc_unit_t unit;
	if (adc_oneshot_io_to_channel(PIN_BAT_ADC, &unit, &s_chan) != ESP_OK)
		return;
	adc_oneshot_unit_init_cfg_t ucfg = { .unit_id = unit };
	if (adc_oneshot_new_unit(&ucfg, &s_adc) != ESP_OK) {
		s_adc = NULL;
		return;
	}
	adc_oneshot_chan_cfg_t ccfg = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
	adc_oneshot_config_channel(s_adc, s_chan, &ccfg);
	adc_cali_curve_fitting_config_t cal = {
		.unit_id = unit, .chan = s_chan, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT,
	};
	if (adc_cali_create_scheme_curve_fitting(&cal, &s_cali) != ESP_OK) {
		ESP_LOGW(TAG, "sem calibração do ADC");
		s_cali = NULL;
	}
}

int board_battery_mv(void)
{
	if (!s_adc)
		return -1;
	int acc = 0, mv = 0;
	for (int i = 0; i < 8; i++) {
		int raw = 0;
		adc_oneshot_read(s_adc, s_chan, &raw);
		if (s_cali)
			adc_cali_raw_to_voltage(s_cali, raw, &mv);
		else
			mv = raw * 3100 / 4095;
		acc += mv;
	}
	return acc / 8 * 2; /* divisor 1:2 */
}

int board_battery_percent(void)
{
	int mv = board_battery_mv();
	if (mv < 0)
		return -1;
	/* Aproximação linear para LiPo: 3,35 V = 0 %, 4,15 V = 100 % */
	int p = (mv - 3350) * 100 / (4150 - 3350);
	return p < 0 ? 0 : p > 100 ? 100 : p;
}
