/*
 * Notas de texto: ficheiros .txt na pasta /notas do cartão, que também se
 * lêem nos Documentos (se copiados para lá) e no computador (Ficheiros, partilha por Wi-Fi).
 *
 * Lista: "Nova nota" primeiro, depois as notas, a mais recente primeiro
 *   (o nome mostrado é a primeira linha). Enter abre; N cria uma nota;
 *   Fn+Backspace apaga a nota (pede confirmação).
 * Editor: ver editor.h. Acento grave sai e guarda.
 */
#include "apps.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "esp_heap_caps.h"
#include "board.h"
#include "editor.h"
#include "sdcard.h"
#include "tts.h"
#include "ui.h"

#define NOTES_DIR SD_MOUNT "/notas"
#define MAX_NOTES 200
#define NOTE_MAX  (32 * 1024)

typedef struct {
	char file[64];
	char title[64];   /* primeira linha */
} note_t;

static note_t *s_notes;
static int s_n;

/* ---------------- ficheiros ---------------- */

static void first_line(const char *path, char *out, size_t cap)
{
	out[0] = 0;
	FILE *f = fopen(path, "r");
	if (!f)
		return;
	char buf[96];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;
	char *p = buf;
	while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
	size_t k = strcspn(p, "\r\n");
	/* não cortar a meio de um carácter UTF-8 */
	if (k >= cap) {
		k = cap - 1;
		while (k > 0 && ((unsigned char)p[k] & 0xC0) == 0x80) k--;
	}
	memcpy(out, p, k);
	out[k] = 0;
}

static int cmp_desc(const void *a, const void *b)
{
	return strcasecmp(((const note_t *)b)->file, ((const note_t *)a)->file);
}

static int s_cap;

static void load_list(void)
{
	/* só a memória que é precisa (200 notas seriam 25 KB seguidos, e o maior
	 * bloco livre da heap às vezes não chega a isso) */
	mkdir(NOTES_DIR, 0775);
	int want = 0;
	DIR *d = opendir(NOTES_DIR);
	struct dirent *e;
	while (d && (e = readdir(d)))
		want++;
	if (d)
		closedir(d);
	want = want + 1 > MAX_NOTES ? MAX_NOTES : want + 1;
	if (!s_notes || s_cap < want) {
		free(s_notes);
		s_notes = calloc((size_t)want, sizeof(note_t));
		s_cap = s_notes ? want : 0;
	}
	s_n = 0;
	if (!s_notes)
		return;
	d = opendir(NOTES_DIR);
	if (!d)
		return;
	while ((e = readdir(d)) && s_n < s_cap) {
		const char *ext = strrchr(e->d_name, '.');
		if (e->d_name[0] == '.' || !ext || strcasecmp(ext, ".txt") || strlen(e->d_name) > 60)
			continue;
		note_t *n = &s_notes[s_n++];
		snprintf(n->file, sizeof(n->file), "%.60s", e->d_name);
		char path[128];
		snprintf(path, sizeof(path), "%s/%s", NOTES_DIR, n->file);
		first_line(path, n->title, sizeof(n->title));
	}
	closedir(d);
	qsort(s_notes, s_n, sizeof(note_t), cmp_desc);
}

/* Próximo nome livre: nota-001.txt, nota-002.txt... (o maior é o mais recente) */
static void new_name(char *out, size_t cap)
{
	int max = 0;
	for (int i = 0; i < s_n; i++) {
		int k;
		if (sscanf(s_notes[i].file, "nota-%d.txt", &k) == 1 && k > max)
			max = k;
	}
	snprintf(out, cap, "nota-%03d.txt", max + 1);
}

typedef struct {
	char path[128];
} save_ctx_t;

static bool save_note(textbuf_t *t, void *ctx)
{
	save_ctx_t *c = ctx;
	FILE *f = fopen(c->path, "w");
	if (!f)
		return false;
	bool ok = fwrite(t->s, 1, t->len, f) == t->len;
	ok &= fclose(f) == 0;
	if (ok)
		t->modified = false;
	return ok;
}

/* Abre (ou cria, se file for NULL) uma nota. Devolve false se o utilizador
 * pediu o ecrã inicial. */
