/*
 * Documentos: leitor acessível.
 *
 * Lista:
 *   ; e .            documento anterior / seguinte (Fn: de 10 em 10)
 *   letra            salta para o próximo documento com essa inicial
 *   Enter ou /       abrir (continua onde ficou)
 *   ` , Backspace    voltar ao ecrã inicial
 * Leitura:
 *   Espaço, Enter, G0   pausa / continuar
 *   . e ;            frase seguinte / anterior
 *   / e ,            parágrafo seguinte / anterior
 *   r                repetir frase     p   posição (%) e título actual
 *   h e Shift+h      título seguinte / anterior
 *   c                índice (lista dos títulos)
 *   i                ir para o início
 *   ` ou Backspace   voltar à lista
 * Os comandos globais (Opt, - = [ ] Tab) estão em ui.c.
 *
 * Formatos (convert.h): o .txt lê-se directamente; os outros convertem-se
 * uma vez para texto, guardado no cartão em /.csda (com o índice dos
 * títulos), e voltam a converter-se só se o original mudar.
 */
#include "apps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "nvs.h"
#include <sys/stat.h>
#include "audio.h"
#include "board.h"
#include "convert.h"
#include "docnav.h"
#include "esp_timer.h"
#include "sdcard.h"
#include "tts.h"
#include "player.h"
#include "ui.h"

static const char *TAG = "documentos";

/* ---------------- posição de leitura de cada documento ---------------- */

/* As posições ficam no espaço "leitor" da NVS, como na versão anterior. */
static void pos_key(const char *name, char key[16])
{
	uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)name, strlen(name));
	snprintf(key, 16, "p%08lx", (unsigned long)crc);
}

static long pos_load(const char *name)
{
	char k[16];
	int32_t v = 0;
	nvs_handle_t h;
	pos_key(name, k);
	if (nvs_open("leitor", NVS_READONLY, &h) == ESP_OK) {
		if (nvs_get_i32(h, k, &v) != ESP_OK)
			v = 0;
		nvs_close(h);
	}
	return v;
}

/* Guarda a posição e a percentagem (a lista mostra-a sem abrir o texto). */
static void pos_save(const char *name, long pos, long size)
{
	char k[16];
	nvs_handle_t h;
	pos_key(name, k);
	if (nvs_open("leitor", NVS_READWRITE, &h) == ESP_OK) {
		nvs_set_i32(h, k, (int32_t)pos);
		k[0] = 'q';
		nvs_set_i8(h, k, (int8_t)(pos > 0 && size > 0 ? pos * 100 / size : -1));
		nvs_commit(h);
		nvs_close(h);
	}
}

/* Percentagem guardada; -2 se não há (versões anteriores: calcula-se). */
static int pct_load(const char *name)
{
	char k[16];
	int8_t v = -2;
	nvs_handle_t h;
	pos_key(name, k);
	k[0] = 'q';
	if (nvs_open("leitor", NVS_READONLY, &h) == ESP_OK) {
		if (nvs_get_i8(h, k, &v) != ESP_OK)
			v = -2;
		nvs_close(h);
	}
	return v;
}

/* ---------------- conversão e cache ---------------- */

#define CACHE_DIR SD_MOUNT "/.csda"
#define CACHE_VERSION 2 /* 0.11.1: PDF com fontes e títulos; converte tudo de novo */

typedef struct {
	char txt[64], idx[64], inf[64];
} cache_t;

static void cache_paths(const char *rel, cache_t *c)
{
	uint32_t crc = esp_rom_crc32_le(0, (const uint8_t *)rel, strlen(rel));
	snprintf(c->txt, sizeof(c->txt), CACHE_DIR "/%08lx.txt", (unsigned long)crc);
	snprintf(c->idx, sizeof(c->idx), CACHE_DIR "/%08lx.idx", (unsigned long)crc);
	snprintf(c->inf, sizeof(c->inf), CACHE_DIR "/%08lx.inf", (unsigned long)crc);
}

/* Assinatura do original: se mudar, converte-se de novo. */
static void signature(const char *src, char *out, size_t cap)
{
	struct stat st;
	if (stat(src, &st) != 0)
		st.st_size = st.st_mtime = 0;
	snprintf(out, cap, "v%d %ld %lld\n", CACHE_VERSION, (long)st.st_size, (long long)st.st_mtime);
}

