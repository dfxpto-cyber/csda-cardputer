/* Analisador de HTML/XML em fluxo, tolerante a erros (conv_int.h). */
#include "conv_int.h"
#include <ctype.h>
#include <string.h>

enum { S_TEXT, S_LT, S_TAG, S_ATTR, S_BANG, S_COMMENT, S_CDATA, S_DECL, S_PI, S_ENT };

void mk_init(markup_t *m, tout_t *out, mk_tag_fn cb, void *user, bool latin1)
{
	memset(m, 0, sizeof(*m));
	m->out = out;
	m->tag_cb = cb;
	m->user = user;
	m->text_on = true;
	m->dec.latin1 = latin1;
}

static void emit_cp(markup_t *m, uint32_t cp)
{
	if (!m->out || m->skip > 0 || !m->text_on)
		return;
	if (m->pre > 0 && cp == '\n')
		to_break(m->out);
	else
		to_cp(m->out, cp);
}

static void emit_byte(markup_t *m, uint8_t b)
{
	int32_t cp = u8_feed(&m->dec, b);
	if (cp >= 0)
		emit_cp(m, (uint32_t)cp);
}

static void emit_ascii(markup_t *m, const char *s)
{
	for (; *s; s++)
		emit_cp(m, (uint8_t)*s);
}

static void end_tag(markup_t *m)
{
	m->tag[m->tl] = 0;
	/* "<br/>" e "<img .../>" */
	bool self = false;
	int a = m->al;
	while (a > 0 && isspace((unsigned char)m->attrs[a - 1]))
		a--;
	if (a > 0 && m->attrs[a - 1] == '/') {
		self = true;
		a--;
	}
	m->attrs[a] = 0;
	if (m->tl && m->tag_cb)
		m->tag_cb(m, m->tag, m->attrs, m->closing, self);
	m->st = S_TEXT;
}

static void ent_done(markup_t *m, bool semicolon)
{
	m->ent[m->el] = 0;
	uint32_t cp = m->el ? entity_lookup(m->ent) : 0;
	if (cp) {
		emit_cp(m, cp);
	} else {
		emit_cp(m, '&');
		emit_ascii(m, m->ent);
		if (semicolon)
			emit_cp(m, ';');
	}
	m->st = S_TEXT;
}

void mk_feed(markup_t *m, const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		uint8_t c = p[i];
	again:
		switch (m->st) {
		case S_TEXT:
			if (c == '<')
				m->st = S_LT;
			else if (c == '&') {
				m->el = 0;
				m->st = S_ENT;
			} else
				emit_byte(m, c);
			break;
		case S_LT:
			m->tl = m->al = 0;
			m->closing = false;
			m->quote = 0;
			if (c == '!') {
				m->el = 0;
				m->st = S_BANG;
			} else if (c == '?') {
				m->dash = 0;
				m->st = S_PI;
			} else if (c == '/') {
				m->closing = true;
				m->st = S_TAG;
			} else if (isalpha(c)) {
				m->tag[m->tl++] = (char)tolower(c);
				m->st = S_TAG;
			} else {
				emit_cp(m, '<');
				m->st = S_TEXT;
				goto again;
			}
			break;
		case S_TAG:
			if (c == '>')
				end_tag(m);
			else if (isspace(c) || c == '/') {
				m->st = S_ATTR;
				if (c == '/') m->attrs[m->al++] = '/';
			} else if (m->tl < (int)sizeof(m->tag) - 1)
				m->tag[m->tl++] = (char)tolower(c);
			break;
		case S_ATTR:
			if (m->quote) {
				if (c == m->quote)
					m->quote = 0;
			} else if (c == '"' || c == '\'') {
				m->quote = (char)c;
			} else if (c == '>') {
				end_tag(m);
				break;
			}
			if (m->al < (int)sizeof(m->attrs) - 1)
				m->attrs[m->al++] = (char)c;
			break;
		case S_BANG: {
			static const char CD[] = "[CDATA[";
			m->ent[m->el++] = (char)c;
			if (m->el == 2 && m->ent[0] == '-' && m->ent[1] == '-') {
				m->dash = 0;
				m->st = S_COMMENT;
			} else if (m->el <= 7 && memcmp(m->ent, CD, (size_t)m->el) == 0) {
				if (m->el == 7) {
					m->dash = 0;
					m->st = S_CDATA;
				}
			} else if (!(m->el == 1 && c == '-')) {
				m->st = c == '>' ? S_TEXT : S_DECL;
			}
			break;
		}
		case S_COMMENT:
			if (c == '-')
				m->dash++;
			else if (c == '>' && m->dash >= 2)
				m->st = S_TEXT;
			else
				m->dash = 0;
			break;
		case S_CDATA:
			if (c == ']') {
				m->dash++;
			} else if (c == '>' && m->dash >= 2) {
				for (int k = 2; k < m->dash; k++) emit_byte(m, ']');
				m->st = S_TEXT;
			} else {
				for (int k = 0; k < m->dash; k++) emit_byte(m, ']');
				m->dash = 0;
				emit_byte(m, c);
			}
			break;
		case S_DECL:
			if (c == '>')
				m->st = S_TEXT;
			break;
		case S_PI:
			if (c == '>' && m->dash)
				m->st = S_TEXT;
			m->dash = c == '?';
			break;
		case S_ENT:
			if (c == ';') {
				ent_done(m, true);
			} else if ((isalnum(c) || (c == '#' && m->el == 0)) && m->el < (int)sizeof(m->ent) - 1) {
				m->ent[m->el++] = (char)c;
			} else {
				ent_done(m, false);
				goto again;
			}
			break;
		}
	}
}

