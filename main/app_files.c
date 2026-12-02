/*
 * Ficheiros (tecla 7): gestor de ficheiros do cartão microSD e, no topo, a
 * partilha por Wi-Fi (app_transfer.c).
 *
 * Lista de uma pasta: primeiro as pastas, depois os ficheiros, por ordem
 * alfabética (os escondidos, que começam por ponto, não aparecem). Na raiz,
 * antes deles: "Partilha por Wi-Fi" e "Espaço no cartão". Com alguma coisa
 * copiada ou cortada, aparece também "Colar aqui".
 *
 *   ; .  anterior / seguinte        letra   salta pela inicial
 *   Enter ou /  abre a pasta; num ficheiro, o menu de acções
 *   ` , ou apagar   pasta de cima (na raiz, sai)
 *   Ctrl+A  menu de acções          Ctrl+I  informação
 *   Ctrl+C  copiar   Ctrl+X  cortar  Ctrl+V  colar
 *   Ctrl+R  mudar o nome            Ctrl+N  nova pasta
 *   Fn+apagar  apagar (pede confirmação)
 *   espaço  marca ou desmarca (Ctrl+T: marcar tudo / desmarcar tudo); com
 *           itens marcados, copiar, cortar, apagar e informação aplicam-se a
 *           todos os marcados
 *   Na raiz há também "Ligar ao computador como pen USB" (usbdisk.c).
 */
#include "apps.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "board.h"
#include "fsutil.h"
#include "sdcard.h"
#include "tts.h"
#include "usbdisk.h"
#include "ui.h"

#define MAX_ENT 512
#define CWD_CAP 300
#define PATH_CAP 420

typedef struct {
	uint32_t name;  /* posição no pool */
	uint32_t size;
	time_t mtime;
	bool dir;
} ent_t;

static ent_t *s_ent;
static char *s_pool;
static size_t s_pool_n, s_pool_cap;
static int s_n;
static char s_cwd[CWD_CAP];      /* "" (raiz) ou "/documentos/livros" */

/* marcas (selecção múltipla) da pasta actual */
static uint8_t *s_mark;
static int s_nmark;

/* área de transferência: uma pasta de origem e um ou mais nomes */
static char s_clip[PATH_CAP];    /* pasta de origem, caminho completo; "" se vazia */
static char *s_clip_names;       /* nomes seguidos, separados por \0 */
static int s_clip_n;
static char s_clip_name[130];    /* "livro.epub" ou "3 itens" */
static bool s_clip_cut;

/* itens fixos antes das entradas */
enum { X_SHARE, X_USB, X_SPACE, X_PASTE, X_EMPTY };
static int s_fixed[5], s_nfixed;

enum { ACT_NONE, ACT_MENU, ACT_INFO, ACT_RENAME, ACT_COPY, ACT_CUT, ACT_PASTE, ACT_DELETE, ACT_NEWDIR, ACT_CLEAN,
	   ACT_UNMARK };
static int s_act;

static const char *name_of(int i) { return s_pool + s_ent[i].name; }

static bool full_path(const char *name, char *out, size_t cap)
{
	return snprintf(out, cap, "%s%s%s%s", SD_MOUNT, s_cwd, name ? "/" : "", name ? name : "") < (int)cap;
}

/* ---------------- ler a pasta ---------------- */

static int ent_cmp(const void *a, const void *b)
{
	const ent_t *x = a, *y = b;
	if (x->dir != y->dir)
		return x->dir ? -1 : 1;
	return strcasecmp(s_pool + x->name, s_pool + y->name);
}

