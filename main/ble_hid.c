/*
 * Comando por Bluetooth (HID sobre BLE, NimBLE): o Cardputer aparece como
 * teclado com teclas multimédia. Cada aparelho tem o seu endereço próprio
 * (como na Central: a box "… Comando", a Apple TV "… Apple TV", o
 * smartphone "… Teclado"), para cada um ficar emparelhado à parte.
 *
 * Relatórios: 1 = teclado (modificadores, reservado, 6 teclas);
 *             2 = multimédia (uma tecla de 16 bits, página 0x0C).
 * Emparelhamento "Just Works" (sem código), com ligação guardada.
 *
 * O serviço HID é montado aqui, directamente sobre o NimBLE (sem o
 * componente esp_hid): o esp_hid trocava a função de arranque do NimBLE
 * pela sua (o anúncio nunca começava), deixava uma tarefa de 4 KB por cada
 * vez que se abria o Comando e, ao desligar, apagava os serviços com o
 * Bluetooth ainda a correr (reiniciava o aparelho). Ao desligar, agora,
 * pára-se primeiro o NimBLE e só depois se liberta a memória.
 */
#include "ble_hid.h"
#include <string.h>
#include "esp_log.h"

static const char *TAG = "bthid";

#ifdef CSDA_QEMU
esp_err_t ble_hid_start(int slot, const char *name)
{
	(void)slot;
	(void)name;
	return ESP_ERR_NOT_SUPPORTED;
}
void ble_hid_stop(void)
{
}
bool ble_hid_connected(void)
{
	return false;
}
bool ble_hid_active(void)
{
	return false;
}
bool ble_hid_key(uint8_t key, uint8_t mod)
{
	(void)key;
	(void)mod;
	return false;
}
bool ble_hid_consumer(uint16_t usage)
{
	(void)usage;
	return false;
}
void ble_hid_forget(void)
{
}
#else
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_mac.h"
#include "host/ble_hs.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

void ble_store_config_init(void);

#define APPEARANCE_KEYBOARD 0x03C1

static const uint8_t REPORT_MAP[] = {
	/* teclado, relatório 1 */
	0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01,
	0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02,
	0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
	0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02,
	0x95, 0x01, 0x75, 0x03, 0x91, 0x01,
	0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00,
	0xC0,
	/* multimédia, relatório 2 */
	0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,
	0x15, 0x00, 0x26, 0xFF, 0x03, 0x19, 0x00, 0x2A, 0xFF, 0x03, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00,
	0xC0,
};

/* HID 1.11, sem país, "normalmente ligável" */
static const uint8_t HID_INFO[] = { 0x11, 0x01, 0x00, 0x02 };
/* PnP: origem USB, fabricante 0x16C0, produto 0x05DF, versão 1.00 */
static const uint8_t PNP_ID[] = { 0x02, 0xC0, 0x16, 0xDF, 0x05, 0x00, 0x01 };
static const uint8_t REF_KB_IN[] = { 1, 1 }, REF_KB_OUT[] = { 1, 2 }, REF_CC_IN[] = { 2, 1 };

static uint8_t s_kb[8], s_cc[2], s_leds, s_proto = 1, s_battery = 100;
static uint16_t s_h_kb, s_h_cc, s_h_batt;

/* o que cada atributo devolve ou guarda */
enum { A_INFO = 1, A_MAP, A_CTRL, A_PROTO, A_KB_IN, A_KB_OUT, A_CC_IN, A_REF_KB_IN, A_REF_KB_OUT,
       A_REF_CC_IN, A_MANUF, A_PNP, A_BATT };