static bool cache_valid(const char *src, const cache_t *c)
{
	char want[64], have[64] = "";
	signature(src, want, sizeof(want));
	FILE *f = fopen(c->inf, "r");
	if (!f)
		return false;
	bool ok = fgets(have, sizeof(have), f) && !strcmp(have, want);
	fclose(f);
	struct stat st;
	return ok && stat(c->txt, &st) == 0;
}

typedef struct {
	int64_t spoke, polled;
	int pct;
} prep_t;

static bool prep_progress(void *ctx, int pct)
{
	prep_t *p = ctx;
	int64_t now = esp_timer_get_time();
	if (now - p->polled < 100000)
		return true;
	p->polled = now;
	vTaskDelay(1); /* deixar correr as outras tarefas */
	if (pct != p->pct) {
		p->pct = pct;
		ui_set_where("A preparar, %d por cento.", pct);
		char t[48];
		snprintf(t, sizeof(t), "A preparar o documento... %d%%", pct);
		ui_clear();
		ui_wrapped(t, 0);
	}
	if (now - p->spoke > 6000000 && pct > 0 && pct < 100) {
		p->spoke = now;
		tts_sayf(true, "%d por cento.", pct);
	}
	key_event_t k;
	while (ui_get_key(&k, 0)) {
		if (k.base == '`' || k.base == KEY_BACKSPACE || k.base == KEY_G0)
			return false;
		ui_result_t g = ui_key(&k, "A preparar o documento. Acento grave cancela.", true);
		(void)g;
	}
	return true;
}

/* Fala uma mensagem e espera que acabe (ou por uma tecla). */
static void say_and_wait(const char *msg)
{
	ui_clear();
	ui_wrapped(msg, 0);
	tts_say(msg, true);
	vTaskDelay(pdMS_TO_TICKS(300));
	for (int i = 0; i < 200 && !tts_idle(); i++) {
		key_event_t k;
		if (ui_get_key(&k, pdMS_TO_TICKS(50)) && k.base != KEY_MODS)
			break;
	}
}

/* Prepara o texto a ler. Devolve o caminho em path (o próprio .txt ou o
 * texto convertido) e o índice em idx (vazio se não há). */
static bool prepare(const char *rel, const char *src, char *path, size_t cap, char *idx, size_t icap)
{
	doc_fmt_t fmt = conv_format(rel);
	idx[0] = 0;
	if (fmt == FMT_TXT || fmt == FMT_UNKNOWN) {
		snprintf(path, cap, "%s", src);
		return true;
	}
	cache_t c;
	cache_paths(rel, &c);
	snprintf(path, cap, "%s", c.txt);
	snprintf(idx, icap, "%s", c.idx);
	if (cache_valid(src, &c))
		return true;
	mkdir(CACHE_DIR, 0777);
	remove(c.inf);
	ui_clear();
	ui_wrapped("A preparar o documento...", 0);
	tts_say("A preparar o documento.", true);
	prep_t pr = { .spoke = esp_timer_get_time(), .pct = -1 };
	int64_t t0 = esp_timer_get_time();
	int r = conv_run(fmt, src, c.txt, c.idx, prep_progress, &pr);
	ESP_LOGI(TAG, "%s: conversão %d em %lld ms, heap livre %u B, maior bloco %u B, mínimo %u B, pilha que sobrou %u B",
	         rel, r, (esp_timer_get_time() - t0) / 1000, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
	         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
	         (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT),
	         (unsigned)uxTaskGetStackHighWaterMark(NULL));
	if (r != CONV_OK) {
		say_and_wait(conv_error_text(r));
		return false;
	}
	char sig[64];
	signature(src, sig, sizeof(sig));
	FILE *f = fopen(c.inf, "w");
	if (f) {
		fputs(sig, f);
		fclose(f);
	}
	return true;
}

/* ---------------- títulos ---------------- */

#define MAX_HEADS 2048

typedef struct {
	uint32_t *off;
	int n;
	const char *path; /* texto, para ler o título */
} heads_t;

static void heads_load(heads_t *h, const char *idx, const char *path)
{
	h->off = NULL;
	h->n = 0;
	h->path = path;
	if (!idx[0])
		return;
	FILE *f = fopen(idx, "rb");
	if (!f)
		return;
	fseek(f, 0, SEEK_END);
	long n = ftell(f) / 4;
	rewind(f);
	if (n > MAX_HEADS) n = MAX_HEADS;
	if (n > 0 && (h->off = malloc((size_t)n * 4))) {
		uint8_t b[4];
		for (long i = 0; i < n && fread(b, 1, 4, f) == 4; i++)
			h->off[h->n++] = b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24;
	}
	fclose(f);
}

