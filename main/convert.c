/* Conversão de documentos: escolha do formato, HTML, DOCX, ODT e EPUB. */
#include "conv_int.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "textutil.h"
#include "zipread.h"

/* ---------------- formatos ---------------- */

static const struct {
	const char *ext;
	doc_fmt_t f;
} EXT[] = {
	{ "txt", FMT_TXT }, { "text", FMT_TXT }, { "md", FMT_MD }, { "markdown", FMT_MD },
	{ "htm", FMT_HTML }, { "html", FMT_HTML }, { "xhtml", FMT_HTML }, { "epub", FMT_EPUB },
	{ "docx", FMT_DOCX }, { "odt", FMT_ODT }, { "rtf", FMT_RTF }, { "pdf", FMT_PDF },
};

doc_fmt_t conv_format(const char *name)
{
	const char *dot = strrchr(name, '.');
	if (!dot || dot == name)
		return FMT_UNKNOWN;
	for (size_t i = 0; i < sizeof(EXT) / sizeof(EXT[0]); i++)
		if (!strcasecmp(dot + 1, EXT[i].ext))
			return EXT[i].f;
	return FMT_UNKNOWN;
}

const char *conv_format_name(doc_fmt_t f)
{
	switch (f) {
	case FMT_MD: return "Markdown";
	case FMT_HTML: return "HTML";
	case FMT_EPUB: return "EPUB";
	case FMT_DOCX: return "Word";
	case FMT_ODT: return "OpenDocument";
	case FMT_RTF: return "RTF";
	case FMT_PDF: return "PDF";
	default: return "";
	}
}

const char *conv_error_text(int err)
{
	switch (err) {
	case CONV_ERR_OPEN: return "Não foi possível abrir o documento.";
	case CONV_ERR_FORMAT: return "O documento está danificado ou não é suportado.";
	case CONV_ERR_PROTECTED: return "O documento está protegido e não pode ser lido.";
	case CONV_ERR_NOMEM: return "Memória insuficiente para abrir o documento.";
	case CONV_ERR_NOTEXT: return "O documento não tem texto que se possa ler.";
	case CONV_ERR_CANCEL: return "Cancelado.";
	case CONV_ERR_WRITE: return "Não foi possível escrever no cartão. Pode estar cheio.";
	default: return "Erro ao abrir o documento.";
	}
}

bool prog_report(conv_prog_t *p, long done)
{
	if (p->cancel)
		return false;
	/* chamado muitas vezes: quem recebe decide quando falar e aproveita
	 * para ver as teclas (cancelar) e deixar correr as outras tarefas */
	p->done = done;
	int pct = p->total > 0 ? (int)((done * 100LL) / p->total) : 0;
	if (pct > 100) pct = 100;
	p->last_pct = pct;
	if (p->progress && !p->progress(p->ctx, pct))
		p->cancel = true;
	return !p->cancel;
}

/* ---------------- HTML simples ---------------- */

/* A pilha da tarefa principal é pequena (8 KB, partilhada com o leitor e o
 * sistema de ficheiros): os buffers dos conversores vão para a heap. */
static bool detect_latin1(FILE *in, char *b, size_t cap)
{
	size_t n = fread(b, 1, cap - 1, in);
	b[n] = 0;
	rewind(in);
	for (size_t i = 0; i < n; i++)
		b[i] = (char)((b[i] >= 'A' && b[i] <= 'Z') ? b[i] + 32 : b[i]);
	const char *cs = strstr(b, "charset");
	if (cs) {
		cs += 7;
		while (*cs == '=' || *cs == '"' || *cs == '\'' || *cs == ' ')
			cs++;
		if (!strncmp(cs, "iso-8859", 8) || !strncmp(cs, "windows-125", 11) || !strncmp(cs, "latin", 5))
			return true;
		if (!strncmp(cs, "utf-8", 5))
			return false;
	}
	return !text_is_utf8(b, n);
}

