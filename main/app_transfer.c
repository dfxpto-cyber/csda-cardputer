/*
 * Partilha por Wi-Fi (dentro da aplicação Ficheiros): partilha o cartão
 * microSD na rede, para enviar documentos e músicas do Mac, do iPhone ou de
 * um computador.
 *
 *  - Num browser: http://<IP> (ou http://csda.local) mostra os ficheiros e
 *    deixa enviar, mudar o nome, mover, copiar e apagar (também em lote).
 *  - O WebDAV (Finder) está desligado (web_only): era lento de mais. Para o
 *    computador, há a pen USB (usbdisk.c).
 *  - O Wi-Fi só está ligado enquanto a partilha está activa.
 *
 * Itens: Iniciar partilha; Escolher outra rede; Redes guardadas.
 * A partilhar: Enter, espaço ou acento grave param; R repete o endereço.
 */
#include "apps.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "board.h"
#include "display.h"
#include "mdns_mini.h"
#include "sdcard.h"
#include "tts.h"
#include "player.h"
#include "ui.h"
#include "webdav.h"
#include "wifi.h"

static const char *TAG = "transfer";

#define HOSTNAME "csda"
/* Pilhas das tarefas. O servidor usa ~3 KB no pior caso (medido com
 * -fstack-usage: handle 1,5 KB + página 0,4 KB + printf); os buffers grandes
 * estão na heap (webdav.c). */
#define WEB_STACK  7168
#define MDNS_STACK 4096

/* ---------------- servidores ---------------- */

static volatile bool s_stop;
static SemaphoreHandle_t s_web_done, s_mdns_done;
static QueueHandle_t s_evq;

typedef struct {
	uint8_t kind;   /* webdav_evt_t */
	char what[64];
} evt_t;

static void on_event(webdav_evt_t e, const char *what, void *ctx)
{
	(void)ctx;
	evt_t ev = { .kind = e };
	/* só o nome do ficheiro (sem a pasta) */
	const char *b = strrchr(what, '/');
	snprintf(ev.what, sizeof(ev.what), "%s", b && e != WD_EVT_CLIENT ? b + 1 : what);
	xQueueSend(s_evq, &ev, 0);
}

static bool card_space(uint64_t *fr, uint64_t *tot)
{
	return esp_vfs_fat_info(SD_MOUNT, tot, fr) == ESP_OK;
}

/* Registo série (idf.py monitor): cada pedido e as respostas do mDNS, para
 * perceber o que o Finder pede quando não monta a pasta. */
static void on_log(const char *line, void *ctx)
{
	(void)ctx;
	ESP_LOGI(TAG, "%s", line);
}

static void mdns_log(const char *line)
{
	ESP_LOGI(TAG, "%s", line);
}

static void web_task(void *arg)
{
	(void)arg;
	webdav_cfg_t c = { .root = SD_MOUNT, .port = 80, .title = "CSDA Cardputer", .stop = &s_stop,
	                   .event = on_event, .space = card_space, .log = on_log,
	                   .web_only = true };
	if (webdav_run(&c) != 0)
		ESP_LOGE(TAG, "não foi possível arrancar o servidor (porta 80 ou memória)");
	/* quanto da pilha nunca foi usado: para afinar WEB_STACK */
	ESP_LOGI(TAG, "pilha do servidor: sobraram %u bytes de %u", (unsigned)uxTaskGetStackHighWaterMark(NULL),
	         WEB_STACK);
	xSemaphoreGive(s_web_done);
	vTaskDelete(NULL);
}

static void mdns_task(void *arg)
{
	(void)arg;
	mdns_mini_log = mdns_log;
	mdns_mini_run(HOSTNAME, wifi_ip_raw(), 5353, &s_stop);
	ESP_LOGI(TAG, "pilha do mDNS: sobraram %u bytes de %u", (unsigned)uxTaskGetStackHighWaterMark(NULL),
	         MDNS_STACK);
	xSemaphoreGive(s_mdns_done);
	vTaskDelete(NULL);
}

/* "192.168.1.50" dito como "192 ponto 168 ponto 1 ponto 50" */
static void ip_spoken(const char *ip, char *out, size_t cap)
{
	size_t n = 0;
	for (const char *p = ip; *p && n + 8 < cap; p++) {
		if (*p == '.') n += snprintf(out + n, cap - n, " ponto ");
		else out[n++] = *p;
	}
	out[n] = 0;
}