static int put(struct os_mbuf *om, const void *d, size_t n)
{
	return os_mbuf_append(om, d, n) == 0 ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static int access_cb(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctx, void *arg)
{
	(void)conn;
	(void)attr;
	int what = (int)(intptr_t)arg;
	bool rd = ctx->op == BLE_GATT_ACCESS_OP_READ_CHR || ctx->op == BLE_GATT_ACCESS_OP_READ_DSC;
	if (rd) {
		switch (what) {
		case A_INFO: return put(ctx->om, HID_INFO, sizeof(HID_INFO));
		case A_MAP: return put(ctx->om, REPORT_MAP, sizeof(REPORT_MAP));
		case A_PROTO: return put(ctx->om, &s_proto, 1);
		case A_KB_IN: return put(ctx->om, s_kb, sizeof(s_kb));
		case A_KB_OUT: return put(ctx->om, &s_leds, 1);
		case A_CC_IN: return put(ctx->om, s_cc, sizeof(s_cc));
		case A_REF_KB_IN: return put(ctx->om, REF_KB_IN, 2);
		case A_REF_KB_OUT: return put(ctx->om, REF_KB_OUT, 2);
		case A_REF_CC_IN: return put(ctx->om, REF_CC_IN, 2);
		case A_MANUF: return put(ctx->om, "CSDA", 4);
		case A_PNP: return put(ctx->om, PNP_ID, sizeof(PNP_ID));
		case A_BATT: return put(ctx->om, &s_battery, 1);
		default: return BLE_ATT_ERR_UNLIKELY;
		}
	}
	/* escritas: o modo de protocolo, o ponto de controlo e as luzes do teclado */
	uint8_t v = 0;
	uint16_t len = OS_MBUF_PKTLEN(ctx->om);
	if (len >= 1)
		os_mbuf_copydata(ctx->om, 0, 1, &v);
	if (what == A_PROTO)
		s_proto = v;
	else if (what == A_KB_OUT)
		s_leds = v;
	return 0;
}

#define CHR_F_RD_ENC (BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_READ_ENC)

static const struct ble_gatt_svc_def SVCS[] = {
	{
		.type = BLE_GATT_SVC_TYPE_PRIMARY,
		.uuid = BLE_UUID16_DECLARE(0x1812), /* HID */
		.characteristics = (struct ble_gatt_chr_def[]){
			{ .uuid = BLE_UUID16_DECLARE(0x2A4A), .access_cb = access_cb, .arg = (void *)A_INFO,
			  .flags = BLE_GATT_CHR_F_READ },
			{ .uuid = BLE_UUID16_DECLARE(0x2A4B), .access_cb = access_cb, .arg = (void *)A_MAP,
			  .flags = CHR_F_RD_ENC },
			{ .uuid = BLE_UUID16_DECLARE(0x2A4C), .access_cb = access_cb, .arg = (void *)A_CTRL,
			  .flags = BLE_GATT_CHR_F_WRITE_NO_RSP },
			{ .uuid = BLE_UUID16_DECLARE(0x2A4E), .access_cb = access_cb, .arg = (void *)A_PROTO,
			  .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE_NO_RSP },
			{ .uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = access_cb, .arg = (void *)A_KB_IN,
			  .val_handle = &s_h_kb, .flags = CHR_F_RD_ENC | BLE_GATT_CHR_F_NOTIFY,
			  .descriptors = (struct ble_gatt_dsc_def[]){
				  { .uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ,
				    .access_cb = access_cb, .arg = (void *)A_REF_KB_IN },
				  { 0 } } },
			{ .uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = access_cb, .arg = (void *)A_KB_OUT,
			  .flags = CHR_F_RD_ENC | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP |
			           BLE_GATT_CHR_F_WRITE_ENC,
			  .descriptors = (struct ble_gatt_dsc_def[]){
				  { .uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ,
				    .access_cb = access_cb, .arg = (void *)A_REF_KB_OUT },
				  { 0 } } },
			{ .uuid = BLE_UUID16_DECLARE(0x2A4D), .access_cb = access_cb, .arg = (void *)A_CC_IN,
			  .val_handle = &s_h_cc, .flags = CHR_F_RD_ENC | BLE_GATT_CHR_F_NOTIFY,
			  .descriptors = (struct ble_gatt_dsc_def[]){
				  { .uuid = BLE_UUID16_DECLARE(0x2908), .att_flags = BLE_ATT_F_READ,
				    .access_cb = access_cb, .arg = (void *)A_REF_CC_IN },
				  { 0 } } },
			{ 0 } },
	},
	{
		.type = BLE_GATT_SVC_TYPE_PRIMARY,
		.uuid = BLE_UUID16_DECLARE(0x180A), /* informação do aparelho */
		.characteristics = (struct ble_gatt_chr_def[]){
			{ .uuid = BLE_UUID16_DECLARE(0x2A29), .access_cb = access_cb, .arg = (void *)A_MANUF,
			  .flags = BLE_GATT_CHR_F_READ },
			{ .uuid = BLE_UUID16_DECLARE(0x2A50), .access_cb = access_cb, .arg = (void *)A_PNP,
			  .flags = BLE_GATT_CHR_F_READ },
			{ 0 } },
	},
	{
		.type = BLE_GATT_SVC_TYPE_PRIMARY,
		.uuid = BLE_UUID16_DECLARE(0x180F), /* bateria */
		.characteristics = (struct ble_gatt_chr_def[]){
			{ .uuid = BLE_UUID16_DECLARE(0x2A19), .access_cb = access_cb, .arg = (void *)A_BATT,
			  .val_handle = &s_h_batt, .flags = BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_NOTIFY },
			{ 0 } },
	},
	{ 0 },
};

static volatile bool s_active, s_connected, s_synced, s_host_running;
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static int s_slot;
static char s_name[32];
static uint8_t s_own_type = BLE_OWN_ADDR_RANDOM;

static int gap_event(struct ble_gap_event *ev, void *arg);

static void adv_start(void)
{
	if (!s_active || !s_synced || s_conn != BLE_HS_CONN_HANDLE_NONE)
		return;
	struct ble_hs_adv_fields f = { 0 };
	static const ble_uuid16_t hid_uuid = BLE_UUID16_INIT(0x1812);
	f.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
	f.appearance = APPEARANCE_KEYBOARD;
	f.appearance_is_present = 1;
	f.uuids16 = (ble_uuid16_t *)&hid_uuid;
	f.num_uuids16 = 1;
	f.uuids16_is_complete = 1;
	f.name = (uint8_t *)s_name;
	f.name_len = strlen(s_name);
	f.name_is_complete = 1;
	struct ble_gap_adv_params ap = { 0 };
	ap.conn_mode = BLE_GAP_CONN_MODE_UND;
	ap.disc_mode = BLE_GAP_DISC_MODE_GEN;
	ap.itvl_min = BLE_GAP_ADV_ITVL_MS(30);
	ap.itvl_max = BLE_GAP_ADV_ITVL_MS(50);
	ble_gap_adv_stop();
	int rc = ble_gap_adv_set_fields(&f);
	if (rc == 0)
		rc = ble_gap_adv_start(s_own_type, NULL, BLE_HS_FOREVER, &ap, gap_event, NULL);
	if (rc)
		ESP_LOGW(TAG, "anúncio não começou: %d", rc);
	else
		ESP_LOGI(TAG, "a anunciar como \"%s\"", s_name);
}

static int gap_event(struct ble_gap_event *ev, void *arg)
{
	(void)arg;
	struct ble_gap_conn_desc d;
	switch (ev->type) {
	case BLE_GAP_EVENT_CONNECT:
		if (ev->connect.status != 0) {
			adv_start();
		} else {
			s_conn = ev->connect.conn_handle;
			ESP_LOGI(TAG, "ligação aberta");
			/* pede logo a cifra: o outro aparelho emparelha (ou usa a ligação guardada) */
			ble_gap_security_initiate(s_conn);
		}
		return 0;
	case BLE_GAP_EVENT_DISCONNECT:
		ESP_LOGI(TAG, "desligado: %d", ev->disconnect.reason);
		s_connected = false;
		s_conn = BLE_HS_CONN_HANDLE_NONE;
		adv_start();
		return 0;
	case BLE_GAP_EVENT_ENC_CHANGE:
		ESP_LOGI(TAG, "cifra: %d", ev->enc_change.status);
		if (ev->enc_change.status == 0)
			s_connected = true;
		return 0;
	case BLE_GAP_EVENT_SUBSCRIBE:
		return 0;
	case BLE_GAP_EVENT_ADV_COMPLETE:
		adv_start();
		return 0;
	case BLE_GAP_EVENT_REPEAT_PAIRING:
		/* o outro aparelho esqueceu a ligação: aceita a nova */
		if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0)
			ble_store_util_delete_peer(&d.peer_id_addr);
		return BLE_GAP_REPEAT_PAIRING_RETRY;
	default:
		return 0;
	}
}