int conv_html(FILE *in, tout_t *o, conv_prog_t *p)
{
	enum { BUF = 4096 };
	markup_t *m = malloc(sizeof(*m));
	uint8_t *b = malloc(BUF);
	int r = CONV_OK;
	if (!m || !b) {
		r = CONV_ERR_NOMEM;
		goto out;
	}
	mk_init(m, o, html_tag, NULL, detect_latin1(in, (char *)b, BUF));
	/* UTF-8 com BOM: o BOM não é texto */
	size_t n = fread(b, 1, 3, in);
	if (!(n == 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF))
		rewind(in);
	long done = 0;
	while ((n = fread(b, 1, BUF, in)) > 0) {
		mk_feed(m, b, n);
		done += (long)n;
		if (!prog_report(p, done)) {
			r = CONV_ERR_CANCEL;
			break;
		}
	}
out:
	free(m);
	free(b);
	return r;
}

/* ---------------- ZIP: DOCX, ODT e EPUB ---------------- */

static bool has_prefix(const char *s, const char *const *list)
{
	for (; *list; list++)
		if (!strncasecmp(s, *list, strlen(*list)))
			return true;
	return false;
}

static const char *const HEADING_STYLES[] = { "heading", "ttulo", "titulo", "título", "title",
	"berschrift", "überschrift", "titre", "encabezado", NULL };

static void docx_tag(markup_t *m, const char *name, const char *attrs, bool closing, bool self)
{
	tout_t *o = m->out;
	char v[48];
	if (!strcmp(name, "w:t")) {
		m->text_on = !closing && !self;
	} else if (!strcmp(name, "w:p")) {
		to_par(o);
	} else if (!strcmp(name, "w:tab")) {
		if (!attrs[0]) to_space(o); /* com atributos é uma paragem de tabulação */
	} else if (!strcmp(name, "w:br") || !strcmp(name, "w:cr")) {
		to_break(o);
	} else if (!strcmp(name, "w:pstyle")) {
		if (mk_attr(attrs, "w:val", v, sizeof(v)) && has_prefix(v, HEADING_STYLES))
			to_heading(o);
	} else if (!strcmp(name, "w:outlinelvl")) {
		if (mk_attr(attrs, "w:val", v, sizeof(v)) && v[0] >= '0' && v[0] <= '8')
			to_heading(o);
	} else if (!strcmp(name, "w:tc")) {
		if (closing) to_space(o);
	} else if (!strcmp(name, "w:tr")) {
		if (closing) to_par(o);
	} else if (!strcmp(name, "w:nobreakhyphen")) {
		bool on = m->text_on;
		m->text_on = true;
		to_cp(o, '-');
		m->text_on = on;
	} else if (!strcmp(name, "mc:fallback")) {
		/* a alternativa repete o conteúdo de mc:Choice */
		if (self) return;
		if (!closing) m->skip++;
		else if (m->skip > 0) m->skip--;
	}
}

static const char *const ODT_SKIP[] = { "office:annotation", "text:note", "office:automatic-styles",
	"office:font-face-decls", "office:scripts", "text:tracked-changes", "svg:desc", "svg:title",
	"text:sequence-decls", "office:forms", NULL };

static void odt_tag(markup_t *m, const char *name, const char *attrs, bool closing, bool self)
{
	tout_t *o = m->out;
	char v[48];
	for (const char *const *s = ODT_SKIP; *s; s++) {
		if (!strcmp(name, *s)) {
			if (self) return;
			if (!closing) m->skip++;
			else if (m->skip > 0) m->skip--;
			return;
		}
	}
	if (m->skip > 0)
		return;
	if (!strcmp(name, "text:h")) {
		to_par(o);
		if (!closing) to_heading(o);
	} else if (!strcmp(name, "text:p")) {
		to_par(o);
		if (!closing && mk_attr(attrs, "text:style-name", v, sizeof(v)) && has_prefix(v, HEADING_STYLES))
			to_heading(o);
	} else if (!strcmp(name, "text:s") || !strcmp(name, "text:tab")) {
		to_space(o);
	} else if (!strcmp(name, "text:line-break")) {
		to_break(o);
	} else if (!strcmp(name, "text:list-item")) {
		to_par(o);
	} else if (!strcmp(name, "table:table-cell")) {
		if (closing) to_space(o);
	} else if (!strcmp(name, "table:table-row")) {
		if (closing) to_par(o);
	}
}

typedef struct {
	markup_t *m;
	conv_prog_t *p;
	long base, span;   /* progresso: esta entrada vai de base a base+span */
	uint32_t usize, got;
} zw_t;

static bool zw_write(void *ctx, const uint8_t *b, size_t n)
{
	zw_t *w = ctx;
	mk_feed(w->m, b, n);
	w->got += (uint32_t)n;
	long done = w->base;
	if (w->usize)
		done += (long)((int64_t)w->span * (w->got > w->usize ? w->usize : w->got) / w->usize);
	return prog_report(w->p, done);
}

