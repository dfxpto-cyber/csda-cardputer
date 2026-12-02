/*
 * Comando (tecla 6): comando de televisões por infravermelhos, e de boxes
 * Android, Apple TV e smartphones por Bluetooth (como teclado, com escrita
 * normal ou em braille). Perfis de infravermelhos também no cartão, pasta
 * comandos (ver remote.h).
 */
#include "app_remote.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "ble_hid.h"
#include "board.h"
#include "braille.h"
#include "ir_tx.h"
#include "player.h"
#include "remote.h"
#include "sdcard.h"
#include "tts.h"
#include "ui.h"
#ifdef CSDA_BEACONS
void app_beacons(void); /* compilação privada (privado/beacons) */
#endif

static const char *TAG = "comando";

#define MAX_CARD 12
#define DIR_REMOTES SD_MOUNT "/comandos"

typedef struct {
	remote_profile_t p;
	char err[100]; /* perfil do cartão com erro */
} entry_t;

static entry_t *s_list;
static int s_n;

static const char *HELP_LIST =
	"Comando. Escolha o aparelho e carregue em Enter. Se não souber que códigos usa a televisão, escolha "
	"Procurar a marca da televisão, no princípio da lista. Os comandos de infravermelhos apontam-se à televisão; "
	"os de Bluetooth emparelham-se uma vez, nas definições de Bluetooth do outro aparelho. Comandos novos de "
	"infravermelhos: ficheiros na pasta comandos do cartão. Acento grave: volta.";

static const char *HELP_KEYS =
	"Teclas do comando: ponto e vírgula, ponto, vírgula e barra: cima, baixo, esquerda e direita. Enter: OK. "
	"Apagar: voltar. Espaço: reproduzir ou pausa. Parênteses rectos: volume menos e mais. Menos e igual: canal "
	"menos e mais. Números: canais. P: ligar ou desligar. S: silêncio. H: início. M: menu. F: entrada. "
	"X: parar. I: informação. G: guia. E: sair. R: diz o estado. Acento grave: sai do comando.";

static const char *HELP_BT =
	" Bluetooth: Control E passa a escrever no outro aparelho, e volta ao comando. A escrever, Control B troca "
	"entre o teclado normal e o braille (pontos 1, 2 e 3 nas teclas menos, parêntese recto esquerdo e ponto e "
	"vírgula; 4, 5 e 6 no igual, parêntese recto direito e apóstrofo; o espaço aceita a célula). Fn apagar: "
	"esquece os aparelhos emparelhados.";

static int by_name(const void *a, const void *b)
{
	return strcasecmp(((const entry_t *)a)->p.name, ((const entry_t *)b)->p.name);
}

static void load_card(void)
{
	free(s_list);
	s_list = NULL;
	s_n = 0;
	int nb = remote_builtin_count();
	s_list = calloc(MAX_CARD + nb, sizeof(entry_t));
	if (!s_list)
		return;
	if (sdcard_mounted() || sdcard_mount() == ESP_OK) {
		DIR *d = opendir(DIR_REMOTES);
		struct dirent *e;
		while (d && (e = readdir(d)) && s_n < MAX_CARD) {
			size_t L = strlen(e->d_name);
			if (e->d_name[0] == '.' || L < 5 || strcasecmp(e->d_name + L - 4, ".txt"))
				continue;
			char path[300];
			snprintf(path, sizeof(path), DIR_REMOTES "/%s", e->d_name);
			FILE *f = fopen(path, "r");
			if (!f)
				continue;
			char *buf = malloc(4096);
			size_t n = buf ? fread(buf, 1, 4095, f) : 0;
			fclose(f);
			if (!buf)
				continue;
			buf[n] = 0;
			entry_t *en = &s_list[s_n++];
			if (!remote_parse(buf, &en->p, en->err, sizeof(en->err)))
				snprintf(en->p.name, sizeof(en->p.name), "%.*s", (int)(L - 4), e->d_name);
			free(buf);
		}
		if (d)
			closedir(d);
	}
	qsort(s_list, s_n, sizeof(entry_t), by_name); /* os do cartão, por ordem alfabética */
	for (int i = 0; i < nb; i++)
		remote_builtin(i, &s_list[s_n++].p);
}

