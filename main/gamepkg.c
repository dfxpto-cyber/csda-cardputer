/*
 * Pacotes de jogos em .zip (ver gamepkg.h). Código portátil (testado no PC,
 * tests/host/test_gamepkg.c).
 */
#include "gamepkg.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "fsutil.h"
#include "zipread.h"

#define MAX_ENTRIES 400
#define MAX_TOTAL (40u * 1024 * 1024)

typedef struct {
	char prefix[160];  /* pasta do jogo.txt dentro do zip ("" ou "galo/") */
	size_t plen;
	bool found;
} find_t;

static bool junk(const char *name, size_t n)
{
	/* __MACOSX/, ficheiros ._ do Mac, .DS_Store */
	if (n >= 9 && !strncmp(name, "__MACOSX/", 9))
		return true;
	const char *base = name;
	for (size_t i = 0; i < n; i++)
		if (name[i] == '/' && i + 1 < n)
			base = name + i + 1;
	size_t bl = (size_t)(name + n - base);
	return (bl >= 2 && base[0] == '.' && base[1] == '_') || (bl == 9 && !strncmp(base, ".DS_Store", 9));
}

static bool find_game(void *ctx, const char *name, size_t n, const zip_entry_t *e)
{
	(void)e;
	find_t *f = ctx;
	if (junk(name, n) || n < 8 || strncasecmp(name + n - 8, "jogo.txt", 8))
		return true;
	if (n > 8 && name[n - 9] != '/')
		return true; /* "meujogo.txt" não conta */
	size_t pl = n - 8;
	/* o mais perto da raiz ganha */
	if (!f->found || pl < f->plen) {
		if (pl >= sizeof(f->prefix))
			return true;
		memcpy(f->prefix, name, pl);
		f->prefix[pl] = 0;
		f->plen = pl;
		f->found = true;
	}
	return true;
}

typedef struct {
	zip_t *z;
	inflate_t *inf;
	const char *dest;
	const char *prefix;
	size_t plen;
	int count;
	uint64_t total;
	char *err;
	size_t errcap;
	bool failed;
} ext_t;

static bool wr_file(void *ctx, const uint8_t *p, size_t n)
{
	return fwrite(p, 1, n, (FILE *)ctx) == n;
}

/* Cria as pastas de um caminho (sem o último componente). */
static bool mkdirs(char *path)
{
	for (char *p = path + 1; *p; p++) {
		if (*p != '/')
			continue;
		*p = 0;
		int r = mkdir(path, 0775);
		*p = '/';
		if (r && errno != EEXIST)
			return false;
	}
	return true;
}

static bool extract_one(void *ctx, const char *name, size_t n, const zip_entry_t *e)
{
	ext_t *x = ctx;
	if (n <= x->plen || strncmp(name, x->prefix, x->plen) || junk(name, n) || name[n - 1] == '/')
		return true;
	const char *rel = name + x->plen;
	size_t rl = n - x->plen;
	/* nada de caminhos para fora da pasta */
	if (rel[0] == '/' || memchr(rel, '\\', rl)) {
		snprintf(x->err, x->errcap, "o pacote tem um caminho inválido");
		x->failed = true;
		return false;
	}
	for (size_t i = 0; i + 1 < rl; i++)
		if (rel[i] == '.' && rel[i + 1] == '.' && (i == 0 || rel[i - 1] == '/')) {
			snprintf(x->err, x->errcap, "o pacote tem um caminho inválido");
			x->failed = true;
			return false;
		}
	if (++x->count > MAX_ENTRIES || (x->total += e->usize) > MAX_TOTAL) {
		snprintf(x->err, x->errcap, "o pacote é grande de mais");
		x->failed = true;
		return false;
	}
	char path[320];
	int k = snprintf(path, sizeof(path), "%s/%.*s", x->dest, (int)rl, rel);
	if (k < 0 || (size_t)k >= sizeof(path) || !mkdirs(path)) {
		snprintf(x->err, x->errcap, "não foi possível criar as pastas do jogo");
		x->failed = true;
		return false;
	}
	FILE *f = fopen(path, "wb");
	if (!f) {
		snprintf(x->err, x->errcap, "não foi possível escrever no cartão");
		x->failed = true;
		return false;
	}
	int r = zip_extract(x->z, e, x->inf, wr_file, f);
	bool ok = fclose(f) == 0 && r == ZIP_OK;
	if (!ok) {
		snprintf(x->err, x->errcap, r == ZIP_ERR_ENCRYPTED ? "o pacote tem senha" : r == ZIP_ERR_METHOD
		                                ? "o pacote usa uma compressão que o aparelho não conhece"
		                                : "o pacote está estragado ou o cartão está cheio");
		x->failed = true;
		return false;
	}
	return true;
}