static int zerr(int e)
{
	switch (e) {
	case ZIP_OK: return CONV_OK;
	case INF_STOPPED: return CONV_ERR_CANCEL;
	case ZIP_ERR_ENCRYPTED: return CONV_ERR_PROTECTED;
	case ZIP_ERR_IO: return CONV_ERR_OPEN;
	default: return CONV_ERR_FORMAT;
	}
}

static int extract_markup(zip_t *z, const zip_entry_t *e, inflate_t *s, markup_t *m, conv_prog_t *p,
                          long base, long span)
{
	zw_t w = { m, p, base, span, e->usize, 0 };
	return zerr(zip_extract(z, e, s, zw_write, &w));
}

/* --- EPUB --- */

typedef struct {
	uint32_t idh, ph;
	zip_entry_t e;
	bool found, nav;
} spine_t;

typedef struct {
	char path[256];       /* container.xml: caminho do OPF */
	char dir[256];        /* pasta do OPF, com '/' no fim */
	char id[128], href[256], tmp[256], rtmp[512]; /* trabalho (fora da pilha) */
	spine_t *sp;
	int n, cap;
	bool nomem;
	int pass;
} epub_t;

static const char *local(const char *name)
{
	const char *c = strchr(name, ':');
	return c ? c + 1 : name;
}

static void container_tag(markup_t *m, const char *name, const char *attrs, bool closing, bool self)
{
	(void)self;
	epub_t *ep = m->user;
	if (!closing && !strcmp(local(name), "rootfile") && !ep->path[0])
		mk_attr(attrs, "full-path", ep->path, sizeof(ep->path));
}

