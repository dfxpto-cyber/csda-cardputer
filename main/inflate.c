/*
 * Descompressão DEFLATE em fluxo (segue a estrutura do "puff" de Mark Adler,
 * descodificação de Huffman canónica bit a bit), com saída por uma janela
 * circular de 32 KB que é despejada no escritor quando enche.
 */
#include "inflate.h"
#include <stdlib.h>
#include <string.h>

#define MAXBITS 15

typedef struct {
	short *count;
	short *symbol;
} huff_t;

static int getbyte(inflate_t *s)
{
	if (s->in_p >= s->in_n) {
		s->in_n = s->rd(s->rctx, s->in, sizeof(s->in));
		s->in_p = 0;
		s->in_total += s->in_n;
		if (s->in_n == 0)
			return -1;
	}
	return s->in[s->in_p++];
}

/* Lê n bits (n <= 16); devolve -1 se os dados acabarem. */
static int bits(inflate_t *s, int n)
{
	while (s->bitcnt < n) {
		int b = getbyte(s);
		if (b < 0)
			return -1;
		s->bitbuf |= (uint32_t)b << s->bitcnt;
		s->bitcnt += 8;
	}
	int v = (int)(s->bitbuf & ((1u << n) - 1));
	s->bitbuf >>= n;
	s->bitcnt -= n;
	return v;
}

#define WIN(s, i) ((s)->win[(i) >> INF_CHUNK_BITS][(i) & (INF_CHUNK - 1)])

/* Despeja o que falta do bloco actual (wflush e wpos estão no mesmo bloco). */
static void flush(inflate_t *s)
{
	if (s->wpos > s->wflush && !s->stop) {
		if (!s->wr(s->wctx, &WIN(s, s->wflush), s->wpos - s->wflush))
			s->stop = true;
	}
	s->wflush = s->wpos;
}

static inline void put(inflate_t *s, uint8_t c)
{
	if (s->wpos >= s->wcap) {
		s->stop = true; /* janela reduzida e saída a mais: pára */
		return;
	}
	WIN(s, s->wpos) = c;
	s->wpos++;
	s->out_total++;
	if ((s->wpos & (INF_CHUNK - 1)) == 0) {
		flush(s);
		if (s->wpos == INF_WIN) {
			s->wpos = 0;
			s->wflush = 0;
		}
	}
}

inflate_t *inflate_new(void)
{
	return inflate_new_cap(INF_WIN);
}

inflate_t *inflate_new_cap(size_t max_out)
{
	inflate_t *s = calloc(1, sizeof(*s));
	if (!s)
		return NULL;
	int n = max_out >= INF_WIN ? INF_CHUNKS : (int)((max_out + INF_CHUNK - 1) / INF_CHUNK);
	if (n < 1)
		n = 1;
	s->wcap = (size_t)n * INF_CHUNK;
	for (int i = 0; i < n; i++) {
		if (!(s->win[i] = malloc(INF_CHUNK))) {
			inflate_free(s);
			return NULL;
		}
	}
	return s;
}

void inflate_free(inflate_t *s)
{
	if (!s)
		return;
	for (int i = 0; i < INF_CHUNKS; i++)
		free(s->win[i]);
	free(s);
}

