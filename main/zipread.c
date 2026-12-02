#include "zipread.h"
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

uint32_t zip_hash(const char *s, size_t n)
{
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < n; i++) {
		h ^= (uint8_t)s[i];
		h *= 16777619u;
	}
	return h;
}

bool zip_open(zip_t *z, FILE *f)
{
	memset(z, 0, sizeof(*z));
	z->f = f;
	if (fseek(f, 0, SEEK_END) != 0)
		return false;
	z->size = ftell(f);
	if (z->size < 22)
		return false;
	/* o fim do directório central está nos últimos 22 + 65535 bytes */
	uint8_t b[512 + 3];
	long lo = z->size - 22 - 65535;
	if (lo < 0) lo = 0;
	long pos = z->size;
	while (pos > lo) {
		long start = pos - 512;
		if (start < lo) start = lo;
		size_t n = (size_t)(pos - start);
		/* 3 bytes de sobreposição para assinaturas entre blocos */
		size_t extra = (size_t)(pos + 3 <= z->size ? 3 : z->size - pos);
		if (fseek(f, start, SEEK_SET) != 0 || fread(b, 1, n + extra, f) != n + extra)
			return false;
		for (long i = (long)(n + extra) - 4; i >= 0; i--) {
			if (b[i] == 'P' && b[i + 1] == 'K' && b[i + 2] == 5 && b[i + 3] == 6) {
				long at = start + i;
				if (at + 22 > z->size)
					continue;
				uint8_t e[22];
				if (fseek(f, at, SEEK_SET) != 0 || fread(e, 1, 22, f) != 22)
					return false;
				z->count = rd16(e + 10);
				z->cd_size = rd32(e + 12);
				z->cd_off = rd32(e + 16);
				if ((long)z->cd_off + (long)z->cd_size > at)
					return false;
				return true;
			}
		}
		pos = start;
	}
	return false;
}

bool zip_foreach(zip_t *z, zip_iter_fn fn, void *ctx)
{
	uint8_t h[46];
	char name[260];
	long pos = z->cd_off;
	for (uint32_t i = 0; i < z->count; i++) {
		if (fseek(z->f, pos, SEEK_SET) != 0 || fread(h, 1, 46, z->f) != 46)
			return false;
		if (rd32(h) != 0x02014b50)
			return false;
		size_t nlen = rd16(h + 28), xlen = rd16(h + 30), clen = rd16(h + 32);
		size_t keep = nlen < sizeof(name) ? nlen : sizeof(name) - 1;
		if (fread(name, 1, keep, z->f) != keep)
			return false;
		name[keep] = 0;
		zip_entry_t e = {
			.off = rd32(h + 42), .csize = rd32(h + 20), .usize = rd32(h + 24),
			.method = rd16(h + 10), .flags = rd16(h + 8),
		};
		if (nlen == keep && !fn(ctx, name, nlen, &e))
			return true;
		pos += 46 + (long)(nlen + xlen + clen);
	}
	return true;
}

typedef struct {
	const char *name;
	size_t len;
	zip_entry_t *e;
	bool found;
} find_t;

static bool find_cb(void *ctx, const char *name, size_t nlen, const zip_entry_t *e)
{
	find_t *f = ctx;
	if (nlen == f->len && memcmp(name, f->name, nlen) == 0) {
		*f->e = *e;
		f->found = true;
		return false;
	}
	return true;
}

bool zip_find(zip_t *z, const char *name, zip_entry_t *e)
{
	find_t f = { name, strlen(name), e, false };
	zip_foreach(z, find_cb, &f);
	return f.found;
}

typedef struct {
	FILE *f;
	uint32_t left;
} zrd_t;

static size_t zread(void *ctx, uint8_t *buf, size_t cap)
{
	zrd_t *r = ctx;
	if (cap > r->left) cap = r->left;
	size_t n = fread(buf, 1, cap, r->f);
	r->left -= (uint32_t)n;
	return n;
}

int zip_extract(zip_t *z, const zip_entry_t *e, inflate_t *s, inf_write_fn wr, void *wctx)
{
	if (e->flags & 1)
		return ZIP_ERR_ENCRYPTED;
	if (e->method != 0 && e->method != 8)
		return ZIP_ERR_METHOD;
	uint8_t h[30];
	if (fseek(z->f, e->off, SEEK_SET) != 0 || fread(h, 1, 30, z->f) != 30)
		return ZIP_ERR_IO;
	if (rd32(h) != 0x04034b50)
		return ZIP_ERR_FORMAT;
	long data = (long)e->off + 30 + rd16(h + 26) + rd16(h + 28);
	if (data + (long)e->csize > z->size)
		return ZIP_ERR_FORMAT;
	if (fseek(z->f, data, SEEK_SET) != 0)
		return ZIP_ERR_IO;
	zrd_t r = { z->f, e->csize };
	if (e->method == 0) {
		uint32_t left = e->csize;
		while (left) {
			size_t n = zread(&r, s->in, sizeof(s->in));
			if (!n)
				return ZIP_ERR_IO;
			left -= (uint32_t)n;
			if (!wr(wctx, s->in, n))
				return INF_STOPPED;
		}
		return ZIP_OK;
	}
	int err = inflate_run(s, zread, &r, wr, wctx);
	return err == INF_OK ? ZIP_OK : err;
}