static void load(void)
{
	s_n = 0;
	s_pool_n = 0;
	if (!s_ent)
		s_ent = malloc(MAX_ENT * sizeof(ent_t));
	if (!s_pool) {
		s_pool_cap = 8192;
		s_pool = malloc(s_pool_cap);
	}
	if (!s_mark)
		s_mark = malloc(MAX_ENT);
	if (s_mark)
		memset(s_mark, 0, MAX_ENT);
	s_nmark = 0;
	if (!s_ent || !s_pool || !s_mark)
		return;
	char dir[PATH_CAP], p[PATH_CAP];
	full_path(NULL, dir, sizeof(dir));
	DIR *d = opendir(dir);
	struct dirent *e;
	while (d && (e = readdir(d)) && s_n < MAX_ENT) {
		if (e->d_name[0] == '.')
			continue;
		size_t l = strlen(e->d_name) + 1;
		if (s_pool_n + l > s_pool_cap) {
			if (s_pool_cap >= 32768)
				break;
			char *np = realloc(s_pool, s_pool_cap * 2);
			if (!np)
				break;
			s_pool = np;
			s_pool_cap *= 2;
		}
		struct stat st;
		if (snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) >= (int)sizeof(p) || stat(p, &st) != 0)
			continue;
		memcpy(s_pool + s_pool_n, e->d_name, l);
		s_ent[s_n] = (ent_t){ (uint32_t)s_pool_n, (uint32_t)st.st_size, st.st_mtime, S_ISDIR(st.st_mode) };
		s_pool_n += l;
		s_n++;
	}
	if (d)
		closedir(d);
	qsort(s_ent, (size_t)s_n, sizeof(ent_t), ent_cmp);
	s_nfixed = 0;
	if (!s_cwd[0]) {
		s_fixed[s_nfixed++] = X_SHARE;
		s_fixed[s_nfixed++] = X_USB;
		s_fixed[s_nfixed++] = X_SPACE;
	}
	if (s_clip[0])
		s_fixed[s_nfixed++] = X_PASTE;
	if (!s_n)
		s_fixed[s_nfixed++] = X_EMPTY;
}

static int find_name(const char *name)
{
	for (int i = 0; i < s_n; i++)
		if (!strcmp(name_of(i), name))
			return s_nfixed + i;
	return 0;
}

/* ---------------- textos ---------------- */

static const char *folder_name(void)
{
	const char *b = strrchr(s_cwd, '/');
	return b ? b + 1 : "cartão";
}

static void space_text(char *out, size_t cap)
{
	uint64_t tot = 0, fr = 0;
	char a[24], b[24];
	if (esp_vfs_fat_info(SD_MOUNT, &tot, &fr) != ESP_OK) {
		snprintf(out, cap, "Espaço no cartão: não se sabe");
		return;
	}
	fs_size_text(fr, a, sizeof(a));
	fs_size_text(tot, b, sizeof(b));
	snprintf(out, cap, "Espaço no cartão: %s livres de %s", a, b);
}

static void label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	if (i < s_nfixed) {
		switch (s_fixed[i]) {
		case X_SHARE: snprintf(b, cap, "Partilha por Wi-Fi"); break;
		case X_USB: snprintf(b, cap, "Ligar ao computador como pen USB"); break;
		case X_SPACE: space_text(b, cap); break;
		case X_PASTE:
			snprintf(b, cap, "%s aqui: %.80s", s_clip_cut ? "Mover para" : "Colar", s_clip_name);
			break;
		default: snprintf(b, cap, "Pasta vazia"); break;
		}
		return;
	}
	int k = i - s_nfixed;
	const char *m = s_mark[k] ? ", marcado" : "";
	if (s_ent[k].dir) {
		snprintf(b, cap, "%.100s, pasta%s", name_of(k), m);
	} else {
		char sz[24];
		fs_size_text(s_ent[k].size, sz, sizeof(sz));
		snprintf(b, cap, "%.100s, %s%s", name_of(k), sz, m);
	}
}

static const char *kind(const char *name)
{
	const char *e = strrchr(name, '.');
	if (!e) return "Ficheiro";
	e++;
	static const char *const K[][2] = {
		{ "txt", "Texto" }, { "md", "Texto Markdown" }, { "pdf", "Documento PDF" }, { "docx", "Documento Word" },
		{ "doc", "Documento Word antigo" }, { "odt", "Documento OpenDocument" }, { "rtf", "Documento RTF" },
		{ "epub", "Livro EPUB" }, { "html", "Página web" }, { "htm", "Página web" }, { "mp3", "Música MP3" },
		{ "wav", "Som WAV" }, { "jpg", "Imagem" }, { "jpeg", "Imagem" }, { "png", "Imagem" }, { "zip", "Arquivo ZIP" },
		{ "csv", "Tabela CSV" },
	};
	for (size_t i = 0; i < sizeof(K) / sizeof(K[0]); i++)
		if (!strcasecmp(e, K[i][0]))
			return K[i][1];
	return "Ficheiro";
}