static void say_address(bool interrupt)
{
	char ip[64];
	ip_spoken(wifi_ip(), ip, sizeof(ip));
	tts_sayf(interrupt,
	         "Endereço: %s. Num browser, escreva esse endereço: dá para enviar, apagar, mudar o nome e mover "
	         "ficheiros, um a um ou vários de uma vez. Em algumas redes também funciona o nome c, s, d, a, ponto local.",
	         ip);
}

static void share_screen(const char *ssid)
{
	ui_clear();
	display_text(0, UI_TOP + 2, 240, "PARTILHA ACTIVA", COL_HI_BG, COL_BG, 2);
	char l[64];
	snprintf(l, sizeof(l), "http://%s", wifi_ip());
	display_text(0, UI_TOP + 38, 240, l, COL_FG, COL_BG, display_get_scale());
	display_text(0, UI_TOP + 72, 240, "ou http://csda.local", COL_FG, COL_BG, 1);
	snprintf(l, sizeof(l), "Rede: %s", ssid);
	display_text(0, UI_TOP + 90, 240, l, COL_DIM, COL_BG, 1);
	display_text(0, UI_TOP + 106, 240, "Enter: parar  R: endereço", COL_DIM, COL_BG, 1);
}

/* Partilha até o utilizador parar. Wi-Fi já ligado. */
static void share(const char *ssid)
{
	if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
		ui_message("Cartão microSD não encontrado: não há nada para partilhar.", true);
		return;
	}
	if (!s_web_done) {
		s_web_done = xSemaphoreCreateBinary();
		s_mdns_done = xSemaphoreCreateBinary();
		s_evq = xQueueCreate(8, sizeof(evt_t));
	}
	xQueueReset(s_evq);
	s_stop = false;
	if (xTaskCreatePinnedToCore(web_task, "webdav", WEB_STACK, NULL, 5, NULL, 0) != pdPASS) {
		ui_message("Memória insuficiente para a partilha.", true);
		return;
	}
	if (xTaskCreatePinnedToCore(mdns_task, "mdns", MDNS_STACK, NULL, 4, NULL, 0) != pdPASS)
		xSemaphoreGive(s_mdns_done); /* sem csda.local, mas o endereço IP funciona */
	ESP_LOGI(TAG, "partilha activa; heap livre %u, maior bloco %u",
	         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
	         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

	ui_set_title("Partilha por Wi-Fi");
	share_screen(ssid);
	tts_sayf(true, "Partilha activa na rede %s.", ssid);
	say_address(false);
	tts_say("Enter para parar.", false);
	char ipw[64];
	ip_spoken(wifi_ip(), ipw, sizeof(ipw));
	ui_set_where("Partilha activa na rede %s, endereço c s d a ponto local, ou %s. Enter para parar.", ssid, ipw);

	int got = 0, deleted = 0;
	char last[64] = "";
	TickType_t since = 0;
	for (;;) {
		evt_t ev;
		while (xQueueReceive(s_evq, &ev, 0)) {
			if (ev.kind == WD_EVT_RECEIVED) {
				got++;
				snprintf(last, sizeof(last), "%s", ev.what);
				if (!since) since = xTaskGetTickCount();
			} else if (ev.kind == WD_EVT_DELETED) {
				deleted++;
				if (!since) since = xTaskGetTickCount();
			} else {
				char w[64];
				ip_spoken(ev.what, w, sizeof(w));
				tts_sayf(false, "Ligou-se um aparelho, %s.", w);
			}
		}
		/* juntar os avisos: uma cópia de muitas músicas não enche a fila da voz */
		if (since && xTaskGetTickCount() - since > pdMS_TO_TICKS(3000)) {
			if (got == 1)
				tts_sayf(false, "Recebido %s.", last);
			else if (got > 1)
				tts_sayf(false, "Recebidos %d ficheiros, o último %s.", got, last);
			if (deleted)
				tts_sayf(false, "%d %s.", deleted, deleted == 1 ? "apagado" : "apagados");
			got = deleted = 0;
			since = 0;
		}
		key_event_t k;
		if (!ui_get_key(&k, pdMS_TO_TICKS(200)))
			continue;
		ui_result_t g = ui_key(&k, "Partilha activa. R: repetir o endereço. Enter, espaço ou acento grave: parar.", true);
		if (g == UI_HOME)
			break;
		if (g == UI_REDRAW)
			share_screen(ssid);
		if (g != UI_NONE)
			continue;
		if (k.base == 'r')
			say_address(true);
		else if (k.base == KEY_ENTER || k.base == ' ' || k.base == '`' || k.base == KEY_BACKSPACE)
			break;
	}
	s_stop = true;
	xSemaphoreTake(s_web_done, pdMS_TO_TICKS(5000));
	xSemaphoreTake(s_mdns_done, pdMS_TO_TICKS(2000));
}

