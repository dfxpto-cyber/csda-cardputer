/* Fontes de áudio (audiosrc.h). */
#include "audiosrc.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
static void *g_mp3_scratch;
#define MINIMP3_SCRATCH_PTR g_mp3_scratch
#include "minimp3.h"

#define IN_CAP 4096
#define PCM_MAX (MINIMP3_MAX_SAMPLES_PER_FRAME)

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t syncsafe(const uint8_t *p) { return (uint32_t)(p[0] & 0x7F) << 21 | (p[1] & 0x7F) << 14 | (p[2] & 0x7F) << 7 | (p[3] & 0x7F); }

/* ---------------- etiquetas ID3 ---------------- */

static void put_utf8(char *out, size_t cap, size_t *n, uint32_t cp)
{
	char b[4];
	size_t k;
	if (cp < 0x20) return;
	if (cp < 0x80) { b[0] = (char)cp; k = 1; }
	else if (cp < 0x800) { b[0] = (char)(0xC0 | cp >> 6); b[1] = (char)(0x80 | (cp & 0x3F)); k = 2; }
	else { b[0] = (char)(0xE0 | cp >> 12); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[2] = (char)(0x80 | (cp & 0x3F)); k = 3; }
	if (*n + k < cap) {
		memcpy(out + *n, b, k);
		*n += k;
	}
}

/* Texto de um campo ID3 (byte de codificação + texto) para UTF-8. */
static void id3_text(const uint8_t *p, size_t len, char *out, size_t cap)
{
	size_t n = 0;
	if (!len) { out[0] = 0; return; }
	int enc = p[0];
	p++;
	len--;
	if (enc == 1 || enc == 2) { /* UTF-16 com BOM / UTF-16BE */
		bool be = enc == 2;
		if (len >= 2 && p[0] == 0xFF && p[1] == 0xFE) { be = false; p += 2; len -= 2; }
		else if (len >= 2 && p[0] == 0xFE && p[1] == 0xFF) { be = true; p += 2; len -= 2; }
		for (size_t i = 0; i + 1 < len; i += 2) {
			uint32_t c = be ? (uint32_t)(p[i] << 8 | p[i + 1]) : (uint32_t)(p[i] | p[i + 1] << 8);
			if (!c) break;
			put_utf8(out, cap, &n, c);
		}
	} else if (enc == 3) { /* UTF-8 */
		for (size_t i = 0; i < len && p[i] && n + 1 < cap; i++)
			out[n++] = (char)p[i];
	} else { /* Latin-1 */
		for (size_t i = 0; i < len && p[i]; i++)
			put_utf8(out, cap, &n, p[i]);
	}
	out[n] = 0;
	/* tirar espaços no fim */
	while (n > 0 && out[n - 1] == ' ') out[--n] = 0;
}

static void id3v2_parse(asrc_t *s, const uint8_t *t, size_t len, int ver)
{
	size_t i = 0;
	size_t hsz = ver == 2 ? 6 : 10;
	while (i + hsz <= len) {
		const uint8_t *h = t + i;
		if (h[0] == 0)
			break;
		size_t fsz = ver == 2 ? (size_t)(h[3] << 16 | h[4] << 8 | h[5]) : ver == 4 ? syncsafe(h + 4) : be32(h + 4);
		if (fsz == 0 || i + hsz + fsz > len)
			break;
		const uint8_t *d = h + hsz;
		if (!memcmp(h, ver == 2 ? "TT2" : "TIT2", ver == 2 ? 3 : 4))
			id3_text(d, fsz, s->title, sizeof(s->title));
		else if (!memcmp(h, ver == 2 ? "TP1" : "TPE1", ver == 2 ? 3 : 4))
			id3_text(d, fsz, s->artist, sizeof(s->artist));
		i += hsz + fsz;
	}
}

static void id3v1_parse(asrc_t *s, const uint8_t *t)
{
	char tmp[31];
	if (!s->title[0]) {
		memcpy(tmp, t + 3, 30);
		tmp[30] = 0;
		uint8_t b[32] = { 0 };
		memcpy(b + 1, tmp, 30);
		id3_text(b, 31, s->title, sizeof(s->title));
	}
	if (!s->artist[0]) {
		uint8_t b[32] = { 0 };
		memcpy(b + 1, t + 33, 30);
		id3_text(b, 31, s->artist, sizeof(s->artist));
	}
}

/* ---------------- MP3 ---------------- */