static void date_text(time_t t, char *out, size_t cap)
{
	static const char *const M[] = { "Janeiro", "Fevereiro", "Março", "Abril", "Maio", "Junho", "Julho",
		                             "Agosto", "Setembro", "Outubro", "Novembro", "Dezembro" };
	struct tm tm;
	localtime_r(&t, &tm);
	if (tm.tm_year + 1900 < 2010) {
		out[0] = 0;
		return;
	}
	snprintf(out, cap, ", alterado a %d de %s de %d às %d e %02d", tm.tm_mday, M[tm.tm_mon], tm.tm_year + 1900,
	         tm.tm_hour, tm.tm_min);
}

/* ---------------- progresso das cópias ---------------- */

typedef struct {
	uint64_t total;
	int64_t next;
	bool cancel;
} prog_t;

static bool prog(uint64_t done, void *ctx)
{
	prog_t *p = ctx;
	key_event_t k;
	if (ui_get_key(&k, 0) && (k.base == '`' || k.code == KEY_BACKSPACE)) {
		p->cancel = true;
		return false;
	}
	int64_t now = esp_timer_get_time();
	if (now >= p->next && p->total) {
		p->next = now + 5000000;
		tts_sayf(true, "%d por cento.", (int)(done * 100 / p->total));
	}
	return true;
}

/* ---------------- acções ---------------- */

static void act_info(int k, char *msg, size_t cap)
{
	char p[PATH_CAP], sz[24], dt[80];
	full_path(name_of(k), p, sizeof(p));
	date_text(s_ent[k].mtime, dt, sizeof(dt));
	if (s_ent[k].dir) {
		ui_message("A contar...", true);
		fs_count_t c;
		fs_count(p, &c);
		fs_size_text(c.bytes, sz, sizeof(sz));
		snprintf(msg, cap, "Pasta %.100s: %u %s e %u %s, %s no total.", name_of(k), (unsigned)c.files,
		         c.files == 1 ? "ficheiro" : "ficheiros", (unsigned)c.dirs, c.dirs == 1 ? "pasta" : "pastas", sz);
	} else {
		fs_size_text(s_ent[k].size, sz, sizeof(sz));
		snprintf(msg, cap, "%.100s. %s, %s%s.", name_of(k), kind(name_of(k)), sz, dt);
	}
}

static void marks_info(char *msg, size_t cap)
{
	fs_count_t t = { 0 };
	char p[PATH_CAP], sz[24];
	ui_message("A contar...", true);
	for (int i = 0; i < s_n; i++) {
		if (!s_mark[i])
			continue;
		if (s_ent[i].dir) {
			fs_count_t c;
			full_path(name_of(i), p, sizeof(p));
			fs_count(p, &c);
			t.files += c.files;
			t.dirs += c.dirs + 1;
			t.bytes += c.bytes;
		} else {
			t.files++;
			t.bytes += s_ent[i].size;
		}
	}
	fs_size_text(t.bytes, sz, sizeof(sz));
	snprintf(msg, cap, "%d marcados: %u %s e %u %s, %s no total.", s_nmark, (unsigned)t.files,
	         t.files == 1 ? "ficheiro" : "ficheiros", (unsigned)t.dirs, t.dirs == 1 ? "pasta" : "pastas", sz);
}

static int act_rename(int k, char *msg, size_t cap)
{
	char nn[128], a[PATH_CAP], b[PATH_CAP];
	snprintf(nn, sizeof(nn), "%s", name_of(k));
	if (!ui_edit_line("Novo nome", nn, sizeof(nn),
	                  "Escreva o novo nome e carregue em Enter. Acento grave: cancelar."))
		return -1;
	if (!strcmp(nn, name_of(k)))
		return -1;
	if (!fs_name_ok(nn)) {
		snprintf(msg, cap, "Nome inválido: não pode começar por ponto nem ter barras, dois pontos, asteriscos, "
		                   "pontos de interrogação, aspas ou os sinais menor e maior.");
		return -1;
	}
	full_path(name_of(k), a, sizeof(a));
	full_path(nn, b, sizeof(b));
	struct stat st;
	if (stat(b, &st) == 0 && strcasecmp(nn, name_of(k))) {
		snprintf(msg, cap, "Já existe %.100s nesta pasta.", nn);
		return -1;
	}
	if (rename(a, b) != 0) {
		snprintf(msg, cap, "Não foi possível mudar o nome.");
		return -1;
	}
	snprintf(msg, cap, "Passou a chamar-se %.100s.", nn);
	load();
	return find_name(nn);
}