#ifdef CSDA_BEACONS
#define N_EXTRA 1 /* Beacons, uso privado */
#else
#define N_EXTRA 0
#endif

/* a lista: 0 procurar a marca, 1..s_n os comandos, depois os Beacons */
#define FIRST 1

static void label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	if (i == 0) {
		snprintf(b, cap, "Procurar a marca da televisão");
		return;
	}
	i -= FIRST;
	if (i >= s_n) {
		snprintf(b, cap, "Beacons, uso privado");
		return;
	}
	const entry_t *e = &s_list[i];
	snprintf(b, cap, "%s%s", e->p.name, e->err[0] ? ", com erro" : "");
}

/* ---------------- ecrã do comando ---------------- */

typedef enum { M_COMMAND, M_WRITE } mode_t_;

static const char *BT_NAMES[] = { "CSDA Comando", "CSDA Apple TV", "CSDA Teclado" };

static void draw(const remote_profile_t *p, bool bt, mode_t_ m, bool braille, const char *last)
{
	ui_clear();
	ui_row(0, p->name, false);
	char l[64];
	if (bt)
		snprintf(l, sizeof(l), "%s", ble_hid_connected() ? "Ligado" : "A espera de ligar");
	else
		snprintf(l, sizeof(l), "Infravermelhos: aponte");
	ui_row(1, l, false);
	if (bt)
		ui_row(2, m == M_COMMAND ? "Modo: comando" : braille ? "Modo: escrita braille" : "Modo: escrita", false);
	if (last && *last)
		ui_row(3, last, false);
}

static void say_state(const remote_profile_t *p, bool bt, mode_t_ m, bool braille)
{
	char t[300];
	if (!bt) {
		snprintf(t, sizeof(t), "%s. Protocolo %s, endereço %u. Aponte o topo do Cardputer para a televisão.",
		         p->name, remote_proto_name(p->proto), p->address);
	} else if (ble_hid_connected()) {
		snprintf(t, sizeof(t), "%s. Ligado. %s", p->name,
		         m == M_COMMAND ? "Modo comando." : braille ? "Modo escrita, em braille." : "Modo escrita.");
	} else {
		int slot = p->kind == RK_BOX ? 0 : p->kind == RK_APPLETV ? 1 : 2;
		snprintf(t, sizeof(t),
		         "%s. À espera de ligar. Se for a primeira vez, no outro aparelho abra as definições de "
		         "Bluetooth e emparelhe com %s.",
		         p->name, BT_NAMES[slot]);
	}
	ui_message(t, true);
}

/* Manda um texto (UTF-8) como teclas; diz o que não deu. */
static void send_text(const char *s)
{
	for (; *s; s++) {
		uint8_t key, mod;
		if ((unsigned char)*s >= 0x80 || !remote_ascii_key(*s, &key, &mod)) {
			ui_bump();
			tts_say("Este carácter não se pode enviar.", true);
			return;
		}
		if (!ble_hid_key(key, mod)) {
			ui_bump();
			tts_say("Não está ligado.", true);
			return;
		}
	}
}

static void do_action(const remote_profile_t *p, bool bt, remote_action_t a, char *last, size_t cap)
{
	const char *name = remote_action_name(a);
	snprintf(last, cap, "%s", name);
	if (!bt) {
		if (p->code[a] == REMOTE_NO_CODE) {
			ui_bump();
			tts_sayf(true, "%s: este comando não tem essa tecla.", name);
			return;
		}
		tts_say(name, true);
		if (!ir_tx_send(p->proto, p->address, (uint8_t)p->code[a]))
			tts_say("O emissor de infravermelhos falhou.", true);
		return;
	}
	uint16_t usage;
	bool consumer;
	if (!remote_hid_usage(p->kind, a, &usage, &consumer)) {
		ui_bump();
		tts_sayf(true, "%s: este aparelho não tem essa tecla.", name);
		return;
	}
	tts_say(name, true);
	bool ok = consumer ? ble_hid_consumer(usage) : ble_hid_key((uint8_t)usage, 0);
	if (!ok)
		tts_say("Não está ligado.", true);
}

