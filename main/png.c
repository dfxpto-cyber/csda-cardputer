/*
 * Leitor de PNG (ver png.h). O IDAT passa pelo inflate próprio do projecto
 * (inflate.c, janela de 32 KB em blocos); as linhas desfiltram-se uma a uma
 * e reduzem-se pelo vizinho mais próximo. Só se guardam duas linhas da
 * imagem original.
 */
#include "png.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "inflate.h"

#define MAX_ROWBYTES 6144 /* 1536 pixels RGBA de 8 bits, ou 2048 RGB */

typedef struct {
	FILE *f;
	uint32_t idat_left; /* bytes por ler do IDAT actual */
	bool idat_done;
	/* imagem */
	uint32_t w, h;
	uint8_t depth, ctype, bpp; /* bpp: bytes por pixel (mínimo 1) para os filtros */
	uint32_t rowbytes;
	uint8_t pal[256][3];
	uint8_t trns_a[256];
	int npal;
	bool trns;
	uint16_t trns_gray, trns_r, trns_g, trns_b;
	/* linhas */
	uint8_t *cur, *prev;
	uint32_t pos;     /* bytes da linha actual já recebidos (o 1.º é o filtro) */
	uint32_t y;       /* linha da imagem original */
	/* saída */
	int ow, oh, oy;   /* próxima linha de saída */
	uint16_t *out;
	uint8_t ft; /* filtro da linha actual */
	png_row_fn row;
	void *ctx;
	bool stopped;
} png_t;

static uint32_t be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool rd(FILE *f, void *b, size_t n)
{
	return fread(b, 1, n, f) == n;
}

