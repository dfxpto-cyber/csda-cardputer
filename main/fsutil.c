/*
 * Operações de ficheiros para o gestor de ficheiros. Ver fsutil.h.
 */
#include "fsutil.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATHCAP 400
#define MAXDEPTH 16
#define BUFSZ 8192

static bool is_dot(const char *n) { return !strcmp(n, ".") || !strcmp(n, ".."); }

static bool rm_tree(const char *path, int depth)
{
	struct stat st;
	if (stat(path, &st) != 0)
		return false;
	if (!S_ISDIR(st.st_mode))
		return unlink(path) == 0;
	if (depth > MAXDEPTH)
		return false;
	DIR *d = opendir(path);
	char *child = malloc(PATHCAP);
	if (!d || !child) {
		if (d) closedir(d);
		free(child);
		return false;
	}
	bool ok = true;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (is_dot(e->d_name))
			continue;
		snprintf(child, PATHCAP, "%s/%s", path, e->d_name);
		ok &= rm_tree(child, depth + 1);
	}
	closedir(d);
	free(child);
	return rmdir(path) == 0 && ok;
}

bool fs_rm_tree(const char *path) { return rm_tree(path, 0); }

typedef struct {
	uint8_t *buf;
	uint64_t done;
	fs_prog_fn prog;
	void *ctx;
	bool cancel;
} cp_t;

static bool copy_file(cp_t *c, const char *from, const char *to)
{
	FILE *a = fopen(from, "rb");
	if (!a)
		return false;
	FILE *b = fopen(to, "wb");
	if (!b) {
		fclose(a);
		return false;
	}
	bool ok = true;
	size_t n;
	while ((n = fread(c->buf, 1, BUFSZ, a)) > 0) {
		if (fwrite(c->buf, 1, n, b) != n) {
			ok = false;
			break;
		}
		c->done += n;
		if (c->prog && !c->prog(c->done, c->ctx)) {
			c->cancel = true;
			ok = false;
			break;
		}
	}
	fclose(a);
	ok &= fclose(b) == 0;
	return ok;
}

static bool copy_tree(cp_t *c, const char *from, const char *to, int depth)
{
	struct stat st;
	if (stat(from, &st) != 0 || depth > MAXDEPTH)
		return false;
	if (!S_ISDIR(st.st_mode))
		return copy_file(c, from, to);
	if (mkdir(to, 0775) != 0 && errno != EEXIST)
		return false;
	DIR *d = opendir(from);
	char *a = malloc(2 * PATHCAP);
	if (!d || !a) {
		if (d) closedir(d);
		free(a);
		return false;
	}
	char *b = a + PATHCAP;
	bool ok = true;
	struct dirent *e;
	while (ok && (e = readdir(d))) {
		if (is_dot(e->d_name) || fs_is_mac_junk(e->d_name))
			continue;
		snprintf(a, PATHCAP, "%s/%s", from, e->d_name);
		snprintf(b, PATHCAP, "%s/%s", to, e->d_name);
		ok = copy_tree(c, a, b, depth + 1);
	}
	closedir(d);
	free(a);
	return ok;
}

bool fs_copy_tree(const char *from, const char *to, fs_prog_fn prog, void *ctx)
{
	/* nunca para dentro de si própria */
	size_t fl = strlen(from);
	if (!strncmp(to, from, fl) && (to[fl] == '/' || to[fl] == 0))
		return false;
	cp_t c = { .buf = malloc(BUFSZ), .prog = prog, .ctx = ctx };
	if (!c.buf)
		return false;
	bool ok = copy_tree(&c, from, to, 0);
	free(c.buf);
	if (!ok)
		rm_tree(to, 0);
	return ok;
}

bool fs_move(const char *from, const char *to, fs_prog_fn prog, void *ctx)
{
	size_t fl = strlen(from);
	if (!strncmp(to, from, fl) && (to[fl] == '/' || to[fl] == 0))
		return false;
	if (rename(from, to) == 0)
		return true;
	return fs_copy_tree(from, to, prog, ctx) && fs_rm_tree(from);
}

static void count(const char *path, fs_count_t *c, int depth)
{
	struct stat st;
	if (stat(path, &st) != 0)
		return;
	if (!S_ISDIR(st.st_mode)) {
		c->files++;
		c->bytes += (uint64_t)st.st_size;
		return;
	}
	if (depth > MAXDEPTH)
		return;
	DIR *d = opendir(path);
	char *child = malloc(PATHCAP);
	if (!d || !child) {
		if (d) closedir(d);
		free(child);
		return;
	}
	struct dirent *e;
	while ((e = readdir(d))) {
		if (is_dot(e->d_name) || e->d_name[0] == '.')
			continue;
		snprintf(child, PATHCAP, "%s/%s", path, e->d_name);
		if (stat(child, &st) == 0 && S_ISDIR(st.st_mode))
			c->dirs++;
		count(child, c, depth + 1);
	}
	closedir(d);
	free(child);
}

void fs_count(const char *path, fs_count_t *c)
{
	memset(c, 0, sizeof(*c));
	count(path, c, 0);
}

bool fs_is_mac_junk(const char *n)
{
	return !strncmp(n, "._", 2) || !strcmp(n, ".DS_Store") || !strcmp(n, ".fseventsd") ||
	       !strcmp(n, ".Spotlight-V100") || !strncmp(n, ".Trash", 6) || !strcmp(n, ".TemporaryItems") ||
	       !strcmp(n, ".metadata_never_index");
}

static int clean(const char *path, int depth)
{
	if (depth > MAXDEPTH)
		return 0;
	DIR *d = opendir(path);
	char *child = malloc(PATHCAP);
	if (!d || !child) {
		if (d) closedir(d);
		free(child);
		return 0;
	}
	int n = 0;
	struct dirent *e;
	struct stat st;
	while ((e = readdir(d))) {
		if (is_dot(e->d_name))
			continue;
		snprintf(child, PATHCAP, "%s/%s", path, e->d_name);
		if (fs_is_mac_junk(e->d_name)) {
			if (rm_tree(child, 0)) n++;
		} else if (e->d_name[0] != '.' && stat(child, &st) == 0 && S_ISDIR(st.st_mode)) {
			n += clean(child, depth + 1);
		}
	}
	closedir(d);
	free(child);
	return n;
}

int fs_clean_mac(const char *path) { return clean(path, 0); }

bool fs_name_ok(const char *n)
{
	size_t l = strlen(n);
	if (!l || l > 120 || n[0] == '.' || n[0] == ' ' || n[l - 1] == ' ')
		return false;
	return !strpbrk(n, "/\\:*?\"<>|");
}

void fs_size_text(uint64_t b, char *out, int cap)
{
	if (b < 1024)
		snprintf(out, cap, "%u %s", (unsigned)b, b == 1 ? "byte" : "bytes");
	else if (b < 1024 * 1024)
		snprintf(out, cap, "%u KB", (unsigned)((b + 1023) / 1024));
	else if (b < 1024ull * 1024 * 1024) {
		unsigned t = (unsigned)(b * 10 / (1024 * 1024));
		if (t % 10) snprintf(out, cap, "%u,%u MB", t / 10, t % 10);
		else snprintf(out, cap, "%u MB", t / 10);
	} else {
		unsigned t = (unsigned)(b * 10 / (1024ull * 1024 * 1024));
		if (t % 10) snprintf(out, cap, "%u,%u GB", t / 10, t % 10);
		else snprintf(out, cap, "%u GB", t / 10);
	}
}