static void clip_clear(void)
{
	s_clip[0] = 0;
	free(s_clip_names);
	s_clip_names = NULL;
	s_clip_n = 0;
}

/* Copia para a área de transferência os marcados, ou só k se não houver marcas */
static void act_clip(int k, bool cut, char *msg, size_t cap)
{
	clip_clear();
	size_t need = 0;
	for (int i = 0; i < s_n; i++)
		if (s_nmark ? s_mark[i] : i == k)
			need += strlen(name_of(i)) + 1;
	s_clip_names = malloc(need ? need : 1);
	if (!s_clip_names) {
		snprintf(msg, cap, "Memória insuficiente.");
		return;
	}
	size_t o = 0;
	for (int i = 0; i < s_n; i++)
		if (s_nmark ? s_mark[i] : i == k) {
			size_t l = strlen(name_of(i)) + 1;
			memcpy(s_clip_names + o, name_of(i), l);
			o += l;
			s_clip_n++;
		}
	full_path(NULL, s_clip, sizeof(s_clip));
	if (s_clip_n == 1)
		snprintf(s_clip_name, sizeof(s_clip_name), "%s", s_clip_names);
	else
		snprintf(s_clip_name, sizeof(s_clip_name), "%d itens", s_clip_n);
	s_clip_cut = cut;
	snprintf(msg, cap, "%s %.100s. Vá à pasta de destino e escolha %s aqui, ou Control V.", cut ? "Cortado:" : "Copiado:",
	         s_clip_name, cut ? "Mover para" : "Colar");
}

static bool join(char *out, const char *dir, const char *name)
{
	int n = snprintf(out, PATH_CAP, "%s/%s", dir, name);
	return n > 0 && n < PATH_CAP;
}