/* Texto do título (a primeira linha a partir de off). */
static void head_text(const heads_t *h, int i, char *buf, size_t cap)
{
	buf[0] = 0;
	FILE *f = fopen(h->path, "rb");
	if (!f)
		return;
	if (fseek(f, (long)h->off[i], SEEK_SET) == 0 && fgets(buf, (int)cap, f)) {
		char *nl = strchr(buf, '\n');
		if (nl) *nl = 0;
		/* não cortar a meio de um carácter UTF-8 */
		size_t n = strlen(buf);
		if (n == cap - 1)
			while (n > 0 && ((unsigned char)buf[n - 1] & 0xC0) == 0x80) buf[--n] = 0;
		if (n > 0 && ((unsigned char)buf[n - 1] & 0xC0) == 0xC0) buf[n - 1] = 0;
	}
	fclose(f);
}

/* Índice do último título em ou antes de pos (-1 se nenhum). */
static int head_at(const heads_t *h, long pos)
{
	int r = -1;
	for (int i = 0; i < h->n && (long)h->off[i] <= pos; i++)
		r = i;
	return r;
}

static void head_label(const ui_list_t *l, int i, char *buf, size_t cap)
{
	head_text(l->ctx, i, buf, cap);
	if (!buf[0])
		snprintf(buf, cap, "Título %d", i + 1);
}

static const char *HELP_TOC =
	"Índice. Ponto e vírgula e ponto: título anterior e seguinte. "
	"Enter: ler a partir desse título. Acento grave: voltar ao texto.";

/* ---------------- leitura ---------------- */

static const char *HELP_READ =
	"Leitura. Espaço, Enter ou botão lateral: pausa ou continuar. "
	"Ponto: frase seguinte. Ponto e vírgula: frase anterior. "
	"Barra: parágrafo seguinte. Vírgula: parágrafo anterior. "
	"R: repetir. P: posição. I: início. H: título seguinte. Shift H: título anterior. "
	"C: índice. Acento grave ou apagar: voltar à lista.";

static void spoken_name(const char *path, char *out, size_t cap)
{
	const char *b = strrchr(path, '/');
	b = b ? b + 1 : path;
	snprintf(out, cap, "%s", b);
	char *dot = strrchr(out, '.');
	if (dot && dot != out) *dot = 0; /* tirar a extensão */
	for (char *c = out; *c; c++)
		if (*c == '_' || *c == '-') *c = ' ';
}

static void show_text(const char *t)
{
	ui_clear();
	ui_wrapped(t, 0);
}