bool gamepkg_unzip(const char *zip_path, const char *dest, char *err, size_t errcap)
{
	FILE *f = fopen(zip_path, "rb");
	if (!f) {
		snprintf(err, errcap, "o pacote não abre");
		return false;
	}
	zip_t z;
	if (!zip_open(&z, f)) {
		fclose(f);
		snprintf(err, errcap, "o ficheiro não é um zip válido");
		return false;
	}
	find_t fd = { .found = false };
	zip_foreach(&z, find_game, &fd);
	if (!fd.found) {
		fclose(f);
		snprintf(err, errcap, "o pacote não tem o ficheiro jogo.txt");
		return false;
	}
	fs_rm_tree(dest);
	char d[300];
	snprintf(d, sizeof(d), "%s/", dest);
	if (!mkdirs(d)) {
		fclose(f);
		snprintf(err, errcap, "não foi possível criar a pasta do jogo");
		return false;
	}
	ext_t x = { &z, inflate_new(), dest, fd.prefix, fd.plen, 0, 0, err, errcap, false };
	if (!x.inf) {
		fclose(f);
		snprintf(err, errcap, "memória insuficiente");
		return false;
	}
	zip_foreach(&z, extract_one, &x);
	inflate_free(x.inf);
	fclose(f);
	if (x.failed)
		fs_rm_tree(dest);
	return !x.failed;
}

bool gamepkg_prepare(const char *games_dir, const char *zipname, char *rel, size_t relcap, char *err, size_t errcap,
                     void (*busy)(void *ctx), void *ctx)
{
	char zp[300], dest[300], mark[320], want[64], have[64] = "";
	snprintf(zp, sizeof(zp), "%s/%s", games_dir, zipname);
	size_t bl = strlen(zipname);
	if (bl > 4 && !strcasecmp(zipname + bl - 4, ".zip"))
		bl -= 4;
	snprintf(dest, sizeof(dest), "%s/" GAMEPKG_DIR "/%.*s", games_dir, (int)bl, zipname);
	snprintf(rel, relcap, GAMEPKG_DIR "/%.*s/jogo.txt", (int)bl, zipname);
	struct stat st;
	if (stat(zp, &st)) {
		snprintf(err, errcap, "o pacote não abre");
		return false;
	}
	/* já preparado, e o zip não mudou? */
	snprintf(want, sizeof(want), "%lld %lld", (long long)st.st_size, (long long)st.st_mtime);
	snprintf(mark, sizeof(mark), "%s/.origem", dest);
	FILE *f = fopen(mark, "r");
	if (f) {
		if (!fgets(have, sizeof(have), f))
			have[0] = 0;
		fclose(f);
	}
	if (!strcmp(have, want))
		return true;
	if (busy)
		busy(ctx);
	char base[300];
	snprintf(base, sizeof(base), "%s/" GAMEPKG_DIR, games_dir);
	mkdir(base, 0775);
	if (!gamepkg_unzip(zp, dest, err, errcap))
		return false;
	f = fopen(mark, "w");
	if (f) {
		fputs(want, f);
		fclose(f);
	}
	return true;
}