static bool mp3_refill(asrc_t *s)
{
	long at = ftell(s->f);
	size_t room = IN_CAP - s->in_n;
	if (at < s->data_end && room) {
		size_t want = room;
		if ((long)want > s->data_end - at)
			want = (size_t)(s->data_end - at);
		s->in_n += fread(s->in + s->in_n, 1, want, s->f);
	}
	return s->in_n > 0;
}

/* Descodifica o frame seguinte para s->pcm (mono). false no fim. */
static bool mp3_next(asrc_t *s)
{
	for (int tries = 0; tries < 64; tries++) {
		if (s->in_n < IN_CAP / 2 && !mp3_refill(s))
			return false;
		mp3dec_frame_info_t info;
		int n = mp3dec_decode_frame(s->dec, s->in, (int)s->in_n, s->pcm, &info);
		size_t used = (size_t)info.frame_bytes;
		if (used == 0 && n == 0) {
			/* não há frame no que está no buffer */
			if (ftell(s->f) >= s->data_end)
				return false;
			used = s->in_n > 3 ? s->in_n - 3 : s->in_n;
		}
		if (used > s->in_n) used = s->in_n;
		memmove(s->in, s->in + used, s->in_n - used);
		s->in_n -= used;
		if (n > 0) {
			if (info.channels == 2)
				for (int i = 0; i < n; i++)
					s->pcm[i] = (int16_t)(((int)s->pcm[2 * i] + s->pcm[2 * i + 1]) / 2);
			if (info.hz && (uint32_t)info.hz != s->rate)
				s->rate = (uint32_t)info.hz; /* raro: muda a meio */
			s->pcm_n = n;
			s->pcm_p = 0;
			return true;
		}
	}
	return false;
}

bool asrc_reserve_mp3(void)
{
	if (!g_mp3_scratch)
		g_mp3_scratch = malloc(sizeof(mp3dec_scratch_t));
	return g_mp3_scratch != NULL;
}

static bool mp3_open(asrc_t *s, long start)
{
	/* o maior bloco primeiro: com a memória partida, os pequenos iam ocupar o
	 * único espaço onde os 16 KB do scratch cabem */
	if (!g_mp3_scratch)
		g_mp3_scratch = malloc(sizeof(mp3dec_scratch_t));
	s->dec = malloc(sizeof(mp3dec_t));
	s->pcm = malloc(PCM_MAX * sizeof(int16_t));
	s->in = malloc(IN_CAP);
	if (!s->dec || !s->in || !s->pcm || !g_mp3_scratch)
		return false;
	mp3dec_init(s->dec);
	fseek(s->f, start, SEEK_SET);
	s->in_n = 0;
	mp3_refill(s);
	/* primeiro frame: frequência, canais, taxa; cabeçalho Xing/Info */
	int free_fmt = 0, fsize = 0;
	int off = mp3d_find_frame(s->in, (int)s->in_n, &free_fmt, &fsize);
	if (!fsize)
		return false;
	const uint8_t *h = s->in + off;
	s->rate = (uint32_t)hdr_sample_rate_hz(h);
	s->channels = HDR_IS_MONO(h) ? 1 : 2;
	s->bitrate = hdr_bitrate_kbps(h);
	int spf = hdr_frame_samples(h);
	s->data_start = start + off;
	for (int i = 4; i + 12 < fsize && i < 64; i++) {
		const uint8_t *x = h + i;
		if (!memcmp(x, "Xing", 4) || !memcmp(x, "Info", 4)) {
			uint32_t flags = be32(x + 4);
			const uint8_t *q = x + 8;
			s->vbr = !memcmp(x, "Xing", 4);
			if (flags & 1) { s->frames = be32(q); q += 4; }
			if (flags & 2) q += 4;
			if ((flags & 4) && q + 100 <= h + fsize) {
				memcpy(s->toc, q, 100);
				s->has_toc = true;
			}
			s->data_start += fsize; /* o frame Xing não tem som */
			break;
		}
	}
	if (s->frames && s->rate)
		s->dur_ms = (uint32_t)((uint64_t)s->frames * spf * 1000 / s->rate);
	else if (s->bitrate)
		s->dur_ms = (uint32_t)((uint64_t)(s->data_end - s->data_start) * 8 / s->bitrate);
	fseek(s->f, s->data_start, SEEK_SET);
	s->in_n = 0;
	return s->rate > 0;
}