/* ---------------- escolher a rede ---------------- */

static wifi_net_t *s_nets;
static int s_nnets;

static void net_label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	if (i < s_nnets)
		snprintf(b, cap, "%s, %s%s", s_nets[i].ssid, wifi_signal_word(s_nets[i].rssi),
		         s_nets[i].open ? ", sem senha" : "");
	else
		snprintf(b, cap, "Outra rede, escrever o nome");
}

/* Liga-se, pedindo a senha se for preciso. ssid_out fica com a rede. */
static bool connect_with_pass(const char *ssid, bool open, char *ssid_out)
{
	char pass[65] = "";
	bool had = wifi_saved_pass(ssid, pass, sizeof(pass));
	for (int tries = 0; tries < 3; tries++) {
		if (!open && (!had || tries > 0)) {
			if (!ui_edit_line("Senha da rede", pass, sizeof(pass),
			                  "Escreva a senha da rede Wi-Fi. Cada carácter é dito em voz alta."))
				return false;
		}
		ui_set_title("Partilha por Wi-Fi");
		char m[96];
		snprintf(m, sizeof(m), "A ligar a %.32s...", ssid);
		ui_message(m, true);
		esp_err_t e = wifi_connect(ssid, pass, 20000);
		if (e == ESP_OK) {
			wifi_saved_add(ssid, pass);
			snprintf(ssid_out, 33, "%.32s", ssid);
			return true;
		}
		if (e == ESP_ERR_INVALID_ARG && !open) {
			ui_message("Senha errada. Escreva-a outra vez.", true);
			vTaskDelay(pdMS_TO_TICKS(1500));
			continue;
		}
		ui_message(e == ESP_ERR_TIMEOUT ? "A rede não respondeu." : "Não foi possível ligar a esta rede.", true);
		return false;
	}
	return false;
}

static bool choose_network(char *ssid_out)
{
	ui_set_title("Partilha por Wi-Fi");
	ui_message("A procurar redes Wi-Fi...", true);
	if (!s_nets)
		s_nets = calloc(WIFI_SCAN_MAX, sizeof(wifi_net_t));
	if (!s_nets)
		return false;
	s_nnets = wifi_scan(s_nets, WIFI_SCAN_MAX);
	ui_list_t l = {
		.title = "Redes Wi-Fi", .count = s_nnets + 1, .label = net_label, .say_title = true,
		.count_one = "rede", .count_many = "redes",
		.help = "Redes Wi-Fi encontradas, da mais forte para a mais fraca. Enter: ligar. "
		        "O último item deixa escrever o nome de uma rede escondida. Acento grave: voltar.",
	};
	int sel = ui_list_run(&l, 0);
	if (sel < 0)
		return false;
	if (sel < s_nnets)
		return connect_with_pass(s_nets[sel].ssid, s_nets[sel].open, ssid_out);
	char name[33] = "";
	if (!ui_edit_line("Nome da rede", name, sizeof(name), NULL) || !name[0])
		return false;
	return connect_with_pass(name, false, ssid_out);
}

/* Liga a uma rede guardada que esteja ao alcance. */
static bool connect_saved(char *ssid_out)
{
	char saved[WIFI_SAVED_MAX][33];
	int ns = wifi_saved_list(saved, WIFI_SAVED_MAX);
	if (!ns)
		return false;
	ui_message("A procurar redes guardadas...", true);
	if (!s_nets)
		s_nets = calloc(WIFI_SCAN_MAX, sizeof(wifi_net_t));
	if (!s_nets)
		return false;
	s_nnets = wifi_scan(s_nets, WIFI_SCAN_MAX);
	for (int i = 0; i < ns; i++)
		for (int j = 0; j < s_nnets; j++)
			if (!strcmp(saved[i], s_nets[j].ssid)) {
				char pass[65] = "", m[96];
				wifi_saved_pass(saved[i], pass, sizeof(pass));
				snprintf(m, sizeof(m), "A ligar a %.32s...", saved[i]);
				ui_message(m, true);
				if (wifi_connect(saved[i], pass, 20000) == ESP_OK) {
					snprintf(ssid_out, 33, "%.32s", saved[i]);
					return true;
				}
			}
	return false;
}