/* endereço aleatório estático, diferente para cada aparelho */
static void on_sync(void)
{
	uint8_t mac[6];
	esp_read_mac(mac, ESP_MAC_BT);
	uint8_t a[6];
	for (int i = 0; i < 6; i++)
		a[i] = mac[5 - i];
	a[0] ^= (uint8_t)(0x11 * (s_slot + 1));
	a[5] |= 0xC0; /* os dois bits de cima a 1: aleatório estático */
	if (ble_hs_id_set_rnd(a) != 0) {
		ESP_LOGW(TAG, "sem endereço próprio: fica o público");
		s_own_type = BLE_OWN_ADDR_PUBLIC;
	} else {
		s_own_type = BLE_OWN_ADDR_RANDOM;
	}
	s_synced = true;
	adv_start();
}

static void on_reset(int reason)
{
	ESP_LOGW(TAG, "o Bluetooth reiniciou: %d", reason);
	s_synced = false;
}

static void host_task(void *p)
{
	(void)p;
	s_host_running = true;
	nimble_port_run(); /* volta quando se chama nimble_port_stop() */
	s_host_running = false;
	nimble_port_freertos_deinit();
}

esp_err_t ble_hid_start(int slot, const char *name)
{
	if (s_active)
		ble_hid_stop();
	s_slot = slot;
	snprintf(s_name, sizeof(s_name), "%s", name);
	s_connected = s_synced = false;
	s_conn = BLE_HS_CONN_HANDLE_NONE;
	memset(s_kb, 0, sizeof(s_kb));
	memset(s_cc, 0, sizeof(s_cc));
	s_proto = 1;

	esp_err_t err = nimble_port_init();
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "NimBLE não arranca: %s", esp_err_to_name(err));
		return err;
	}
	ble_hs_cfg.reset_cb = on_reset;
	ble_hs_cfg.sync_cb = on_sync;
	ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
	ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO; /* sem código: "Just Works" */
	ble_hs_cfg.sm_bonding = 1;
	ble_hs_cfg.sm_mitm = 0;
	ble_hs_cfg.sm_sc = 1;
	/* só a chave de cifra: o nosso endereço é a identidade (um por aparelho) */
	ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC;
	ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ID | BLE_SM_PAIR_KEY_DIST_ENC;

	ble_svc_gap_init();
	ble_svc_gatt_init();
	int rc = ble_gatts_count_cfg(SVCS);
	if (rc == 0)
		rc = ble_gatts_add_svcs(SVCS);
	if (rc != 0) {
		ESP_LOGE(TAG, "serviços GATT: %d", rc);
		nimble_port_deinit();
		return ESP_FAIL;
	}
	ble_svc_gap_device_name_set(s_name);
	ble_svc_gap_device_appearance_set(APPEARANCE_KEYBOARD);
	ble_store_config_init();
	s_active = true;
	nimble_port_freertos_init(host_task);
	return ESP_OK;
}