static bool edit_note(const char *file)
{
	save_ctx_t ctx;
	char name[64];
	bool is_new = !file;
	if (is_new) {
		new_name(name, sizeof(name));
		file = name;
	}
	snprintf(ctx.path, sizeof(ctx.path), "%s/%s", NOTES_DIR, file);

	long size = 0;
	struct stat st;
	if (!is_new && stat(ctx.path, &st) == 0)
		size = st.st_size;
	if (size > NOTE_MAX - 1024) {
		ui_message("Esta nota é grande de mais para editar aqui. Pode lê-la nos Documentos.", true);
		return true;
	}
	/* o maior espaço que a memória deixa, até 32 KB, guardando uma margem */
	size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
	size_t cap = big > 24 * 1024 ? big - 16 * 1024 : 8 * 1024;
	if (cap > NOTE_MAX) cap = NOTE_MAX;
	if (cap < (size_t)size + 1024) cap = size + 1024;
	textbuf_t t;
	if (!tb_init(&t, cap)) {
		ui_message("Memória insuficiente para abrir a nota.", true);
		return true;
	}
	if (size > 0) {
		FILE *f = fopen(ctx.path, "r");
		size_t n = f ? fread(t.s, 1, size, f) : 0;
		if (f) fclose(f);
		t.s[n] = 0;
		t.len = t.cur = strlen(t.s); /* até ao primeiro zero, se houver */
	}

	char title[64];
	if (is_new) {
		snprintf(title, sizeof(title), "Nota nova");
		tts_say("Nota nova. Escreva; acento grave sai e guarda. Tab: ajuda.", true);
	} else {
		first_line(ctx.path, title, sizeof(title));
		if (!title[0]) snprintf(title, sizeof(title), "Nota vazia");
		int l, c, n;
		tb_position(&t, &l, &c, &n);
		tts_sayf(true, "%s. %d %s. Cursor no fim. Control R lê.", title, n, n == 1 ? "linha" : "linhas");
	}
	editor_cfg_t cfg = {
		.title = title, .multiline = true, .save = save_note, .ctx = &ctx,
		.help = "Nota de texto. Guarda-se sozinha ao sair.",
	};
	ed_result_t r = editor_run(&cfg, &t);
	/* uma nota nova que ficou vazia não fica no cartão */
	if (is_new && t.len == 0) {
		unlink(ctx.path);
		if (r != ED_HOME)
			tts_say("Nota vazia, não foi guardada.", true);
	}
	tb_free(&t);
	return r != ED_HOME;
}

/* ---------------- lista ---------------- */

static const char *HELP =
	"Notas de texto. Ponto e vírgula e ponto: nota anterior e seguinte. Enter: abrir. "
	"O primeiro item cria uma nota nova; N também. Fn e apagar: apagar a nota. "
	"As notas ficam na pasta notas do cartão. Acento grave: voltar.";

static void label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	if (i == 0)
		snprintf(b, cap, "Nova nota");
	else
		snprintf(b, cap, "%s", s_notes[i - 1].title[0] ? s_notes[i - 1].title : "Nota vazia");
}

static list_key_t list_key(ui_list_t *l, int sel, const key_event_t *k)
{
	int *act = l->ctx;
	if (k->mods & (MOD_OPT | MOD_CTRL | MOD_ALT))
		return LIST_IGNORED;
	if (k->base == 'n' && !(k->mods & MOD_FN)) {
		*act = 0;
		return LIST_SELECT;
	}
	if (k->code == KEY_DEL && sel > 0) {
		char q[100];
		snprintf(q, sizeof(q), "Apagar a nota %.60s?", s_notes[sel - 1].title[0] ? s_notes[sel - 1].title : "vazia");
		if (ui_confirm(q)) {
			char path[128];
			snprintf(path, sizeof(path), "%s/%s", NOTES_DIR, s_notes[sel - 1].file);
			tts_say(unlink(path) == 0 ? "Nota apagada." : "Não foi possível apagar.", true);
			*act = -2; /* recarregar a lista */
			return LIST_SELECT;
		}
		return LIST_REDRAW;
	}
	return LIST_IGNORED;
}

void app_notes(void)
{
	int sel = 0;
	for (;;) {
		if (!sdcard_mounted() && sdcard_mount() != ESP_OK) {
			ui_set_title("Notas de texto");
			ui_message("Cartão microSD não encontrado: as notas ficam no cartão. Insira-o e tente outra vez.", true);
			return;
		}
		load_list();
		if (!s_notes) {
			ui_message("Memória insuficiente.", true);
			return;
		}
		int act = -1;
		ui_list_t l = {
			.title = "Notas de texto", .help = HELP, .count = s_n + 1, .label = label,
			.on_key = list_key, .ctx = &act, .say_title = true,
		};
		if (sel > s_n) sel = s_n;
		sel = ui_list_run(&l, sel);
		if (sel < 0)
			break;
		if (act == -2) {
			if (sel > s_n - 1) sel = s_n - 1;
			continue;
		}
		if (act == 0)
			sel = 0;
		bool go_on = edit_note(sel == 0 ? NULL : s_notes[sel - 1].file);
		if (!go_on || ui_take_home_request())
			break;
		if (sel == 0)
			sel = 1; /* a nota nova fica no topo da lista */
	}
	free(s_notes);
	s_notes = NULL;
	s_cap = 0;
	s_n = 0;
}
