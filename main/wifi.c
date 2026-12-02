#include "wifi.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "nvs.h"

static const char *TAG = "wifi";

static esp_netif_t *s_nif;
static EventGroupHandle_t s_ev;
static bool s_on, s_base;
static char s_ip[20];
static uint32_t s_ip_raw;
static int s_fail_reason;

#define GOT_IP   BIT0
#define FAILED   BIT1

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void)arg;
	if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
		wifi_event_sta_disconnected_t *d = data;
		s_fail_reason = d->reason;
		s_ip[0] = 0;
		s_ip_raw = 0;
		xEventGroupSetBits(s_ev, FAILED);
	} else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
		ip_event_got_ip_t *e = data;
		snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&e->ip_info.ip));
		s_ip_raw = e->ip_info.ip.addr;
		xEventGroupSetBits(s_ev, GOT_IP);
	}
}

esp_err_t wifi_on(void)
{
#ifdef CSDA_QEMU
	return ESP_ERR_NOT_SUPPORTED; /* o emulador não tem Wi-Fi */
#endif
	if (s_on)
		return ESP_OK;
	if (!s_base) {
		esp_netif_init();
		esp_event_loop_create_default();
		s_ev = xEventGroupCreate();
		s_base = true;
	}
	s_nif = esp_netif_create_default_wifi_sta();
	esp_netif_set_hostname(s_nif, "csda");
	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	/* Menos buffers que por omissão (sem PSRAM): chega para transferir
	 * ficheiros e deixa memória para a voz e para o servidor. Fica no código
	 * para não depender de um sdkconfig antigo. */
	cfg.static_rx_buf_num = 6;
	cfg.dynamic_rx_buf_num = 12;
	cfg.dynamic_tx_buf_num = 12;
	cfg.ampdu_rx_enable = 0;
	cfg.ampdu_tx_enable = 0;
	esp_err_t e = esp_wifi_init(&cfg);
	if (e != ESP_OK) {
		esp_netif_destroy_default_wifi(s_nif);
		s_nif = NULL;
		return e;
	}
	esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event, NULL);
	esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL);
	esp_wifi_set_storage(WIFI_STORAGE_RAM);
	esp_wifi_set_mode(WIFI_MODE_STA);
	e = esp_wifi_start();
	if (e == ESP_OK) {
		esp_wifi_set_ps(WIFI_PS_NONE); /* transferências mais rápidas */
		s_on = true;
	} else {
		wifi_off();
	}
	return e;
}

int wifi_scan(wifi_net_t *out, int max)
{
	if (!s_on)
		return 0;
	wifi_scan_config_t sc = { .show_hidden = false };
	if (esp_wifi_scan_start(&sc, true) != ESP_OK)
		return 0;
	uint16_t n = 0;
	esp_wifi_scan_get_ap_num(&n);
	if (n > 24) n = 24;
	wifi_ap_record_t *rec = calloc(n ? n : 1, sizeof(wifi_ap_record_t));
	int k = 0;
	if (rec && esp_wifi_scan_get_ap_records(&n, rec) == ESP_OK) {
		/* já vêm ordenadas pelo sinal; tirar as repetidas e as sem nome */
		for (int i = 0; i < n && k < max; i++) {
			if (!rec[i].ssid[0])
				continue;
			bool dup = false;
			for (int j = 0; j < k && !dup; j++)
				dup = !strcmp(out[j].ssid, (const char *)rec[i].ssid);
			if (dup)
				continue;
			snprintf(out[k].ssid, sizeof(out[k].ssid), "%s", (const char *)rec[i].ssid);
			out[k].rssi = rec[i].rssi;
			out[k].open = rec[i].authmode == WIFI_AUTH_OPEN;
			k++;
		}
	} else {
		esp_wifi_clear_ap_list();
	}
	free(rec);
	return k;
}

static void time_sync(void)
{
	/* hora certa enquanto houver rede: os ficheiros recebidos ficam com a data
	 * certa. Hora de Portugal continental. */
	setenv("TZ", "WET0WEST,M3.5.0/1,M10.5.0", 1);
	tzset();
	if (esp_sntp_enabled())
		esp_sntp_stop();
	esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
	esp_sntp_setservername(0, "pool.ntp.org");
	esp_sntp_init();
}