static void run_remote(const remote_profile_t *p)
{
	bool bt = p->kind != RK_IR;
	char help[1200];
	snprintf(help, sizeof(help), "%s%s", HELP_KEYS, bt ? HELP_BT : "");
	ui_set_title("Comando");
	if (bt) {
		/* o Bluetooth precisa da memória: a música pára */
		player_stop();
		int slot = p->kind == RK_BOX ? 0 : p->kind == RK_APPLETV ? 1 : 2;
		ESP_LOGI(TAG, "antes do Bluetooth: heap livre %u, maior bloco %u",
		         (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
		         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
		ui_message("A ligar o Bluetooth.", true);
		if (ble_hid_start(slot, BT_NAMES[slot]) != ESP_OK) {
			ui_message("Não foi possível ligar o Bluetooth.", true);
			vTaskDelay(pdMS_TO_TICKS(2000));
			return;
		}
	}
	mode_t_ mode = M_COMMAND;
	static bool braille;
	braille_t br;
	braille_reset(&br);
	char last[48] = "";
	bool was = false;
	draw(p, bt, mode, braille, last);
	say_state(p, bt, mode, braille);
	for (;;) {
		if (bt && ble_hid_connected() != was) {
			was = ble_hid_connected();
			tts_say(was ? "Ligado." : "Desligado.", true);
			draw(p, bt, mode, braille, last);
		}
		key_event_t k;
		if (!ui_get_key(&k, pdMS_TO_TICKS(300)))
			continue;
		bool ctrl = k.mods & MOD_CTRL, fn = k.mods & MOD_FN, alt = k.mods & MOD_ALT;
		if (k.mods & MOD_OPT || k.code == KEY_TAB) {
			ui_result_t g = ui_key(&k, help, false);
			if (g == UI_HOME)
				break;
			if (g == UI_REDRAW)
				draw(p, bt, mode, braille, last);
			continue;
		}
		if (k.base == '`' && !ctrl && !alt)
			break;
		if (bt && ctrl && k.base == 'e') {
			mode = mode == M_COMMAND ? M_WRITE : M_COMMAND;
			braille_reset(&br);
			tts_say(mode == M_WRITE ? (braille ? "Escrita em braille." : "Escrita.") : "Comando.", true);
			draw(p, bt, mode, braille, last);
			continue;
		}
		if (bt && ctrl && k.base == 'b') {
			braille = !braille;
			braille_reset(&br);
			tts_say(braille ? "Braille." : "Teclado normal.", true);
			draw(p, bt, mode, braille, last);
			continue;
		}
		if (bt && k.code == KEY_DEL) {
			if (ui_confirm("Esquecer todos os aparelhos emparelhados com o Cardputer?")) {
				ble_hid_forget();
				tts_say("Esquecidos. Emparelhe outra vez no outro aparelho.", true);
			}
			draw(p, bt, mode, braille, last);
			continue;
		}
		if (k.base == 'r' && !ctrl && !alt && !fn && mode == M_COMMAND) {
			say_state(p, bt, mode, braille);
			continue;
		}
		if (ctrl || alt)
			continue;

		if (mode == M_WRITE) {
			/* setas com Fn, como no editor */
			if (k.code == KEY_UP || k.code == KEY_DOWN || k.code == KEY_LEFT || k.code == KEY_RIGHT) {
				do_action(p, bt, remote_key_action(k.code, k.base), last, sizeof(last));
				continue;
			}
			if (braille) {
				int d = braille_key_dot((char)k.base);
				if (d && !fn) {
					bool on = braille_toggle(&br, d);
					tts_sayf(true, on ? "%d" : "%d retirado", d);
					continue;
				}
				if (k.code == KEY_BACKSPACE && br.dots) {
					br.dots = 0;
					tts_say("célula apagada", true);
					continue;
				}
				if (k.base == '\\') {
					send_text("\t");
					tts_say("tabulação", true);
					continue;
				}
				if (k.code == ' ') {
					char out[8];
					if (!br.dots) {
						braille_space(&br);
						send_text(" ");
						tts_say("espaço", true);
						continue;
					}
					uint8_t dots = br.dots;
					switch (braille_commit(&br, out)) {
					case BR_TEXT:
						send_text(out);
						tts_say(out, true);
						break;
					case BR_NUMBER: tts_say("sinal de número", true); break;
					case BR_CAP: tts_say("maiúscula", true); break;
					case BR_CAPS_WORD: tts_say("palavra em maiúsculas", true); break;
					case BR_LETTERS: tts_say("sinal de letras", true); break;
					default: {
						char t[40];
						braille_dots_text(dots, t, sizeof(t));
						ui_bump();
						tts_sayf(true, "%s: célula desconhecida.", t);
					}
					}
					continue;
				}
			}
			if (k.code == KEY_ENTER) {
				send_text("\n");
				tts_say("enter", true);
			} else if (k.code == KEY_BACKSPACE) {
				send_text("\b");
				tts_say("apagar", true);
			} else if (k.code >= 32 && k.code < 127) {
				char s[2] = { (char)k.code, 0 };
				send_text(s);
				tts_say(k.code == ' ' ? "espaço" : s, true);
			}
			continue;
		}

		remote_action_t a = remote_key_action(k.code, k.base);
		if (a == RA_NONE) {
			ui_bump();
			continue;
		}
		do_action(p, bt, a, last, sizeof(last));
		draw(p, bt, mode, braille, last);
	}
	if (bt)
		ble_hid_stop();
	else
		ir_tx_end();
}


/* ---------------- procurar a marca ---------------- */

static const char *HELP_SCAN =
	"Procurar a marca da televisão. Ligue a televisão e aponte-lhe o topo do Cardputer, a um ou dois metros. "
	"Cada vez que carrega em P, o Cardputer manda o código de desligar de uma marca e diz qual. Quando a "
	"televisão desligar, carregue em Enter: abre o comando dessa marca. Ponto e vírgula volta à marca "
	"anterior, para repetir. Acento grave: sai.";

static void run_scan(void)
{
	int n = remote_builtin_ir_count();
	int cur = -1; /* a última marca mandada */
	ui_set_title("Procurar a marca");
	ui_clear();
	ui_row(0, "Procurar a marca", false);
	ui_row(1, "P: a marca seguinte", false);
	ui_row(2, "Enter: esta marca", false);
	ui_message("Procurar a marca da televisão. Ligue a televisão, aponte-lhe o topo do Cardputer e carregue em "
	           "P. Quando a televisão desligar, carregue em Enter.",
	           true);
	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		if (k.mods & MOD_OPT || k.code == KEY_TAB) {
			ui_result_t g = ui_key(&k, HELP_SCAN, false);
			if (g == UI_HOME)
				break;
			continue;
		}
		if (k.base == '`')
			break;
		remote_profile_t p;
		if (k.base == 'p' || k.base == ';' || k.code == KEY_UP) {
			if (k.base == 'p')
				cur = (cur + 1) % n;
			else if (cur < 0) {
				ui_bump();
				continue;
			}
			remote_builtin(cur, &p);
			char t[96];
			snprintf(t, sizeof(t), "%d de %d: %.*s", cur + 1, n, (int)(strcspn(p.name, ",")), p.name);
			ui_row(3, t, false);
			tts_say(t, true);
			vTaskDelay(pdMS_TO_TICKS(1200)); /* fala antes de mandar: o som do altifalante não atrapalha */
			if (!ir_tx_send(p.proto, p.address, (uint8_t)p.code[RA_POWER]))
				tts_say("O emissor de infravermelhos falhou.", true);
			continue;
		}
		if (k.code == KEY_ENTER) {
			if (cur < 0) {
				ui_bump();
				tts_say("Carregue primeiro em P.", true);
				continue;
			}
			remote_builtin(cur, &p);
			run_remote(&p);
			break;
		}
		ui_bump();
	}
	ir_tx_end();
}

void app_remote(void)
{
	load_card();
	if (!s_list) {
		ui_message("Memória insuficiente.", true);
		return;
	}
	int sel = 0;
	for (;;) {
		ui_list_t l = {
			.title = "Comando", .help = HELP_LIST, .count = FIRST + s_n + N_EXTRA, .label = label,
			.say_title = true,
		};
		sel = ui_list_run(&l, sel);
		if (sel < 0)
			break;
		if (sel == 0) {
			run_scan();
			continue;
		}
		int i = sel - FIRST;
#ifdef CSDA_BEACONS
		if (i >= s_n) {
			app_beacons();
			continue;
		}
#endif
		entry_t *e = &s_list[i];
		if (e->err[0]) {
			ui_message(e->err, true);
			continue;
		}
		remote_profile_t p = e->p;
		run_remote(&p);
	}
	free(s_list);
	s_list = NULL;
}