static int act_paste(char *msg, size_t cap)
{
	if (!s_clip[0] || !s_clip_n) {
		snprintf(msg, cap, "Não há nada copiado nem cortado.");
		return -1;
	}
	char here[PATH_CAP];
	full_path(NULL, here, sizeof(here));
	if (!strcmp(here, s_clip)) {
		snprintf(msg, cap, "%.100s já %s nesta pasta.", s_clip_name, s_clip_n == 1 ? "está" : "estão");
		return -1;
	}
	char *src = malloc(PATH_CAP), *dst = malloc(PATH_CAP);
	if (!src || !dst) {
		free(src);
		free(dst);
		snprintf(msg, cap, "Memória insuficiente.");
		return -1;
	}
	/* verificações e total para a percentagem */
	prog_t pg = { 0 };
	const char *nm = s_clip_names;
	bool replace_all = false, asked = false;
	int missing = 0;
	for (int i = 0; i < s_clip_n; i++, nm += strlen(nm) + 1) {
		struct stat st;
		if (!join(src, s_clip, nm) || !join(dst, here, nm) || stat(src, &st) != 0) {
			missing++;
			continue;
		}
		size_t sl = strlen(src);
		if (!strncmp(dst, src, sl) && dst[sl] == '/') {
			snprintf(msg, cap, "Não se pode pôr uma pasta dentro de si própria.");
			goto out_fail;
		}
		size_t hl = strlen(here);
		if (!strncmp(here, src, sl) && (here[sl] == '/' || hl == sl)) {
			snprintf(msg, cap, "Não se pode pôr a pasta %.80s dentro de si própria.", nm);
			goto out_fail;
		}
		if (stat(dst, &st) == 0 && !asked) {
			char q[200];
			if (s_clip_n == 1)
				snprintf(q, sizeof(q), "Já existe %.100s nesta pasta. Substituir?", nm);
			else
				snprintf(q, sizeof(q), "Alguns itens já existem nesta pasta. Substituir?");
			if (!ui_confirm(q))
				goto out_fail_quiet;
			asked = replace_all = true;
		}
		fs_count_t c;
		fs_count(src, &c);
		pg.total += c.bytes;
	}
	if (missing == s_clip_n) {
		snprintf(msg, cap, "%.100s já não %s.", s_clip_name, s_clip_n == 1 ? "existe" : "existem");
		clip_clear();
		goto out_fail;
	}
	(void)replace_all;
	pg.next = esp_timer_get_time() + 5000000;
	ui_message(s_clip_cut ? "A mover... Acento grave cancela." : "A copiar... Acento grave cancela.", true);
	int done = 0, failed = 0;
	char first[130] = "";
	nm = s_clip_names;
	for (int i = 0; i < s_clip_n && !pg.cancel; i++, nm += strlen(nm) + 1) {
		struct stat st;
		if (!join(src, s_clip, nm) || !join(dst, here, nm) || stat(src, &st) != 0)
			continue;
		if (stat(dst, &st) == 0 && !fs_rm_tree(dst)) {
			failed++;
			continue;
		}
		bool ok = s_clip_cut ? fs_move(src, dst, prog, &pg) : fs_copy_tree(src, dst, prog, &pg);
		if (ok) {
			if (!done)
				snprintf(first, sizeof(first), "%s", nm);
			done++;
		} else if (!pg.cancel) {
			failed++;
		}
	}
	if (pg.cancel)
		snprintf(msg, cap, "Cancelado. %d de %d feitos.", done, s_clip_n);
	else if (failed)
		snprintf(msg, cap, "%s %d de %d. Os outros falharam; o cartão pode estar cheio.",
		         s_clip_cut ? "Movidos" : "Copiados", done, s_clip_n);
	else if (done == 1)
		snprintf(msg, cap, "%s: %.100s.", s_clip_cut ? "Movido" : "Copiado", first);
	else
		snprintf(msg, cap, "%s %d itens.", s_clip_cut ? "Movidos" : "Copiados", done);
	if (s_clip_cut && !failed && !pg.cancel)
		clip_clear(); /* depois de mover, já não há o que colar */
	free(src);
	free(dst);
	load();
	return done ? find_name(first) : -1;
out_fail:
out_fail_quiet:
	free(src);
	free(dst);
	return -1;
}

static int act_delete(int k, char *msg, size_t cap)
{
	char q[220], p[PATH_CAP];
	if (s_nmark) {
		snprintf(q, sizeof(q), "Apagar os %d itens marcados, com tudo o que as pastas tiverem dentro?", s_nmark);
		if (s_nmark == 1)
			snprintf(q, sizeof(q), "Apagar o item marcado?");
		if (!ui_confirm(q))
			return -1;
		ui_message("A apagar...", true);
		int ok = 0, bad = 0;
		for (int i = 0; i < s_n; i++) {
			if (!s_mark[i])
				continue;
			full_path(name_of(i), p, sizeof(p));
			if (fs_rm_tree(p))
				ok++;
			else
				bad++;
		}
		if (bad)
			snprintf(msg, cap, "Apagados %d. Não foi possível apagar %d.", ok, bad);
		else
			snprintf(msg, cap, ok == 1 ? "Apagado 1 item." : "Apagados %d itens.", ok);
		load();
		return -2;
	}
	full_path(name_of(k), p, sizeof(p));
	if (s_ent[k].dir) {
		fs_count_t c;
		fs_count(p, &c);
		snprintf(q, sizeof(q), "Apagar a pasta %.80s e tudo o que tem dentro, %u %s?", name_of(k), (unsigned)c.files,
		         c.files == 1 ? "ficheiro" : "ficheiros");
	} else {
		snprintf(q, sizeof(q), "Apagar %.100s?", name_of(k));
	}
	if (!ui_confirm(q))
		return -1;
	if (s_ent[k].dir)
		ui_message("A apagar...", true);
	bool ok = fs_rm_tree(p);
	snprintf(msg, cap, ok ? "Apagado: %.100s." : "Não foi possível apagar %.100s.", name_of(k));
	load();
	return -2; /* fica no mesmo sítio da lista */
}