void ble_hid_stop(void)
{
	if (!s_active)
		return;
	s_active = false; /* daqui em diante não se volta a anunciar */
	/* nimble_port_stop() pára o anúncio, fecha a ligação e faz voltar a tarefa do
	 * Bluetooth; só depois se liberta a memória */
	int rc = nimble_port_stop();
	if (rc != 0)
		ESP_LOGW(TAG, "nimble_port_stop: %d", rc);
	for (int i = 0; i < 100 && s_host_running; i++)
		vTaskDelay(pdMS_TO_TICKS(10));
	nimble_port_deinit();
	s_connected = s_synced = false;
	s_conn = BLE_HS_CONN_HANDLE_NONE;
	ESP_LOGI(TAG, "Bluetooth desligado");
}

bool ble_hid_active(void)
{
	return s_active;
}

bool ble_hid_connected(void)
{
	return s_active && s_connected && s_conn != BLE_HS_CONN_HANDLE_NONE;
}

static bool notify(uint16_t h, const void *d, size_t n)
{
	struct os_mbuf *om = ble_hs_mbuf_from_flat(d, n);
	if (!om)
		return false;
	return ble_gatts_notify_custom(s_conn, h, om) == 0;
}

bool ble_hid_key(uint8_t key, uint8_t mod)
{
	if (!ble_hid_connected())
		return false;
	uint8_t r[8] = { mod, 0, key, 0, 0, 0, 0, 0 };
	memcpy(s_kb, r, sizeof(r));
	if (!notify(s_h_kb, r, sizeof(r)))
		return false;
	vTaskDelay(pdMS_TO_TICKS(20));
	memset(r, 0, sizeof(r));
	memcpy(s_kb, r, sizeof(r));
	notify(s_h_kb, r, sizeof(r));
	vTaskDelay(pdMS_TO_TICKS(10));
	return true;
}

bool ble_hid_consumer(uint16_t usage)
{
	if (!ble_hid_connected())
		return false;
	uint8_t r[2] = { (uint8_t)usage, (uint8_t)(usage >> 8) };
	memcpy(s_cc, r, 2);
	if (!notify(s_h_cc, r, sizeof(r)))
		return false;
	vTaskDelay(pdMS_TO_TICKS(30));
	r[0] = r[1] = 0;
	memcpy(s_cc, r, 2);
	notify(s_h_cc, r, sizeof(r));
	vTaskDelay(pdMS_TO_TICKS(10));
	return true;
}

void ble_hid_forget(void)
{
	if (!s_active)
		return;
	if (s_conn != BLE_HS_CONN_HANDLE_NONE)
		ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
	ble_store_clear();
}
#endif