/* Descodifica um símbolo; -1 dados acabaram, -2 código inválido. */
static int decode(inflate_t *s, const huff_t *h)
{
	int code = 0, first = 0, index = 0;
	for (int len = 1; len <= MAXBITS; len++) {
		int b = bits(s, 1);
		if (b < 0)
			return -1;
		code |= b;
		int count = h->count[len];
		if (code - count < first)
			return h->symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	return -2;
}

/* Constrói a tabela; devolve 0 completa, >0 incompleta, <0 inválida. */
static int construct(huff_t *h, const short *length, int n)
{
	short offs[MAXBITS + 1];
	for (int len = 0; len <= MAXBITS; len++)
		h->count[len] = 0;
	for (int sym = 0; sym < n; sym++)
		h->count[length[sym]]++;
	if (h->count[0] == n)
		return 0;
	int left = 1;
	for (int len = 1; len <= MAXBITS; len++) {
		left <<= 1;
		left -= h->count[len];
		if (left < 0)
			return left;
	}
	offs[1] = 0;
	for (int len = 1; len < MAXBITS; len++)
		offs[len + 1] = offs[len] + h->count[len];
	for (int sym = 0; sym < n; sym++)
		if (length[sym] != 0)
			h->symbol[offs[length[sym]]++] = (short)sym;
	return left;
}

static const short LBASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const short LEXT[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
                                3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const short DBASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
                                 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145,
                                 8193, 12289, 16385, 24577 };
static const short DEXT[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
                                7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static int codes(inflate_t *s, const huff_t *lc, const huff_t *dc)
{
	for (;;) {
		if (s->stop)
			return INF_STOPPED;
		int sym = decode(s, lc);
		if (sym == -1)
			return INF_ERR_EOF;
		if (sym < 0)
			return INF_ERR_DATA;
		if (sym < 256) {
			put(s, (uint8_t)sym);
		} else if (sym == 256) {
			return INF_OK;
		} else {
			sym -= 257;
			if (sym >= 29)
				return INF_ERR_DATA;
			int e = bits(s, LEXT[sym]);
			if (e < 0)
				return INF_ERR_EOF;
			int len = LBASE[sym] + e;
			int ds = decode(s, dc);
			if (ds == -1)
				return INF_ERR_EOF;
			if (ds < 0 || ds >= 30)
				return INF_ERR_DATA;
			e = bits(s, DEXT[ds]);
			if (e < 0)
				return INF_ERR_EOF;
			uint32_t dist = (uint32_t)(DBASE[ds] + e);
			if (dist > s->out_total || dist > INF_WIN)
				return INF_ERR_DATA;
			size_t from = (s->wpos + INF_WIN - dist) & (INF_WIN - 1);
			/* com a janela reduzida, put() pára quando a janela enche; a cópia
			 * tem de parar também, senão "from" passa do último bloco reservado */
			while (len-- && !s->stop) {
				uint8_t c = WIN(s, from);
				from = (from + 1) & (INF_WIN - 1);
				put(s, c);
			}
		}
	}
}

static int stored(inflate_t *s)
{
	s->bitbuf = 0;
	s->bitcnt = 0;
	int a = getbyte(s), b = getbyte(s), c = getbyte(s), d = getbyte(s);
	if (d < 0)
		return INF_ERR_EOF;
	unsigned len = (unsigned)a | ((unsigned)b << 8);
	unsigned nlen = (unsigned)c | ((unsigned)d << 8);
	if (len != (~nlen & 0xffff))
		return INF_ERR_DATA;
	while (len--) {
		if (s->stop)
			return INF_STOPPED;
		int x = getbyte(s);
		if (x < 0)
			return INF_ERR_EOF;
		put(s, (uint8_t)x);
	}
	return INF_OK;
}

static int fixed(inflate_t *s)
{
	short lengths[288];
	huff_t lc = { s->lencnt, s->lensym }, dc = { s->distcnt, s->distsym };
	int sym = 0;
	for (; sym < 144; sym++) lengths[sym] = 8;
	for (; sym < 256; sym++) lengths[sym] = 9;
	for (; sym < 280; sym++) lengths[sym] = 7;
	for (; sym < 288; sym++) lengths[sym] = 8;
	construct(&lc, lengths, 288);
	for (sym = 0; sym < 30; sym++) lengths[sym] = 5;
	construct(&dc, lengths, 30);
	return codes(s, &lc, &dc);
}

static int dynamic(inflate_t *s)
{
	static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	short lengths[320];
	huff_t lc = { s->lencnt, s->lensym }, dc = { s->distcnt, s->distsym };
	int nlen = bits(s, 5), ndist = bits(s, 5), ncode = bits(s, 4);
	if (ncode < 0)
		return INF_ERR_EOF;
	nlen += 257;
	ndist += 1;
	ncode += 4;
	if (nlen > 286 || ndist > 30)
		return INF_ERR_DATA;
	int idx;
	for (idx = 0; idx < ncode; idx++) {
		int b = bits(s, 3);
		if (b < 0)
			return INF_ERR_EOF;
		lengths[order[idx]] = (short)b;
	}
	for (; idx < 19; idx++)
		lengths[order[idx]] = 0;
	if (construct(&lc, lengths, 19) != 0)
		return INF_ERR_DATA;
	idx = 0;
	while (idx < nlen + ndist) {
		int sym = decode(s, &lc);
		if (sym == -1)
			return INF_ERR_EOF;
		if (sym < 0)
			return INF_ERR_DATA;
		if (sym < 16) {
			lengths[idx++] = (short)sym;
		} else {
			int len = 0, rep;
			if (sym == 16) {
				if (idx == 0)
					return INF_ERR_DATA;
				len = lengths[idx - 1];
				rep = bits(s, 2);
				if (rep < 0) return INF_ERR_EOF;
				rep += 3;
			} else if (sym == 17) {
				rep = bits(s, 3);
				if (rep < 0) return INF_ERR_EOF;
				rep += 3;
			} else {
				rep = bits(s, 7);
				if (rep < 0) return INF_ERR_EOF;
				rep += 11;
			}
			if (idx + rep > nlen + ndist)
				return INF_ERR_DATA;
			while (rep--)
				lengths[idx++] = (short)len;
		}
	}
	if (lengths[256] == 0)
		return INF_ERR_DATA;
	int err = construct(&lc, lengths, nlen);
	if (err < 0 || (err > 0 && nlen - lc.count[0] != 1))
		return INF_ERR_DATA;
	err = construct(&dc, lengths + nlen, ndist);
	if (err < 0 || (err > 0 && ndist - dc.count[0] != 1))
		return INF_ERR_DATA;
	return codes(s, &lc, &dc);
}

static void reset(inflate_t *s, inf_read_fn rd, void *rctx, inf_write_fn wr, void *wctx)
{
	s->rd = rd;
	s->rctx = rctx;
	s->wr = wr;
	s->wctx = wctx;
	s->in_n = s->in_p = 0;
	s->in_total = 0;
	s->bitbuf = 0;
	s->bitcnt = 0;
	s->out_total = 0;
	s->wpos = s->wflush = 0;
	s->stop = false;
}

static int run(inflate_t *s)
{
	int last, err;
	do {
		last = bits(s, 1);
		int type = bits(s, 2);
		if (type < 0)
			return INF_ERR_EOF;
		if (type == 0)
			err = stored(s);
		else if (type == 1)
			err = fixed(s);
		else if (type == 2)
			err = dynamic(s);
		else
			err = INF_ERR_DATA;
		if (err != INF_OK)
			break;
	} while (!last);
	flush(s);
	if (err == INF_OK && s->stop)
		err = INF_STOPPED;
	return err;
}

int inflate_run(inflate_t *s, inf_read_fn rd, void *rctx, inf_write_fn wr, void *wctx)
{
	reset(s, rd, rctx, wr, wctx);
	return run(s);
}

int inflate_zlib(inflate_t *s, inf_read_fn rd, void *rctx, inf_write_fn wr, void *wctx)
{
	reset(s, rd, rctx, wr, wctx);
	int cmf = getbyte(s), flg = getbyte(s);
	if (flg < 0)
		return INF_ERR_EOF;
	if ((cmf & 0x0f) != 8 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20))
		return INF_ERR_DATA;
	return run(s);
}

uint32_t inflate_consumed(const inflate_t *s)
{
	return s->in_total - (uint32_t)(s->in_n - s->in_p) - (uint32_t)(s->bitcnt / 8);
}