bool mk_attr(const char *attrs, const char *name, char *out, size_t cap)
{
	size_t nl = strlen(name);
	const char *p = attrs;
	while (*p) {
		while (*p && (isspace((unsigned char)*p) || *p == '/'))
			p++;
		const char *k = p;
		while (*p && *p != '=' && !isspace((unsigned char)*p) && *p != '/')
			p++;
		size_t kl = (size_t)(p - k);
		while (isspace((unsigned char)*p))
			p++;
		const char *v = p;
		size_t vl = 0;
		if (*p == '=') {
			p++;
			while (isspace((unsigned char)*p))
				p++;
			if (*p == '"' || *p == '\'') {
				char q = *p++;
				v = p;
				while (*p && *p != q)
					p++;
				vl = (size_t)(p - v);
				if (*p)
					p++;
			} else {
				v = p;
				while (*p && !isspace((unsigned char)*p))
					p++;
				vl = (size_t)(p - v);
			}
		}
		if (kl == nl && strncasecmp(k, name, nl) == 0) {
			if (vl >= cap)
				vl = cap - 1;
			memcpy(out, v, vl);
			out[vl] = 0;
			return true;
		}
		if (kl == 0 && !*p)
			break;
		if (kl == 0)
			p++;
	}
	return false;
}

/* ---------------- HTML ---------------- */

static bool in(const char *name, const char *const *list)
{
	for (; *list; list++)
		if (!strcmp(name, *list))
			return true;
	return false;
}

static const char *const SKIP[] = { "head", "script", "style", "noscript", "template", "title",
	"svg", "math", "select", "iframe", "object", "rt", "rp", NULL };
static const char *const BLOCK[] = { "p", "div", "li", "ul", "ol", "dl", "dt", "dd", "table", "tr",
	"blockquote", "section", "article", "aside", "header", "footer", "nav", "figure", "figcaption",
	"hr", "address", "main", "center", "form", "fieldset", "legend", "caption", "body", "html",
	"details", "summary", NULL };

void html_tag(markup_t *m, const char *name, const char *attrs, bool closing, bool selfclose)
{
	(void)attrs;
	const char *colon = strchr(name, ':');
	if (colon)
		name = colon + 1;
	tout_t *o = m->out;
	if (!strcmp(name, "body")) {
		m->skip = 0;
		return;
	}
	if (in(name, SKIP)) {
		if (selfclose)
			return;
		if (!closing)
			m->skip++;
		else if (m->skip > 0)
			m->skip--;
		return;
	}
	if (!o || m->skip > 0)
		return;
	if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && !name[2]) {
		to_par(o);
		if (!closing)
			to_heading(o);
		return;
	}
	if (!strcmp(name, "br")) {
		to_break(o);
	} else if (!strcmp(name, "pre")) {
		to_par(o);
		if (!closing)
			m->pre++;
		else if (m->pre > 0)
			m->pre--;
	} else if (!strcmp(name, "td") || !strcmp(name, "th") || !strcmp(name, "img")) {
		to_space(o);
	} else if (in(name, BLOCK)) {
		to_par(o);
	}
}