static int act_newdir(char *msg, size_t cap)
{
	char nn[128] = "", p[PATH_CAP];
	if (!ui_edit_line("Nome da pasta nova", nn, sizeof(nn), "Escreva o nome e carregue em Enter. Acento grave: cancelar.") ||
	    !nn[0])
		return -1;
	if (!fs_name_ok(nn)) {
		snprintf(msg, cap, "Nome inválido.");
		return -1;
	}
	full_path(nn, p, sizeof(p));
	if (mkdir(p, 0775) != 0) {
		snprintf(msg, cap, "Não foi possível criar a pasta. Talvez já exista.");
		return -1;
	}
	snprintf(msg, cap, "Pasta criada: %.100s.", nn);
	load();
	return find_name(nn);
}

static int act_clean(int k, char *msg, size_t cap)
{
	char p[PATH_CAP];
	if (k >= 0)
		full_path(name_of(k), p, sizeof(p));
	else
		full_path(NULL, p, sizeof(p));
	ui_message("A limpar...", true);
	int n = fs_clean_mac(p);
	snprintf(msg, cap, n ? "Apagados %d ficheiros escondidos do Mac." : "Não havia ficheiros escondidos do Mac.", n);
	return -2;
}

/* ---------------- menu de acções ---------------- */

static int s_menu[10], s_nmenu;

static const char *act_name(int a)
{
	switch (a) {
	case ACT_INFO: return "Informação";
	case ACT_RENAME: return "Mudar o nome";
	case ACT_COPY: return "Copiar";
	case ACT_CUT: return "Cortar, para mover";
	case ACT_PASTE: return s_clip_cut ? "Mover para aqui" : "Colar aqui";
	case ACT_DELETE: return "Apagar";
	case ACT_NEWDIR: return "Nova pasta aqui";
	case ACT_CLEAN: return "Apagar os ficheiros escondidos do Mac";
	case ACT_UNMARK: return "Desmarcar tudo";
	default: return "";
	}
}

static void menu_label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	snprintf(b, cap, "%s", act_name(s_menu[i]));
}

static int actions_menu(int k)
{
	s_nmenu = 0;
	if (s_nmark) {
		s_menu[s_nmenu++] = ACT_INFO;
		s_menu[s_nmenu++] = ACT_COPY;
		s_menu[s_nmenu++] = ACT_CUT;
		s_menu[s_nmenu++] = ACT_DELETE;
		s_menu[s_nmenu++] = ACT_UNMARK;
	} else if (k >= 0) {
		s_menu[s_nmenu++] = ACT_INFO;
		s_menu[s_nmenu++] = ACT_RENAME;
		s_menu[s_nmenu++] = ACT_COPY;
		s_menu[s_nmenu++] = ACT_CUT;
		s_menu[s_nmenu++] = ACT_DELETE;
		if (s_ent[k].dir)
			s_menu[s_nmenu++] = ACT_CLEAN;
	}
	if (s_clip[0])
		s_menu[s_nmenu++] = ACT_PASTE;
	s_menu[s_nmenu++] = ACT_NEWDIR;
	if (k < 0)
		s_menu[s_nmenu++] = ACT_CLEAN;
	char title[140];
	if (s_nmark)
		snprintf(title, sizeof(title), "Acções: %d marcados", s_nmark);
	else
		snprintf(title, sizeof(title), "Acções: %.100s", k >= 0 ? name_of(k) : folder_name());
	ui_list_t l = {
		.title = title, .count = s_nmenu, .label = menu_label, .say_title = true,
		.help = "Acções. Ponto e vírgula e ponto: escolher. Enter: fazer. Acento grave: voltar.",
	};
	int r = ui_list_run(&l, 0);
	return r >= 0 ? s_menu[r] : (r == UI_GO_HOME ? -2 : ACT_NONE);
}

/* ---------------- lista ---------------- */

