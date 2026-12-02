/*
 * Pen USB: o cartão microSD aparece no computador como uma pen (classe USB
 * Mass Storage, TinyUSB). Substitui o Finder por WebDAV, que era lento de
 * mais.
 *
 * O cartão não pode ser usado por duas partes ao mesmo tempo: o sistema de
 * ficheiros do aparelho é desmontado (o cartão fica inicializado) e o
 * computador passa a ser o dono dos sectores. A porta USB-C passa da
 * consola série (USB-Serial-JTAG) para o periférico USB OTG; para voltar
 * atrás, o mais seguro é reiniciar. Por isso, ao sair, o aparelho reinicia.
 *
 * 0.15.1: no Mac, o disco aparecia mas ficava vazio (o Finder e o Terminal
 * à espera). Antes de entregar o cartão, gravam-se os ficheiros que dizem
 * ao macOS para não o indexar; a tarefa da USB tem mais pilha e o buffer é
 * maior; e o ecrã mostra o que o computador já leu e escreveu (R diz), para
 * se saber se o computador está a trabalhar ou se a ligação parou.
 */
#include "usbdisk.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "board.h"
#include "player.h"
#include "sdcard.h"
#include "tts.h"
#include "ui.h"

static const char *TAG = "pen";

#ifdef CSDA_QEMU
void usb_disk_run(void)
{
	ui_message("A ligação como pen USB não existe no emulador.", true);
	vTaskDelay(pdMS_TO_TICKS(1500));
}
#else
#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tinyusb_msc.h"
#include "tusb.h"

static const char *HELP =
	"Pen USB. O cartão está disponível no computador. Para terminar, ejecte o cartão no computador, "
	"e depois carregue no acento grave: o aparelho reinicia. R: diz o estado e quanto o computador já "
	"leu e escreveu. Se o computador não mostrar os ficheiros, carregue em R algumas vezes: se as "
	"leituras forem aumentando, o computador está a trabalhar e é só esperar; se pararem, a ligação parou.";

/* Contadores, actualizados na tarefa da USB (csda_msc_*), lidos aqui. */
static struct {
	volatile uint32_t reads, rsect, writes, wsect, errors, unknown;
	volatile uint32_t max_us, last_lba;
	volatile int32_t last_err;
	volatile int64_t last_t;
	volatile bool ejected, err_write;
	volatile uint32_t werrors;
} s_st;

/* Chamadas por components/esp_tinyusb (storage_sdmmc.c e tinyusb_msc.c). */
void csda_msc_stat(bool write, uint32_t lba, uint32_t count, esp_err_t err, uint32_t us)
{
	if (write) {
		s_st.writes++;
		s_st.wsect += count;
	} else {
		s_st.reads++;
		s_st.rsect += count;
	}
	if (err != ESP_OK) {
		s_st.errors++;
		if (write)
			s_st.werrors++;
		s_st.err_write = write;
		s_st.last_err = err;
		s_st.last_lba = lba;
	}
	if (us > s_st.max_us)
		s_st.max_us = us;
	s_st.last_t = esp_timer_get_time();
}

void csda_msc_unknown(uint8_t cmd)
{
	(void)cmd;
	s_st.unknown++;
}

void csda_msc_eject(void)
{
	s_st.ejected = true;
}

/* Quantidade em KB ou MB (sectores de 512 bytes). */
static void amount(char *o, size_t cap, uint32_t sectors)
{
	uint32_t kb = sectors / 2;
	if (kb < 2048)
		snprintf(o, cap, "%u KB", (unsigned)kb);
	else
		snprintf(o, cap, "%u MB", (unsigned)(kb / 1024));
}

static void stats_text(char *t, size_t cap)
{
	char r[24], w[24];
	amount(r, sizeof(r), s_st.rsect);
	amount(w, sizeof(w), s_st.wsect);
	size_t n = (size_t)snprintf(t, cap, "Leu %s em %u pedidos, e escreveu %s em %u pedidos", r,
	                            (unsigned)s_st.reads, w, (unsigned)s_st.writes);
	if (n < cap) {
		if (s_st.errors)
			n += (size_t)snprintf(t + n, cap - n,
			                      ", com %u erros do cartão, %u deles a escrever (o último %s: %s, no sector %u)",
			                      (unsigned)s_st.errors, (unsigned)s_st.werrors,
			                      s_st.err_write ? "a escrever" : "a ler", esp_err_to_name(s_st.last_err),
			                      (unsigned)s_st.last_lba);
		else
			n += (size_t)snprintf(t + n, cap - n, ", sem erros");
	}
	if (n < cap && s_st.last_t) {
		unsigned ago = (unsigned)((esp_timer_get_time() - s_st.last_t) / 1000000);
		if (ago < 2)
			n += (size_t)snprintf(t + n, cap - n, ". Está a trabalhar agora.");
		else
			n += (size_t)snprintf(t + n, cap - n, ". O último pedido foi há %u segundos.", ago);
	}
	if (n < cap && s_st.unknown)
		n += (size_t)snprintf(t + n, cap - n, " Pedidos que o aparelho não conhece: %u.", (unsigned)s_st.unknown);
	if (n < cap && s_st.max_us > 500000)
		snprintf(t + n, cap - n, " O pedido mais lento demorou %u milissegundos.",
		         (unsigned)(s_st.max_us / 1000));
}