/* Lê o cabeçalho e os blocos até ao primeiro IDAT. */
static int header(png_t *p)
{
	static const uint8_t SIG[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
	uint8_t b[13];
	if (!rd(p->f, b, 8) || memcmp(b, SIG, 8))
		return PNG_ERR_FORMAT;
	for (;;) {
		uint8_t ch[8];
		if (!rd(p->f, ch, 8))
			return PNG_ERR_FORMAT;
		uint32_t len = be32(ch);
		const char *type = (const char *)ch + 4;
		if (len > 0x7FFFFFFF)
			return PNG_ERR_FORMAT;
		if (!memcmp(type, "IHDR", 4)) {
			if (len != 13 || !rd(p->f, b, 13))
				return PNG_ERR_FORMAT;
			p->w = be32(b);
			p->h = be32(b + 4);
			p->depth = b[8];
			p->ctype = b[9];
			if (b[12])
				return PNG_ERR_INTERLACE;
			if (!p->w || !p->h || p->w > 20000 || p->h > 20000 || b[10] || b[11])
				return PNG_ERR_FORMAT;
			int ch_n;
			switch (p->ctype) {
			case 0: ch_n = 1; break;
			case 2: ch_n = 3; break;
			case 3: ch_n = 1; break;
			case 4: ch_n = 2; break;
			case 6: ch_n = 4; break;
			default: return PNG_ERR_FORMAT;
			}
			int d = p->depth;
			bool ok = d == 8 || (d == 16 && p->ctype != 3) ||
			          ((d == 1 || d == 2 || d == 4) && (p->ctype == 0 || p->ctype == 3));
			if (!ok)
				return PNG_ERR_FORMAT;
			uint32_t bits = (uint32_t)ch_n * (uint32_t)d;
			p->bpp = (uint8_t)(bits < 8 ? 1 : bits / 8);
			uint64_t rb = ((uint64_t)p->w * bits + 7) / 8;
			if (rb > MAX_ROWBYTES)
				return PNG_ERR_TOO_BIG;
			p->rowbytes = (uint32_t)rb;
			if (fseek(p->f, 4, SEEK_CUR))
				return PNG_ERR_FORMAT;
			continue;
		}
		if (!p->w)
			return PNG_ERR_FORMAT; /* IHDR tem de ser o primeiro */
		if (!memcmp(type, "PLTE", 4) && len <= 768 && len % 3 == 0) {
			if (!rd(p->f, p->pal, len))
				return PNG_ERR_FORMAT;
			p->npal = (int)(len / 3);
		} else if (!memcmp(type, "tRNS", 4) && len <= 256) {
			uint8_t t[256];
			if (!rd(p->f, t, len))
				return PNG_ERR_FORMAT;
			p->trns = true;
			if (p->ctype == 3) {
				memset(p->trns_a, 255, sizeof(p->trns_a)); /* as que faltam são opacas */
				memcpy(p->trns_a, t, len);
			} else if (p->ctype == 0 && len >= 2) {
				p->trns_gray = (uint16_t)(t[0] << 8 | t[1]);
			} else if (p->ctype == 2 && len >= 6) {
				p->trns_r = (uint16_t)(t[0] << 8 | t[1]);
				p->trns_g = (uint16_t)(t[2] << 8 | t[3]);
				p->trns_b = (uint16_t)(t[4] << 8 | t[5]);
			} else {
				p->trns = false;
			}
		} else if (!memcmp(type, "IDAT", 4)) {
			p->idat_left = len;
			return PNG_OK;
		} else if (!memcmp(type, "IEND", 4)) {
			return PNG_ERR_FORMAT;
		} else {
			if (fseek(p->f, (long)len, SEEK_CUR))
				return PNG_ERR_FORMAT;
		}
		if (fseek(p->f, 4, SEEK_CUR)) /* CRC */
			return PNG_ERR_FORMAT;
	}
}

/* Leitor para o inflate: os dados dos IDAT seguidos. */
static size_t idat_read(void *ctx, uint8_t *buf, size_t cap)
{
	png_t *p = ctx;
	while (!p->idat_left && !p->idat_done) {
		uint8_t ch[12];
		/* CRC do bloco anterior + cabeçalho do seguinte */
		if (!rd(p->f, ch, 12) || memcmp(ch + 8, "IDAT", 4)) {
			p->idat_done = true;
			return 0;
		}
		p->idat_left = be32(ch + 4);
	}
	if (!p->idat_left)
		return 0;
	size_t n = cap < p->idat_left ? cap : p->idat_left;
	n = fread(buf, 1, n, p->f);
	p->idat_left -= (uint32_t)n;
	if (!n)
		p->idat_done = true;
	return n;
}

static uint8_t paeth(int a, int b, int c)
{
	int pp = a + b - c, pa = abs(pp - a), pb = abs(pp - b), pc = abs(pp - c);
	return (uint8_t)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

static bool unfilter(png_t *p, uint8_t ft)
{
	uint8_t *c = p->cur, *u = p->prev;
	uint32_t n = p->rowbytes, bpp = p->bpp;
	switch (ft) {
	case 0: break;
	case 1: for (uint32_t i = bpp; i < n; i++) c[i] = (uint8_t)(c[i] + c[i - bpp]); break;
	case 2: for (uint32_t i = 0; i < n; i++) c[i] = (uint8_t)(c[i] + u[i]); break;
	case 3:
		for (uint32_t i = 0; i < n; i++)
			c[i] = (uint8_t)(c[i] + (((i >= bpp ? c[i - bpp] : 0) + u[i]) >> 1));
		break;
	case 4:
		for (uint32_t i = 0; i < n; i++)
			c[i] = (uint8_t)(c[i] + paeth(i >= bpp ? c[i - bpp] : 0, u[i], i >= bpp ? u[i - bpp] : 0));
		break;
	default: return false;
	}
	return true;
}

/* Cor do pixel x da linha actual, em 8 bits por canal (misturada com preto). */
static void pixel(const png_t *p, uint32_t x, uint8_t *r, uint8_t *g, uint8_t *b)
{
	const uint8_t *c = p->cur;
	int d = p->depth;
	uint32_t a = 255;
	switch (p->ctype) {
	case 0:
	case 3: {
		uint32_t v;
		if (d == 16) {
			v = (uint32_t)(c[x * 2] << 8 | c[x * 2 + 1]);
		} else if (d == 8) {
			v = c[x];
		} else {
			uint32_t bit = x * (uint32_t)d;
			v = (c[bit / 8] >> (8 - d - bit % 8)) & ((1u << d) - 1);
		}
		if (p->ctype == 3) {
			if ((int)v < p->npal) {
				*r = p->pal[v][0];
				*g = p->pal[v][1];
				*b = p->pal[v][2];
			} else {
				*r = *g = *b = 0;
			}
			if (p->trns)
				a = p->trns_a[v & 255];
			if ((int)v >= p->npal)
				a = 0;
		} else {
			if (p->trns && v == p->trns_gray)
				a = 0;
			uint8_t gr = d == 16 ? (uint8_t)(v >> 8) : (uint8_t)(v * 255 / ((1u << d) - 1));
			*r = *g = *b = gr;
		}
		break;
	}
	case 2:
		if (d == 16) {
			const uint8_t *q = c + x * 6;
			*r = q[0]; *g = q[2]; *b = q[4];
			if (p->trns && (q[0] << 8 | q[1]) == p->trns_r && (q[2] << 8 | q[3]) == p->trns_g &&
			    (q[4] << 8 | q[5]) == p->trns_b)
				a = 0;
		} else {
			const uint8_t *q = c + x * 3;
			*r = q[0]; *g = q[1]; *b = q[2];
			if (p->trns && q[0] == p->trns_r && q[1] == p->trns_g && q[2] == p->trns_b)
				a = 0;
		}
		break;
	case 4:
		if (d == 16) {
			*r = *g = *b = c[x * 4];
			a = c[x * 4 + 2];
		} else {
			*r = *g = *b = c[x * 2];
			a = c[x * 2 + 1];
		}
		break;
	default: /* 6 */
		if (d == 16) {
			const uint8_t *q = c + x * 8;
			*r = q[0]; *g = q[2]; *b = q[4]; a = q[6];
		} else {
			const uint8_t *q = c + x * 4;
			*r = q[0]; *g = q[1]; *b = q[2]; a = q[3];
		}
		break;
	}
	if (a != 255) {
		*r = (uint8_t)(*r * a / 255);
		*g = (uint8_t)(*g * a / 255);
		*b = (uint8_t)(*b * a / 255);
	}
}

/* Linha completa da imagem original: entrega as linhas de saída que lhe
 * correspondem (vizinho mais próximo). */
static bool emit(png_t *p)
{
	while (p->oy < p->oh) {
		uint32_t sy = (uint32_t)((uint64_t)p->oy * p->h / (uint32_t)p->oh);
		if (sy != p->y)
			break;
		for (int ox = 0; ox < p->ow; ox++) {
			uint32_t sx = (uint32_t)(((uint64_t)ox * p->w + p->w / (uint32_t)p->ow / 2) / (uint32_t)p->ow);
			if (sx >= p->w)
				sx = p->w - 1;
			uint8_t r, g, b;
			pixel(p, sx, &r, &g, &b);
			p->out[ox] = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
		}
		if (!p->row(p->ctx, p->oy, p->out, p->ow)) {
			p->stopped = true;
			return false;
		}
		p->oy++;
	}
	return true;
}

/* Escritor do inflate: junta os bytes em linhas. */
static bool idat_write(void *ctx, const uint8_t *d, size_t n)
{
	png_t *p = ctx;
	while (n) {
		if (p->y >= p->h)
			return true; /* dados a mais: ignora-se */
		if (p->pos == 0) {
			p->ft = *d++;
			n--;
			p->pos = 1;
			continue;
		}
		uint32_t need = p->rowbytes - (p->pos - 1);
		uint32_t k = n < need ? (uint32_t)n : need;
		memcpy(p->cur + (p->pos - 1), d, k);
		p->pos += k;
		d += k;
		n -= k;
		if (p->pos - 1 == p->rowbytes) {
			if (!unfilter(p, p->ft))
				return false;
			if (!emit(p))
				return false;
			uint8_t *t = p->prev;
			p->prev = p->cur;
			p->cur = t;
			p->pos = 0;
			p->y++;
			if (p->oy >= p->oh)
				return false; /* já se tem tudo */
		}
	}
	return true;
}

int png_size(const char *path, int *w, int *h)
{
	png_t *p = calloc(1, sizeof(png_t));
	if (!p)
		return PNG_ERR_MEMORY;
	p->f = fopen(path, "rb");
	int r = p->f ? header(p) : PNG_ERR_OPEN;
	if (r == PNG_OK || r == PNG_ERR_TOO_BIG || r == PNG_ERR_INTERLACE) {
		*w = (int)p->w;
		*h = (int)p->h;
	}
	if (p->f)
		fclose(p->f);
	free(p);
	return r;
}

int png_decode(const char *path, int maxw, int maxh, png_row_fn row, void *ctx, int *ow, int *oh)
{
	png_t *p = calloc(1, sizeof(png_t));
	if (!p)
		return PNG_ERR_MEMORY;
	int r = PNG_OK;
	inflate_t *z = NULL;
	p->f = fopen(path, "rb");
	if (!p->f) {
		r = PNG_ERR_OPEN;
		goto out;
	}
	if ((r = header(p)) != PNG_OK)
		goto out;
	/* tamanho de saída: cabe em maxw x maxh, sem aumentar */
	uint64_t w = p->w, h = p->h;
	if (w > (uint64_t)maxw) {
		h = h * (uint64_t)maxw / w;
		w = (uint64_t)maxw;
	}
	if (h > (uint64_t)maxh) {
		w = w * (uint64_t)maxh / h;
		h = (uint64_t)maxh;
	}
	p->ow = w ? (int)w : 1;
	p->oh = h ? (int)h : 1;
	if (ow) *ow = p->ow;
	if (oh) *oh = p->oh;
	p->cur = calloc(1, p->rowbytes);
	p->prev = calloc(1, p->rowbytes);
	p->out = malloc((size_t)p->ow * sizeof(uint16_t));
	/* a janela nunca precisa de ser maior do que a imagem descomprimida */
	z = inflate_new_cap((size_t)p->h * (p->rowbytes + 1));
	if (!p->cur || !p->prev || !p->out || !z) {
		r = PNG_ERR_MEMORY;
		goto out;
	}
	p->row = row;
	p->ctx = ctx;
	int zr = inflate_zlib(z, idat_read, p, idat_write, p);
	if (p->stopped)
		r = PNG_ERR_STOPPED;
	else if (p->oy < p->oh)
		r = zr < 0 || p->y < p->h ? PNG_ERR_FORMAT : PNG_OK;
	else
		r = PNG_OK;
out:
	if (z)
		inflate_free(z);
	if (p->f)
		fclose(p->f);
	free(p->cur);
	free(p->prev);
	free(p->out);
	free(p);
	return r;
}

const char *png_error_text(int err)
{
	switch (err) {
	case PNG_OK: return "";
	case PNG_ERR_OPEN: return "o ficheiro da imagem não abre";
	case PNG_ERR_INTERLACE: return "a imagem está gravada com entrelaçamento; grave-a outra vez sem essa opção";
	case PNG_ERR_TOO_BIG: return "a imagem é larga de mais; use até 1500 pontos de largura, de preferência 240 ou 480";
	case PNG_ERR_MEMORY: return "não há memória para a imagem";
	case PNG_ERR_STOPPED: return "";
	default: return "a imagem não é um PNG válido";
	}
}