static list_key_t on_key(ui_list_t *l, int sel, const key_event_t *k)
{
	(void)l;
	s_act = ACT_NONE;
	bool plain = !(k->mods & (MOD_CTRL | MOD_OPT | MOD_ALT | MOD_FN));
	bool ctrl_t = (k->mods & MOD_CTRL) && !(k->mods & (MOD_OPT | MOD_ALT)) && k->base == 't';
	if ((k->base == ' ' && plain) || ctrl_t) {
		if (!s_n || !s_mark) {
			ui_bump();
			return LIST_HANDLED;
		}
		if (ctrl_t) {
			bool all = s_nmark == s_n;
			memset(s_mark, all ? 0 : 1, (size_t)s_n);
			s_nmark = all ? 0 : s_n;
			tts_say(all ? "Nada marcado." : "Tudo marcado.", true);
			if (!all)
				tts_sayf(false, "%d itens.", s_n);
			return LIST_REDRAW;
		}
		if (sel < s_nfixed) {
			ui_bump();
			tts_say("Este item não se marca.", true);
			return LIST_HANDLED;
		}
		int e = sel - s_nfixed;
		s_mark[e] = !s_mark[e];
		s_nmark += s_mark[e] ? 1 : -1;
		tts_sayf(true, "%s. %d %s.", s_mark[e] ? "Marcado" : "Desmarcado", s_nmark,
		         s_nmark == 1 ? "marcado" : "marcados");
		return LIST_REDRAW;
	}
	if (k->code == KEY_DEL && !(k->mods & (MOD_CTRL | MOD_OPT | MOD_ALT)))
		s_act = ACT_DELETE;
	else if ((k->mods & MOD_CTRL) && !(k->mods & (MOD_OPT | MOD_ALT))) {
		switch (k->base) {
		case 'a': s_act = ACT_MENU; break;
		case 'i': s_act = ACT_INFO; break;
		case 'c': s_act = ACT_COPY; break;
		case 'x': s_act = ACT_CUT; break;
		case 'v': s_act = ACT_PASTE; break;
		case 'r': s_act = ACT_RENAME; break;
		case 'n': s_act = ACT_NEWDIR; break;
		default: break;
		}
	}
	if (s_act == ACT_NONE)
		return LIST_IGNORED;
	/* acções sobre um ficheiro precisam de um ficheiro escolhido */
	bool on_entry = sel >= s_nfixed || s_nmark;
	if (s_act == ACT_RENAME && s_nmark && sel < s_nfixed) {
		ui_bump();
		tts_say("Para mudar o nome, escolha um item.", true);
		s_act = ACT_NONE;
		return LIST_HANDLED;
	}
	if (!on_entry && s_act != ACT_PASTE && s_act != ACT_NEWDIR && s_act != ACT_MENU) {
		ui_bump();
		tts_say("Escolha primeiro um ficheiro ou uma pasta.", true);
		s_act = ACT_NONE;
		return LIST_HANDLED;
	}
	return LIST_SELECT;
}

static const char *HELP =
	"Ficheiros do cartão. Ponto e vírgula e ponto: anterior e seguinte. Uma letra salta pela inicial. "
	"Enter: abre a pasta; num ficheiro, mostra as acções. Acento grave: pasta de cima. "
	"Control A: acções. Control I: informação. Control C: copiar. Control X: cortar. Control V: colar. "
	"Control R: mudar o nome. Control N: nova pasta. Fn e apagar: apagar. "
	"Espaço: marca ou desmarca. Control T: marcar tudo ou desmarcar tudo. "
	"Com itens marcados, copiar, cortar, apagar e informação aplicam-se a todos. "
	"Na pasta principal, os primeiros itens são a partilha por Wi-Fi e a ligação ao computador como pen USB.";