/* Devolve false se o utilizador pediu o ecrã inicial. */
static bool read_document(const char *rel)
{
	char src[320], path[320], idx[80], title[128];
	snprintf(src, sizeof(src), "%s/%s", SD_MOUNT, rel);
	spoken_name(rel, title, sizeof(title));
	ui_set_title(title);
	if (!prepare(rel, src, path, sizeof(path), idx, sizeof(idx)))
		return true;

	doc_t *doc = calloc(1, sizeof(doc_t)); /* speech vazio até à 1.ª frase */
	if (!doc) {
		say_and_wait("Memória insuficiente.");
		return true;
	}
	if (!doc_open(doc, path)) {
		say_and_wait("Não foi possível abrir o documento.");
		free(doc);
		return true;
	}
	ESP_LOGI(TAG, "%s: %ld bytes, %s", rel, doc->size, doc->latin1 ? "Latin-1" : "UTF-8");
	heads_t heads;
	heads_load(&heads, idx, path);

	ui_set_title(title);
	ui_clear();
	long cur = pos_load(rel), cur_end;
	if (cur < 0 || cur >= doc->size) cur = 0;
	cur_end = cur;
	/* next_at: posição do próximo segmento a falar quando a voz ficar livre
	 * (-1 = nada). Em pausa, a navegação fala só um segmento. */
	long next_at = cur;
	bool playing = true, ended = false, home = false;
	int since_save = 0;

	if (doc->size == 0) {
		show_text("Documento vazio.");
		tts_say("Documento vazio.", true);
		playing = false;
		ended = true;
		next_at = -1;
	} else if (cur > 0) {
		tts_sayf(true, "%s. A continuar em %ld por cento.", title, cur * 100 / doc->size);
	} else if (heads.n > 1) {
		tts_sayf(true, "%s. %d títulos.", title, heads.n);
	} else {
		tts_sayf(true, "%s.", title);
	}
	ui_set_where("%ld por cento.", doc->size ? cur * 100 / doc->size : 0);

	for (;;) {
		if (next_at >= 0 && tts_idle()) {
			long st, en;
			bool par;
			if (doc_segment(doc, next_at, &st, &en, &par)) {
				cur = st;
				cur_end = en;
				tts_say(doc->speech, false);
				show_text(doc->speech);
				ui_set_where("%ld por cento, %s.", doc->size ? cur * 100 / doc->size : 0,
				             playing ? "a ler" : "em pausa");
				next_at = playing ? en : -1;
				if (++since_save >= 10) {
					pos_save(rel, cur, doc->size);
					since_save = 0;
				}
			} else {
				tts_say("Fim do documento.", false);
				playing = false;
				ended = true;
				next_at = -1;
			}
		}

		key_event_t k;
		if (!ui_get_key(&k, pdMS_TO_TICKS(20)))
			continue;

		uint16_t c = k.base;
		/* o botão lateral pausa a leitura (em vez de só calar a voz) */
		if (c == KEY_G0 && !(k.mods & MOD_OPT))
			c = ' ';
		else {
			ui_result_t g = ui_key(&k, HELP_READ, true);
			if (g == UI_HOME) {
				home = true;
				break;
			}
			if (g == UI_REDRAW) {
				show_text(doc->speech);
				continue;
			}
			if (g == UI_HANDLED || (k.mods & (MOD_CTRL | MOD_ALT)))
				continue;
		}

		long target = -1;
		if (c == ' ' || c == KEY_ENTER) {
			tts_stop();
			if (playing) {
				playing = false;
				next_at = -1;
				tts_say("Pausa.", true);
			} else {
				playing = true;
				next_at = ended ? 0 : cur;
				ended = false;
			}
			continue;
		} else if (c == '.') {
			long st, en;
			bool par;
			if (doc_segment(doc, cur_end, &st, &en, &par))
				target = st;
			else {
				tts_say("Fim do documento.", true);
				continue;
			}
		} else if (c == ';') {
			if (cur <= 0) {
				ui_bump();
				target = 0;
			} else {
				target = doc_prev_segment(doc, cur);
			}
		} else if (c == '/') {
			target = doc_next_paragraph(doc, cur);
			if (target < 0) {
				tts_say("Último parágrafo.", true);
				continue;
			}
		} else if (c == ',') {
			target = cur > 0 ? doc_par_start_before(doc, cur) : 0;
		} else if (c == 'r') {
			target = cur;
		} else if (c == 'i') {
			target = 0;
		} else if (c == 'p') {
			int hi = head_at(&heads, cur);
			char ht[100] = "";
			if (hi >= 0)
				head_text(&heads, hi, ht, sizeof(ht));
			tts_sayf(true, "%ld por cento.%s%s", doc->size ? cur * 100 / doc->size : 0,
			         ht[0] ? " " : "", ht);
			continue;
		} else if (c == 'h') {
			if (heads.n == 0) {
				tts_say("Este documento não tem títulos.", true);
				continue;
			}
			if (k.mods & MOD_SHIFT) {
				/* anterior ao título onde se está (ou ao início dele) */
				int i = head_at(&heads, cur);
				if (i >= 0 && (long)heads.off[i] == cur) i--;
				if (i < 0) {
					ui_bump();
					tts_say("Primeiro título.", true);
					continue;
				}
				target = heads.off[i];
			} else {
				int i = 0;
				while (i < heads.n && (long)heads.off[i] <= cur) i++;
				if (i >= heads.n) {
					ui_bump();
					tts_say("Último título.", true);
					continue;
				}
				target = heads.off[i];
			}
		} else if (c == 'c') {
			if (heads.n == 0) {
				tts_say("Este documento não tem títulos.", true);
				continue;
			}
			tts_stop();
			ui_list_t tl = {
				.title = "Índice", .help = HELP_TOC, .count = heads.n,
				.label = head_label, .ctx = &heads,
				.count_one = "título", .count_many = "títulos",
			};
			int hs = head_at(&heads, cur);
			hs = ui_list_run(&tl, hs < 0 ? 0 : hs);
			ui_set_title(title);
			ui_clear();
			if (hs == UI_GO_HOME) {
				home = true;
				break;
			}
			if (hs < 0) {
				/* voltar ao texto sem mudar de sítio */
				show_text(doc->speech);
				tts_say(playing ? "A continuar." : "Em pausa.", true);
				if (playing)
					next_at = cur;
				continue;
			}
			target = heads.off[hs];
		} else if (c == '`' || c == KEY_BACKSPACE) {
			break;
		} else {
			continue;
		}
		tts_stop();
		if (c == 'i')
			tts_say("Início.", true);
		next_at = target;
		ended = false;
	}

	tts_stop();
	pos_save(rel, ended ? 0 : cur, doc->size);
	free(heads.off);
	doc_close(doc);
	free(doc);
	return !home;
}