/* ---------------- menu ---------------- */

enum { IT_START, IT_OTHER, IT_SAVED, IT_N };

static void item_label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	char saved[WIFI_SAVED_MAX][33];
	int n = wifi_saved_list(saved, WIFI_SAVED_MAX);
	switch (i) {
	case IT_START:
		if (n) snprintf(b, cap, "Iniciar partilha, rede %.32s", saved[0]);
		else snprintf(b, cap, "Iniciar partilha");
		break;
	case IT_OTHER: snprintf(b, cap, "Escolher outra rede"); break;
	case IT_SAVED: snprintf(b, cap, "Redes guardadas: %d", n); break;
	}
}

static char s_saved_names[WIFI_SAVED_MAX][33];
static int s_nsaved;

static void saved_label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	snprintf(b, cap, "%.32s", s_saved_names[i]);
}

static void manage_saved(void)
{
	for (;;) {
		s_nsaved = wifi_saved_list(s_saved_names, WIFI_SAVED_MAX);
		if (!s_nsaved) {
			ui_message("Não há redes guardadas.", true);
			return;
		}
		ui_list_t l = {
			.title = "Redes guardadas", .count = s_nsaved, .label = saved_label, .say_title = true,
			.help = "Redes guardadas, a usada mais recentemente primeiro. Enter: esquecer a rede. "
			        "Acento grave: voltar.",
		};
		int sel = ui_list_run(&l, 0);
		if (sel < 0)
			return;
		char q[80];
		snprintf(q, sizeof(q), "Esquecer a rede %.32s?", s_saved_names[sel]);
		if (ui_confirm(q)) {
			wifi_saved_forget(s_saved_names[sel]);
			tts_say("Rede esquecida.", true);
		}
		if (ui_take_home_request())
			return;
	}
}

static list_key_t menu_key(ui_list_t *l, int sel, const key_event_t *k)
{
	(void)l;
	if (k->mods & (MOD_OPT | MOD_CTRL | MOD_ALT))
		return LIST_IGNORED;
	if (k->base != KEY_ENTER && k->base != '/')
		return LIST_IGNORED;
	if (sel == IT_SAVED) {
		manage_saved();
		return LIST_REDRAW;
	}
	/* iniciar: ligar o Wi-Fi (a música pára: a memória faz falta) */
	if (player_state() != PL_STOPPED) {
		player_stop();
		tts_say("Música parada.", true);
	}
	ui_set_title("Partilha por Wi-Fi");
	ui_message("A ligar o Wi-Fi...", true);
	esp_err_t e = wifi_on();
	if (e != ESP_OK) {
		ui_message(e == ESP_ERR_NO_MEM ? "Memória insuficiente para o Wi-Fi." : "Não foi possível ligar o Wi-Fi.", true);
		return LIST_HANDLED;
	}
	char ssid[33] = "";
	bool ok = sel == IT_START ? connect_saved(ssid) : false;
	if (!ok && !ui_take_home_request()) {
		if (sel == IT_START && wifi_saved_list(s_saved_names, 1))
			tts_say("Nenhuma rede guardada ao alcance. Escolha uma rede.", false);
		ok = choose_network(ssid);
	}
	if (ok)
		share(ssid);
	wifi_off();
	free(s_nets);
	s_nets = NULL;
	if (ok)
		tts_say("Partilha terminada. Wi-Fi desligado.", false);
	return LIST_REDRAW;
}

void wifi_share_menu(void)
{
	ui_list_t l = {
		.title = "Partilha por Wi-Fi", .count = IT_N, .label = item_label, .on_key = menu_key, .say_title = true,
		.help = "Partilha por Wi-Fi. Iniciar partilha liga o Wi-Fi e partilha o cartão microSD na rede: "
		        "num browser, no endereço que o aparelho diz, pode enviar, apagar, mudar o nome e mover ficheiros; "
		        "para ligar ao computador como uma pasta, use antes a pen USB, nos Ficheiros. "
		        "Escolher outra rede mostra as redes ao alcance. Redes guardadas deixa esquecer redes. "
		        "Acento grave: voltar.",
	};
	ui_list_run(&l, 0);
	wifi_off();
}