void app_files(void)
{
	s_cwd[0] = 0;
	int sel = 0;
	char msg[260] = "", title[140];
	bool fresh = true;
	load();
	for (;;) {
		snprintf(title, sizeof(title), "%s", s_cwd[0] ? folder_name() : "Ficheiros");
		char intro[300] = "";
		if (fresh)
			snprintf(intro, sizeof(intro), "%s, %d %s.", s_cwd[0] ? folder_name() : "Ficheiros", s_n,
			         s_n == 1 ? "item" : "itens");
		if (msg[0]) {
			size_t n = strlen(intro);
			snprintf(intro + n, sizeof(intro) - n, "%s%s", n ? " " : "", msg);
		}
		msg[0] = 0;
		ui_list_t l = {
			.title = title, .count = s_nfixed + s_n, .label = label, .on_key = on_key, .help = HELP,
			.say_first = intro,
		};
		s_act = ACT_NONE;
		int r = ui_list_run(&l, sel);
		fresh = false;
		if (r == UI_GO_HOME)
			break;
		if (r == UI_BACK) {
			if (!s_cwd[0])
				break;
			char *s = strrchr(s_cwd, '/');
			char came[130];
			snprintf(came, sizeof(came), "%s", s + 1);
			*s = 0;
			load();
			sel = find_name(came);
			fresh = true;
			continue;
		}
		sel = r;
		int k = r - s_nfixed; /* entrada, ou negativo para os itens fixos */
		int act = s_act;
		if (act == ACT_NONE) {
			/* Enter */
			if (k < 0) {
				int x = s_fixed[r];
				if (x == X_SHARE) {
					/* libertar a lista antes do Wi-Fi: o que o Wi-Fi deixa
					 * reservado não fica a partir o maior bloco livre */
					free(s_ent);
					free(s_pool);
					free(s_mark);
					s_ent = NULL;
					s_pool = NULL;
					s_mark = NULL;
					wifi_share_menu();
					if (ui_take_home_request())
						break;
					load();
				} else if (x == X_USB) {
					usb_disk_run(); /* só volta se não chegar a ligar */
					load();
				} else if (x == X_SPACE) {
					space_text(msg, sizeof(msg));
				} else if (x == X_PASTE) {
					act = ACT_PASTE;
				}
				if (act == ACT_NONE)
					continue;
			} else if (s_ent[k].dir) {
				size_t n = strlen(s_cwd);
				if (n + 1 + strlen(name_of(k)) >= sizeof(s_cwd)) {
					snprintf(msg, sizeof(msg), "Caminho demasiado comprido.");
					continue;
				}
				snprintf(s_cwd + n, sizeof(s_cwd) - n, "/%s", name_of(k));
				load();
				sel = 0;
				fresh = true;
				continue;
			} else {
				act = ACT_MENU;
			}
		}
		if (act == ACT_MENU) {
			act = actions_menu(k >= 0 ? k : -1);
			if (act == -2)
				break;
		}
		int nsel = -1, fixed_before = s_nfixed;
		switch (act) {
		case ACT_INFO:
			if (s_nmark)
				marks_info(msg, sizeof(msg));
			else
				act_info(k, msg, sizeof(msg));
			break;
		case ACT_UNMARK:
			memset(s_mark, 0, MAX_ENT);
			s_nmark = 0;
			snprintf(msg, sizeof(msg), "Nada marcado.");
			break;
		case ACT_RENAME: nsel = act_rename(k, msg, sizeof(msg)); break;
		case ACT_COPY: act_clip(k, false, msg, sizeof(msg)); break;
		case ACT_CUT: act_clip(k, true, msg, sizeof(msg)); load(); break;
		case ACT_PASTE: nsel = act_paste(msg, sizeof(msg)); break;
		case ACT_DELETE: nsel = act_delete(k, msg, sizeof(msg)); break;
		case ACT_NEWDIR: nsel = act_newdir(msg, sizeof(msg)); break;
		case ACT_CLEAN: nsel = act_clean(k, msg, sizeof(msg)); break;
		default: break;
		}
		if (ui_take_home_request())
			break;
		if (act == ACT_COPY)
			load(); /* aparece "Colar aqui" */
		if (nsel >= 0)
			sel = nsel;
		else if (k >= 0)
			sel = k + s_nfixed; /* a mesma posição, mesmo que os itens fixos tenham mudado */
		else
			sel += s_nfixed - fixed_before;
		if (sel >= s_nfixed + s_n)
			sel = s_nfixed + s_n - 1;
		if (sel < 0)
			sel = 0;
	}
	free(s_ent);
	free(s_pool);
	free(s_mark);
	s_ent = NULL;
	s_pool = NULL;
	s_mark = NULL;
	ESP_LOGI("ficheiros", "à saída: heap livre %u, maior bloco %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
	         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
}