static void say_state(bool connected, bool full)
{
	char t[420];
	const char *base =
		s_st.ejected ? "O computador ejectou o cartão. Pode desligar o cabo e carregar no acento grave, para reiniciar."
		: connected  ? "Ligado ao computador. O cartão aparece como um disco, com o nome que tiver."
		             : "À espera do computador. Ligue o cabo USB-C a um computador.";
	size_t n = (size_t)snprintf(t, sizeof(t), "%s", base);
	if (full && n + 2 < sizeof(t)) {
		if (s_st.reads || s_st.writes) {
			t[n++] = ' ';
			stats_text(t + n, sizeof(t) - n);
		} else if (connected) {
			snprintf(t + n, sizeof(t) - n, " O computador ainda não leu nada.");
		}
	}
	ui_message(t, true);
}

/* Os números no fundo do ecrã, sem falar, para quem vê acompanhar. */
static void draw_stats(void)
{
	char a[24], b[24], l[80];
	amount(a, sizeof(a), s_st.rsect);
	amount(b, sizeof(b), s_st.wsect);
	snprintf(l, sizeof(l), "Lido %s  Escrito %s  Erros %u", a, b, (unsigned)s_st.errors);
	ui_row(ui_rows() - 1, l, false);
}

/* Antes de o computador ficar com o cartão: diz ao macOS que não o indexe
 * (o Spotlight lê o cartão inteiro pela ligação lenta do cartão, e o Finder
 * fica atrás dele, à espera) nem guarde o registo de alterações. */
static void prepare_card(void)
{
	FILE *f = fopen(SD_MOUNT "/.metadata_never_index", "a");
	if (f)
		fclose(f);
	mkdir(SD_MOUNT "/.fseventsd", 0777);
	f = fopen(SD_MOUNT "/.fseventsd/no_log", "a");
	if (f)
		fclose(f);
}

static void msc_cb(tinyusb_msc_storage_handle_t h, tinyusb_msc_event_t *e, void *arg)
{
	(void)h;
	(void)arg;
	(void)e;
}

void usb_disk_run(void)
{
	if (!ui_confirm("Ligar ao computador como pen USB? Enquanto estiver ligado, o aparelho não usa o cartão, "
	                "e no fim reinicia."))
		return;
	if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
		ui_message("Não há cartão.", true);
		vTaskDelay(pdMS_TO_TICKS(1500));
		return;
	}
	player_stop();
	vTaskDelay(pdMS_TO_TICKS(200)); /* o leitor fecha o ficheiro que tinha aberto */
	prepare_card();
	sdmmc_card_t *card = sdcard_release();
	if (!card) {
		ui_message("Não foi possível libertar o cartão.", true);
		vTaskDelay(pdMS_TO_TICKS(1500));
		return;
	}
	ESP_LOGI(TAG, "a passar a USB para pen; a consola série deixa de funcionar até reiniciar");
	vTaskDelay(pdMS_TO_TICKS(100));
	memset((void *)&s_st, 0, sizeof(s_st));

	tinyusb_msc_driver_config_t dc = {
		.user_flags.auto_mount_off = 1,
		.callback = msc_cb,
	};
	esp_err_t err = tinyusb_msc_install_driver(&dc);
	tinyusb_msc_storage_config_t sc = {
		.medium.card = card,
		.mount_point = TINYUSB_MSC_STORAGE_MOUNT_USB,
	};
	if (err == ESP_OK)
		err = tinyusb_msc_new_storage_sdmmc(&sc, NULL);
	tinyusb_config_t tc = TINYUSB_DEFAULT_CONFIG();
	tc.task.size = 8192; /* a leitura e a escrita do cartão correm nesta tarefa */
	if (err == ESP_OK)
		err = tinyusb_driver_install(&tc);
	if (err != ESP_OK) {
		ui_message("Não foi possível ligar a USB. O aparelho vai reiniciar.", true);
		vTaskDelay(pdMS_TO_TICKS(3000));
		esp_restart();
	}

	ui_set_title("Pen USB");
	bool was = tud_mounted(), ej = false;
	uint32_t errs = 0;
	say_state(was, false);
	for (;;) {
		key_event_t k;
		bool now = tud_mounted();
		if (now != was || s_st.ejected != ej) {
			was = now;
			ej = s_st.ejected;
			say_state(now, false);
		}
		if (s_st.errors && !errs)
			ui_message("Atenção: o cartão deu erros. Carregue em R para saber mais.", true);
		errs = s_st.errors;
		draw_stats();
		if (!ui_get_key(&k, pdMS_TO_TICKS(1000)))
			continue;
		if (k.base == 'r' && !(k.mods & (MOD_CTRL | MOD_OPT | MOD_ALT))) {
			say_state(now, true);
			continue;
		}
		bool leave = k.base == '`' || k.code == KEY_BACKSPACE;
		if (!leave) {
			ui_result_t g = ui_key(&k, HELP, false);
			if (g == UI_HOME)
				leave = true;
			else if (g == UI_REDRAW)
				say_state(now, false);
		}
		if (!leave)
			continue;
		if (now && !s_st.ejected &&
		    !ui_confirm("Já ejectou o cartão no computador? Desligar sem ejectar pode estragar os ficheiros "
		                "que estavam a ser copiados."))
			continue;
		ui_message("A reiniciar.", true);
		for (int i = 0; i < 30 && !tts_idle(); i++)
			vTaskDelay(pdMS_TO_TICKS(100));
		esp_restart();
	}
}
#endif