static int hexv(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

/* Junta a pasta do OPF e o href (sem #fragmento, %XX descodificado, ../). */
static void resolve(const char *dir, const char *href, char *out, size_t cap, char *tmp, size_t tcap)
{
	size_t n = 0;
	if (href[0] != '/') {
		for (const char *d = dir; *d && n < tcap - 1; d++)
			tmp[n++] = *d;
	} else {
		href++;
	}
	for (const char *h = href; *h && *h != '#' && *h != '?' && n < tcap - 1; h++) {
		if (*h == '%' && hexv(h[1]) >= 0 && hexv(h[2]) >= 0) {
			tmp[n++] = (char)(hexv(h[1]) * 16 + hexv(h[2]));
			h += 2;
		} else if (*h == '&' && !strncmp(h, "&amp;", 5)) {
			tmp[n++] = '&';
			h += 4;
		} else {
			tmp[n++] = *h;
		}
	}
	tmp[n] = 0;
	/* normalizar segmentos */
	size_t o = 0;
	const char *s = tmp;
	while (*s) {
		const char *e = strchr(s, '/');
		size_t len = e ? (size_t)(e - s) : strlen(s);
		if (len == 1 && s[0] == '.') {
			/* nada */
		} else if (len == 2 && s[0] == '.' && s[1] == '.') {
			if (o > 0) {
				o--;
				while (o > 0 && out[o - 1] != '/')
					o--;
			}
		} else if (len > 0) {
			if (o + len + 1 < cap) {
				memcpy(out + o, s, len);
				o += len;
				if (e)
					out[o++] = '/';
			}
		}
		s += len + (e ? 1 : 0);
	}
	out[o] = 0;
}

static void opf_tag(markup_t *m, const char *name, const char *attrs, bool closing, bool self)
{
	(void)self;
	epub_t *ep = m->user;
	char *id = ep->id, *href = ep->href, *path = ep->tmp;
	if (closing)
		return;
	name = local(name);
	if (ep->pass == 0 && !strcmp(name, "itemref")) {
		if (!mk_attr(attrs, "idref", id, sizeof(ep->id)))
			return;
		if (ep->n == ep->cap) {
			int nc = ep->cap ? ep->cap * 2 : 32;
			spine_t *ns = realloc(ep->sp, (size_t)nc * sizeof(spine_t));
			if (!ns) {
				ep->nomem = true;
				return;
			}
			ep->sp = ns;
			ep->cap = nc;
		}
		spine_t *s = &ep->sp[ep->n++];
		memset(s, 0, sizeof(*s));
		s->idh = zip_hash(id, strlen(id));
	} else if (ep->pass == 1 && !strcmp(name, "item")) {
		if (!mk_attr(attrs, "id", id, sizeof(ep->id)) || !mk_attr(attrs, "href", href, sizeof(ep->href)))
			return;
		uint32_t h = zip_hash(id, strlen(id));
		/* o índice do EPUB 3 (properties="nav") repete os títulos: não se lê */
		bool nav = mk_attr(attrs, "properties", path, sizeof(ep->tmp)) && strstr(path, "nav");
		resolve(ep->dir, href, path, sizeof(ep->tmp), ep->rtmp, sizeof(ep->rtmp));
		uint32_t ph = zip_hash(path, strlen(path));
		for (int i = 0; i < ep->n; i++)
			if (ep->sp[i].idh == h) {
				ep->sp[i].ph = ph;
				ep->sp[i].nav = nav;
			}
	}
}

static bool spine_entry(void *ctx, const char *name, size_t nlen, const zip_entry_t *e)
{
	epub_t *ep = ctx;
	uint32_t h = zip_hash(name, nlen);
	for (int i = 0; i < ep->n; i++) {
		if (ep->sp[i].ph == h && !ep->sp[i].found && !ep->sp[i].nav) {
			ep->sp[i].e = *e;
			ep->sp[i].found = true;
		}
	}
	return true;
}

static int conv_epub(zip_t *z, inflate_t *s, tout_t *o, conv_prog_t *p)
{
	epub_t *ep = calloc(1, sizeof(*ep));
	markup_t *m = malloc(sizeof(*m));
	int r = CONV_OK;
	zip_entry_t e;
	if (!ep || !m) {
		r = CONV_ERR_NOMEM;
		goto out;
	}
	if (!zip_find(z, "META-INF/container.xml", &e)) {
		r = CONV_ERR_FORMAT;
		goto out;
	}
	mk_init(m, NULL, container_tag, ep, false);
	if ((r = extract_markup(z, &e, s, m, p, 0, 0)) != CONV_OK)
		goto out;
	if (!ep->path[0] || !zip_find(z, ep->path, &e)) {
		r = CONV_ERR_FORMAT;
		goto out;
	}
	strcpy(ep->dir, ep->path);
	char *slash = strrchr(ep->dir, '/');
	if (slash) slash[1] = 0;
	else ep->dir[0] = 0;
	for (ep->pass = 0; ep->pass < 2; ep->pass++) {
		mk_init(m, NULL, opf_tag, ep, false);
		if ((r = extract_markup(z, &e, s, m, p, 0, 0)) != CONV_OK)
			goto out;
	}
	if (ep->nomem) {
		r = CONV_ERR_NOMEM;
		goto out;
	}
	if (ep->n == 0) {
		r = CONV_ERR_FORMAT;
		goto out;
	}
	zip_foreach(z, spine_entry, ep);
	long total = 0;
	for (int i = 0; i < ep->n; i++)
		if (ep->sp[i].found)
			total += (long)ep->sp[i].e.usize + 1;
	p->total = total;
	long base = 0;
	bool drm = false;
	for (int i = 0; i < ep->n; i++) {
		spine_t *sp = &ep->sp[i];
		if (!sp->found)
			continue;
		mk_init(m, o, html_tag, NULL, false);
		to_par(o);
		r = extract_markup(z, &sp->e, s, m, p, base, (long)sp->e.usize);
		base += (long)sp->e.usize + 1;
		if (r == CONV_ERR_CANCEL || r == CONV_ERR_PROTECTED)
			goto out;
		if (r != CONV_OK)
			drm = true; /* capítulo cifrado ou danificado: continuar com os outros */
		r = CONV_OK;
	}
	to_par(o);
	if (o->chars == 0 && (drm || zip_find(z, "META-INF/encryption.xml", &e)))
		r = CONV_ERR_PROTECTED;
out:
	if (ep) free(ep->sp);
	free(ep);
	free(m);
	return r;
}

static bool find_suffix_cb(void *ctx, const char *name, size_t nlen, const zip_entry_t *e)
{
	void **c = ctx;
	const char *suf = c[0];
	size_t sl = strlen(suf);
	if (nlen >= sl && !memcmp(name + nlen - sl, suf, sl) && !strncmp(name, "word/", 5)) {
		*(zip_entry_t *)c[1] = *e;
		c[2] = (void *)1;
		return false;
	}
	return true;
}

int conv_zip(doc_fmt_t fmt, FILE *in, tout_t *o, conv_prog_t *p)
{
	zip_t z;
	zip_entry_t e;
	if (!zip_open(&z, in)) {
		/* DOCX e ODT com senha são contentores OLE, não ZIP */
		uint8_t sig[4] = { 0 };
		rewind(in);
		if (fread(sig, 1, 4, in) == 4 && sig[0] == 0xD0 && sig[1] == 0xCF && sig[2] == 0x11 && sig[3] == 0xE0)
			return fmt == FMT_DOCX ? CONV_ERR_PROTECTED : CONV_ERR_FORMAT;
		return CONV_ERR_FORMAT;
	}
	inflate_t *s = inflate_new();
	if (!s)
		return CONV_ERR_NOMEM;
	int r;
	if (fmt == FMT_EPUB) {
		r = conv_epub(&z, s, o, p);
	} else {
		bool found;
		if (fmt == FMT_DOCX) {
			found = zip_find(&z, "word/document.xml", &e);
			if (!found) {
				void *c[3] = { "document.xml", &e, NULL };
				zip_foreach(&z, find_suffix_cb, c);
				found = c[2] != NULL;
			}
		} else {
			found = zip_find(&z, "content.xml", &e);
		}
		if (!found) {
			r = zip_find(&z, "META-INF/manifest.xml", &e) || zip_find(&z, "EncryptionInfo", &e)
			    ? CONV_ERR_PROTECTED : CONV_ERR_FORMAT;
		} else {
			markup_t *m = malloc(sizeof(*m));
			if (!m) {
				r = CONV_ERR_NOMEM;
			} else {
				mk_init(m, o, fmt == FMT_DOCX ? docx_tag : odt_tag, NULL, false);
				if (fmt == FMT_DOCX)
					m->text_on = false;
				p->total = (long)e.usize;
				r = extract_markup(&z, &e, s, m, p, 0, (long)e.usize);
				free(m);
				/* ODT com senha: content.xml cifrado (não descomprime) */
				if (r == CONV_ERR_FORMAT && fmt == FMT_ODT)
					r = CONV_ERR_PROTECTED;
			}
		}
		to_par(o);
	}
	inflate_free(s);
	return r;
}

/* ---------------- entrada ---------------- */

int conv_run(doc_fmt_t fmt, const char *src, const char *dst_txt, const char *dst_idx,
             conv_progress_fn progress, void *ctx)
{
	FILE *in = fopen(src, "rb");
	if (!in)
		return CONV_ERR_OPEN;
	fseek(in, 0, SEEK_END);
	long size = ftell(in);
	rewind(in);
	FILE *out = fopen(dst_txt, "wb");
	FILE *idx = dst_idx ? fopen(dst_idx, "wb") : NULL;
	tout_t *o = malloc(sizeof(*o));
	int r;
	if (!out || (dst_idx && !idx)) {
		r = CONV_ERR_WRITE;
	} else if (!o) {
		r = CONV_ERR_NOMEM;
	} else {
		to_init(o, out, idx);
		conv_prog_t p = { progress, ctx, size, 0, -1, false };
		prog_report(&p, 0);
		switch (fmt) {
		case FMT_MD: r = conv_markdown(in, o, &p); break;
		case FMT_HTML: r = conv_html(in, o, &p); break;
		case FMT_RTF: r = conv_rtf(in, o, &p); break;
		case FMT_PDF: r = conv_pdf(in, o, &p, dst_txt); break;
		case FMT_EPUB:
		case FMT_DOCX:
		case FMT_ODT: r = conv_zip(fmt, in, o, &p); break;
		default: r = CONV_ERR_FORMAT; break;
		}
		if (r == CONV_OK && !to_finish(o))
			r = CONV_ERR_WRITE;
		if (r == CONV_OK && o->chars == 0)
			r = CONV_ERR_NOTEXT;
	}
	free(o);
	fclose(in);
	if (out && fclose(out) != 0 && r == CONV_OK)
		r = CONV_ERR_WRITE;
	if (idx && fclose(idx) != 0 && r == CONV_OK)
		r = CONV_ERR_WRITE;
	if (r != CONV_OK) {
		remove(dst_txt);
		if (dst_idx)
			remove(dst_idx);
	}
	return r;
}