esp_err_t wifi_connect(const char *ssid, const char *pass, int timeout_ms)
{
	if (!s_on)
		return ESP_ERR_INVALID_STATE;
	esp_wifi_disconnect();
	wifi_config_t c = { 0 };
	snprintf((char *)c.sta.ssid, sizeof(c.sta.ssid), "%s", ssid);
	snprintf((char *)c.sta.password, sizeof(c.sta.password), "%s", pass ? pass : "");
	c.sta.threshold.authmode = pass && pass[0] ? WIFI_AUTH_WEP : WIFI_AUTH_OPEN;
	c.sta.pmf_cfg.capable = true;
	esp_wifi_set_config(WIFI_IF_STA, &c);
	xEventGroupClearBits(s_ev, GOT_IP | FAILED);
	s_fail_reason = 0;
	esp_wifi_connect();
	EventBits_t b = xEventGroupWaitBits(s_ev, GOT_IP | FAILED, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
	if (b & GOT_IP) {
		ESP_LOGI(TAG, "ligado a %s, IP %s", ssid, s_ip);
		time_sync();
		return ESP_OK;
	}
	ESP_LOGW(TAG, "falhou a ligação a %s (razão %d)", ssid, s_fail_reason);
	esp_wifi_disconnect();
	/* razões 15 e 202-204: senha errada ou autenticação recusada */
	return (s_fail_reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || s_fail_reason == WIFI_REASON_AUTH_FAIL ||
	        s_fail_reason == WIFI_REASON_HANDSHAKE_TIMEOUT || s_fail_reason == 15)
	           ? ESP_ERR_INVALID_ARG
	           : (b & FAILED) ? ESP_FAIL : ESP_ERR_TIMEOUT;
}

const char *wifi_ip(void)
{
	return s_ip;
}

uint32_t wifi_ip_raw(void)
{
	return s_ip_raw;
}

void wifi_off(void)
{
	if (esp_sntp_enabled())
		esp_sntp_stop();
	if (s_on) {
		esp_event_handler_unregister(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, on_event);
		esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event);
		esp_wifi_disconnect();
		esp_wifi_stop();
	}
	esp_wifi_deinit();
	if (s_nif) {
		esp_netif_destroy_default_wifi(s_nif);
		s_nif = NULL;
	}
	s_on = false;
	s_ip[0] = 0;
	s_ip_raw = 0;
}

/* ---------------- redes guardadas ---------------- */

#define NS "wifi"

typedef struct {
	char ssid[33];
	char pass[65];
} saved_t;

static int load(saved_t *s)
{
	nvs_handle_t h;
	int n = 0;
	if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK)
		return 0;
	for (int i = 0; i < WIFI_SAVED_MAX; i++) {
		char k[4];
		size_t len = sizeof(saved_t);
		snprintf(k, sizeof(k), "n%d", i);
		if (nvs_get_blob(h, k, &s[n], &len) == ESP_OK && len == sizeof(saved_t) && s[n].ssid[0])
			n++;
	}
	nvs_close(h);
	return n;
}

static void store(const saved_t *s, int n)
{
	nvs_handle_t h;
	if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK)
		return;
	for (int i = 0; i < WIFI_SAVED_MAX; i++) {
		char k[4];
		snprintf(k, sizeof(k), "n%d", i);
		if (i < n)
			nvs_set_blob(h, k, &s[i], sizeof(saved_t));
		else
			nvs_erase_key(h, k);
	}
	nvs_commit(h);
	nvs_close(h);
}

int wifi_saved_list(char ssids[][33], int max)
{
	saved_t s[WIFI_SAVED_MAX];
	int n = load(s);
	for (int i = 0; i < n && i < max; i++)
		snprintf(ssids[i], 33, "%.32s", s[i].ssid);
	return n < max ? n : max;
}

bool wifi_saved_pass(const char *ssid, char *pass, int cap)
{
	saved_t s[WIFI_SAVED_MAX];
	int n = load(s);
	for (int i = 0; i < n; i++)
		if (!strcmp(s[i].ssid, ssid)) {
			snprintf(pass, cap, "%s", s[i].pass);
			return true;
		}
	return false;
}

void wifi_saved_add(const char *ssid, const char *pass)
{
	saved_t s[WIFI_SAVED_MAX + 1];
	int n = load(s + 1), k = 1;
	snprintf(s[0].ssid, sizeof(s[0].ssid), "%s", ssid);
	snprintf(s[0].pass, sizeof(s[0].pass), "%s", pass ? pass : "");
	/* a mais recente primeiro; sem repetir; as mais antigas saem */
	for (int i = 1; i <= n; i++)
		if (strcmp(s[i].ssid, ssid) && k < WIFI_SAVED_MAX)
			s[k++] = s[i];
	store(s, k);
}

void wifi_saved_forget(const char *ssid)
{
	saved_t s[WIFI_SAVED_MAX];
	int n = load(s), k = 0;
	for (int i = 0; i < n; i++)
		if (strcmp(s[i].ssid, ssid))
			s[k++] = s[i];
	store(s, k);
}

const char *wifi_signal_word(int rssi)
{
	return rssi >= -60 ? "sinal forte" : rssi >= -72 ? "sinal médio" : "sinal fraco";
}