/* ---------------- WAV ---------------- */

static bool wav_open(asrc_t *s)
{
	uint8_t h[12], c[8], fmt[20];
	fseek(s->f, 0, SEEK_SET);
	if (fread(h, 1, 12, s->f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
		return false;
	int format = 0, bits = 0;
	bool got_fmt = false;
	while (fread(c, 1, 8, s->f) == 8) {
		uint32_t sz = le32(c + 4);
		long next = ftell(s->f) + (long)sz + (sz & 1);
		if (!memcmp(c, "fmt ", 4) && sz >= 16) {
			size_t k = sz < sizeof(fmt) ? sz : sizeof(fmt);
			if (fread(fmt, 1, k, s->f) != k)
				return false;
			format = le16(fmt);
			s->channels = le16(fmt + 2);
			s->rate = le32(fmt + 4);
			s->block_align = le16(fmt + 12);
			bits = le16(fmt + 14);
			if (format == 0x11 && k >= 20)
				s->spb = le16(fmt + 18);
			got_fmt = true;
		} else if (!memcmp(c, "data", 4)) {
			s->data_start = ftell(s->f);
			if (s->data_start + (long)sz < s->data_end)
				s->data_end = s->data_start + (long)sz;
			break;
		}
		fseek(s->f, next, SEEK_SET);
	}
	if (!got_fmt || !s->data_start || !s->rate || s->channels < 1 || s->channels > 2)
		return false;
	long bytes = s->data_end - s->data_start;
	if (format == 1 && bits == 16) {
		s->type = ASRC_WAV_PCM;
		s->pcm = malloc(512 * sizeof(int16_t) * 2);
		s->dur_ms = (uint32_t)((uint64_t)bytes / (2u * s->channels) * 1000 / s->rate);
	} else if (format == 0x11 && s->channels == 1 && s->block_align > 4) {
		s->type = ASRC_WAV_ADPCM;
		if (!s->spb)
			s->spb = (s->block_align - 4) * 2 + 1;
		s->pcm = malloc((size_t)s->spb * sizeof(int16_t));
		s->blk = malloc(s->block_align);
		if (!s->blk)
			return false;
		s->dur_ms = (uint32_t)((uint64_t)(bytes / s->block_align) * s->spb * 1000 / s->rate);
	} else {
		return false;
	}
	fseek(s->f, s->data_start, SEEK_SET);
	return s->pcm != NULL;
}

static bool wav_next(asrc_t *s)
{
	long at = ftell(s->f);
	if (at >= s->data_end)
		return false;
	if (s->type == ASRC_WAV_ADPCM) {
		if (at + s->block_align > s->data_end)
			return false;
		if (fread(s->blk, 1, s->block_align, s->f) != s->block_align)
			return false;
		s->pcm_n = adpcm_decode_block(s->blk, s->block_align, s->pcm);
	} else {
		size_t want = 512 * (size_t)s->channels * 2;
		if ((long)want > s->data_end - at)
			want = (size_t)(s->data_end - at);
		size_t got = fread(s->pcm, 1, want, s->f);
		int n = (int)(got / (2u * s->channels));
		if (n == 0)
			return false;
		if (s->channels == 2)
			for (int i = 0; i < n; i++)
				s->pcm[i] = (int16_t)(((int)s->pcm[2 * i] + s->pcm[2 * i + 1]) / 2);
		s->pcm_n = n;
	}
	s->pcm_p = 0;
	return s->pcm_n > 0;
}

/* ---------------- comum ---------------- */

bool asrc_open(asrc_t *s, const char *path)
{
	memset(s, 0, sizeof(*s));
	s->f = fopen(path, "rb");
	if (!s->f)
		return false;
	fseek(s->f, 0, SEEK_END);
	s->data_end = ftell(s->f);
	rewind(s->f);
	const char *dot = strrchr(path, '.');
	bool ok = false;
	if (dot && !strcasecmp(dot, ".wav")) {
		ok = wav_open(s);
	} else {
		uint8_t h[10];
		long start = 0;
		if (fread(h, 1, 10, s->f) == 10 && !memcmp(h, "ID3", 3)) {
			uint32_t sz = syncsafe(h + 6);
			start = 10 + (long)sz + ((h[5] & 0x10) ? 10 : 0);
			size_t take = sz < 4096 ? sz : 4096;
			uint8_t *t = malloc(take);
			if (t) {
				if (fread(t, 1, take, s->f) == take && !(h[5] & 0x40))
					id3v2_parse(s, t, take, h[3]);
				free(t);
			}
		}
		if (s->data_end >= 128) {
			uint8_t t[128];
			fseek(s->f, s->data_end - 128, SEEK_SET);
			if (fread(t, 1, 128, s->f) == 128 && !memcmp(t, "TAG", 3)) {
				s->data_end -= 128;
				id3v1_parse(s, t);
			}
		}
		s->type = ASRC_MP3;
		ok = start < s->data_end && mp3_open(s, start);
	}
	if (!ok) {
		asrc_close(s);
		return false;
	}
	return true;
}

void asrc_close(asrc_t *s)
{
	if (!s) {
		free(g_mp3_scratch);
		g_mp3_scratch = NULL;
		return;
	}
	if (s->f)
		fclose(s->f);
	free(s->dec);
	free(s->in);
	free(s->pcm);
	free(s->blk);
	s->f = NULL;
	s->dec = s->in = NULL;
	s->pcm = NULL;
	s->blk = NULL;
	s->type = ASRC_NONE;
	/* a área de trabalho do MP3 (16 KB) fica para a próxima faixa; liberta-se
	 * quando não há nada aberto */
	free(g_mp3_scratch);
	g_mp3_scratch = NULL;
}

size_t asrc_read(asrc_t *s, int16_t *out, size_t cap)
{
	size_t n = 0;
	while (n < cap) {
		if (s->pcm_p >= s->pcm_n) {
			bool ok = s->type == ASRC_MP3 ? mp3_next(s) : wav_next(s);
			if (!ok)
				break;
		}
		size_t k = (size_t)(s->pcm_n - s->pcm_p);
		if (k > cap - n)
			k = cap - n;
		memcpy(out + n, s->pcm + s->pcm_p, k * sizeof(int16_t));
		s->pcm_p += (int)k;
		n += k;
	}
	s->pos += n;
	return n;
}

uint32_t asrc_pos_ms(const asrc_t *s)
{
	return s->rate ? (uint32_t)(s->pos * 1000 / s->rate) : 0;
}

bool asrc_seek_ms(asrc_t *s, uint32_t ms)
{
	if (s->dur_ms && ms > s->dur_ms)
		ms = s->dur_ms;
	long span = s->data_end - s->data_start;
	long at;
	uint64_t sample = (uint64_t)ms * s->rate / 1000;
	if (s->type == ASRC_MP3) {
		if (s->has_toc && s->dur_ms) {
			float pct = 100.0f * ms / s->dur_ms;
			int a = (int)pct;
			if (a > 99) a = 99;
			float fa = s->toc[a], fb = a < 99 ? s->toc[a + 1] : 256.0f;
			float x = fa + (fb - fa) * (pct - a);
			at = s->data_start + (long)(x / 256.0f * span);
		} else {
			at = s->dur_ms ? s->data_start + (long)((int64_t)span * ms / s->dur_ms) : s->data_start;
		}
		mp3dec_init(s->dec);
		s->in_n = 0;
	} else if (s->type == ASRC_WAV_ADPCM) {
		uint64_t b = sample / (uint64_t)s->spb;
		at = s->data_start + (long)(b * s->block_align);
		sample = b * (uint64_t)s->spb;
	} else {
		at = s->data_start + (long)(sample * 2u * s->channels);
	}
	if (at > s->data_end)
		at = s->data_end;
	if (fseek(s->f, at, SEEK_SET) != 0)
		return false;
	s->pcm_n = s->pcm_p = 0;
	s->pos = sample;
	return true;
}

/* ---------------- conversão de frequência ---------------- */

void rs_init(resampler_t *r, uint32_t in_rate, uint32_t out_rate)
{
	memset(r, 0, sizeof(*r));
	r->in_rate = in_rate;
	r->out_rate = out_rate;
	r->step = (uint32_t)(((uint64_t)in_rate << 16) / out_rate);
	r->filter = in_rate > out_rate;
}

size_t rs_process(resampler_t *r, const int16_t *in, size_t n, int16_t *out, size_t cap)
{
	size_t o = 0;
	if (r->in_rate == r->out_rate) {
		size_t k = n < cap ? n : cap;
		memcpy(out, in, k * sizeof(int16_t));
		return k;
	}
	for (size_t i = 0; i < n; i++) {
		int32_t x = in[i];
		if (r->filter) {
			/* dois pólos simples (~0,23 da frequência de entrada): tira o
			 * que dobraria ao reduzir 44,1 kHz para 22,05 kHz */
			r->lp1 += (x * 256 - r->lp1) * 3 / 4;
			r->lp2 += (r->lp1 - r->lp2) * 3 / 4;
			x = r->lp2 / 256;
		}
		if (!r->have) {
			r->prev = r->cur = (int16_t)x;
			r->have = true;
		} else {
			r->prev = r->cur;
			r->cur = (int16_t)x;
		}
		while (r->frac < 65536u) {
			if (o >= cap)
				return o;
			out[o++] = (int16_t)(r->prev + (((int32_t)r->cur - r->prev) * (int32_t)r->frac >> 16));
			r->frac += r->step;
		}
		r->frac -= 65536u;
	}
	return o;
}

/* ---------------- IMA ADPCM ---------------- */

static const int8_t IDX[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
static const int16_t STEP[89] = {
	7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66,
	73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408,
	449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
	2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630,
	9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
};

static int decode_nibble(adpcm_state_t *st, int nib)
{
	int step = STEP[st->index];
	int diff = step >> 3;
	if (nib & 1) diff += step >> 2;
	if (nib & 2) diff += step >> 1;
	if (nib & 4) diff += step;
	if (nib & 8) diff = -diff;
	st->predictor += diff;
	if (st->predictor > 32767) st->predictor = 32767;
	if (st->predictor < -32768) st->predictor = -32768;
	st->index += IDX[nib];
	if (st->index < 0) st->index = 0;
	if (st->index > 88) st->index = 88;
	return st->predictor;
}

static int encode_sample(adpcm_state_t *st, int x)
{
	int step = STEP[st->index];
	int diff = x - st->predictor, nib = 0;
	if (diff < 0) {
		nib = 8;
		diff = -diff;
	}
	if (diff >= step) { nib |= 4; diff -= step; }
	if (diff >= step >> 1) { nib |= 2; diff -= step >> 1; }
	if (diff >= step >> 2) { nib |= 1; }
	decode_nibble(st, nib); /* o codificador segue o que o descodificador vai ver */
	return nib;
}

void adpcm_encode_block(adpcm_state_t *st, const int16_t *in, int n, uint8_t *out, int block)
{
	int total = (block - 4) * 2 + 1;
	st->predictor = n > 0 ? in[0] : 0;
	out[0] = (uint8_t)st->predictor;
	out[1] = (uint8_t)(st->predictor >> 8);
	out[2] = (uint8_t)st->index;
	out[3] = 0;
	for (int i = 1; i < total; i += 2) {
		int a = i < n ? in[i] : st->predictor;
		int b = i + 1 < n ? in[i + 1] : a;
		int lo = encode_sample(st, a);
		int hi = encode_sample(st, b);
		out[4 + (i - 1) / 2] = (uint8_t)(lo | hi << 4);
	}
}

int adpcm_decode_block(const uint8_t *in, int block, int16_t *out)
{
	adpcm_state_t st = { (int16_t)le16(in), in[2] > 88 ? 88 : in[2] };
	int n = 0;
	out[n++] = (int16_t)st.predictor;
	for (int i = 4; i < block; i++) {
		out[n++] = (int16_t)decode_nibble(&st, in[i] & 15);
		out[n++] = (int16_t)decode_nibble(&st, in[i] >> 4);
	}
	return n;
}

static void w32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void w16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

size_t wav_adpcm_header(uint8_t *h, uint32_t rate, int block, uint32_t data_bytes, uint32_t samples)
{
	int spb = (block - 4) * 2 + 1;
	memcpy(h, "RIFF", 4);
	w32(h + 4, 52 + data_bytes);
	memcpy(h + 8, "WAVEfmt ", 8);
	w32(h + 16, 20);
	w16(h + 20, 0x11);
	w16(h + 22, 1);
	w32(h + 24, rate);
	w32(h + 28, (uint32_t)((uint64_t)rate * block / spb));
	w16(h + 32, (uint16_t)block);
	w16(h + 34, 4);
	w16(h + 36, 2);
	w16(h + 38, (uint16_t)spb);
	memcpy(h + 40, "fact", 4);
	w32(h + 44, 4);
	w32(h + 48, samples);
	memcpy(h + 52, "data", 4);
	w32(h + 56, data_bytes);
	return 60;
}
