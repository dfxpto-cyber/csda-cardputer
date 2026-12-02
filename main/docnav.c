#include "docnav.h"
#include <string.h>

bool doc_open(doc_t *d, const char *path)
{
	memset(d, 0, sizeof(*d));
	d->f = fopen(path, "rb");
	if (!d->f)
		return false;
	setvbuf(d->f, NULL, _IOFBF, 512);
	fseek(d->f, 0, SEEK_END);
	d->size = ftell(d->f);
	fseek(d->f, 0, SEEK_SET);
	size_t n = fread(d->buf, 1, DOC_BLK, d->f);
	d->latin1 = !text_is_utf8(d->buf, n);
	return true;
}

void doc_close(doc_t *d)
{
	if (d->f)
		fclose(d->f);
	d->f = NULL;
}

bool doc_segment(doc_t *d, long at, long *start, long *end, bool *par)
{
	for (int tries = 0; tries < 64; tries++) {
		if (at < 0)
			at = 0;
		if (at >= d->size)
			return false;
		fseek(d->f, at, SEEK_SET);
		size_t n = fread(d->buf, 1, DOC_BLK, d->f);
		if (n == 0)
			return false;
		bool eof = at + (long)n >= d->size;
		size_t k = text_skip_space(d->buf, n, d->latin1);
		if (k == n) { /* bloco só com espaços */
			at += n;
			continue;
		}
		if (k > 0 && !eof && n - k < DOC_BLK / 2) { /* reler a partir do texto */
			at += k;
			continue;
		}
		size_t len = text_segment(d->buf + k, n - k, eof, d->latin1, par);
		if (len == 0)
			len = n - k;
		*start = at + k;
		*end = at + k + len;
		text_to_speech(d->buf + k, len, d->latin1, d->speech, sizeof(d->speech));
		return true;
	}
	return false;
}

long doc_par_start_before(doc_t *d, long pos)
{
	for (long span = 512;; span *= 2) {
		long b = pos - span;
		if (b < 0)
			b = 0;
		if (pos - b > DOC_BLK)
			b = pos - DOC_BLK;
		fseek(d->f, b, SEEK_SET);
		size_t n = fread(d->buf, 1, pos - b, d->f);
		long best = -1;
		for (size_t k = 0; k < n; k++) {
			if (d->buf[k] == '\n' && text_is_par_break(d->buf, n, k)) {
				long st = b + k + 1 + text_skip_space(d->buf + k + 1, n - k - 1, d->latin1);
				if (st < pos)
					best = st;
			}
		}
		if (best >= 0)
			return best;
		if (b == 0)
			return 0;
		if (pos - b >= DOC_BLK)
			return b; /* parágrafo enorme: aproximar */
	}
}

long doc_prev_segment(doc_t *d, long pos)
{
	long p = doc_par_start_before(d, pos), last = p, st, en;
	bool par;
	while (doc_segment(d, p, &st, &en, &par) && st < pos) {
		last = st;
		p = en;
	}
	return last;
}

long doc_next_paragraph(doc_t *d, long pos)
{
	long st, en;
	bool par;
	for (int i = 0; i < 5000 && doc_segment(d, pos, &st, &en, &par); i++) {
		if (par) {
			long s2, e2;
			return doc_segment(d, en, &s2, &e2, &par) ? s2 : -1;
		}
		pos = en;
	}
	return -1;
}