/* ---------------- lista de documentos ---------------- */

static const char *HELP_LIST =
	"Documentos. Ponto e vírgula e ponto: documento anterior e seguinte. "
	"Com Fn, de 10 em 10. Uma letra salta para os documentos com essa inicial. "
	"Enter: abrir. Acento grave: voltar ao ecrã inicial.";

/* Percentagem lida de cada documento (-1 = não começado), calculada uma vez
 * quando a lista é feita: a posição guardada e o tamanho do ficheiro. */
static int8_t *s_pct;

static void compute_pct(const doc_list_t *d)
{
	free(s_pct);
	s_pct = malloc(d->count ? d->count : 1);
	if (!s_pct)
		return;
	for (int i = 0; i < d->count; i++) {
		int q = pct_load(d->names[i]);
		if (q != -2) {
			s_pct[i] = (int8_t)q;
			continue;
		}
		char path[320];
		struct stat st;
		long pos = pos_load(d->names[i]);
		snprintf(path, sizeof(path), "%s/%s", SD_MOUNT, d->names[i]);
		if (pos > 0 && stat(path, &st) == 0 && st.st_size > 0)
			s_pct[i] = (int8_t)(pos * 100 / st.st_size);
		else
			s_pct[i] = -1;
	}
}

static void doc_label(const ui_list_t *l, int i, char *buf, size_t cap)
{
	const doc_list_t *d = l->ctx;
	spoken_name(d->names[i], buf, cap);
	const char *fmt = conv_format_name(conv_format(d->names[i]));
	if (fmt[0]) {
		size_t n = strlen(buf);
		snprintf(buf + n, cap - n, ", %s", fmt);
	}
	if (s_pct && s_pct[i] >= 0) {
		size_t n = strlen(buf);
		snprintf(buf + n, cap - n, ", %d%%", s_pct[i]);
	}
}

/* Espera por Enter (tentar de novo) ou por sair. Devolve false para sair. */
static bool wait_retry(const char *msg)
{
	ui_set_title("Documentos");
	ui_message(msg, true);
	ui_set_where("%s", msg);
	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		ui_result_t g = ui_key(&k, msg, true);
		if (g == UI_HOME)
			return false;
		if (g != UI_NONE)
			continue;
		if (k.base == KEY_ENTER || k.base == ' ')
			return true;
		if (k.base == '`' || k.base == KEY_BACKSPACE || k.base == ',')
			return false;
	}
}

void app_documents(void)
{
	if (player_state() == PL_PLAYING) {
		player_pause();
		tts_say("Música em pausa.", true);
	}
	doc_list_t list = { 0 };
	int sel = 0;

	for (;;) {
		if (!sdcard_mounted())
			sdcard_mount();
		sdcard_free_docs(&list);
		sdcard_list_docs(&list);

		if (!sdcard_mounted() || list.count == 0) {
			const char *msg = !sdcard_mounted()
				? "Cartão microSD não encontrado. Insira o cartão e carregue em Enter, ou acento grave para voltar."
				: "Não há documentos. Copie documentos para o cartão e carregue em Enter, ou acento grave para voltar.";
			if (!wait_retry(msg))
				break;
			continue;
		}

		compute_pct(&list);
		ui_list_t l = {
			.title = "Documentos", .help = HELP_LIST, .count = list.count,
			.label = doc_label, .ctx = &list,
			.count_one = "documento", .count_many = "documentos",
		};
		sel = ui_list_run(&l, sel);
		if (sel < 0)
			break;
		if (!read_document(list.names[sel]))
			break; /* Opt+`: ecrã inicial */
		/* volta à lista; o cartão pode ter mudado, por isso relê */
	}
	sdcard_free_docs(&list);
	free(s_pct);
	s_pct = NULL;
}
