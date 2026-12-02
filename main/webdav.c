#include "webdav.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define MAX_CONN   4
#define CONN_BUF   1024   /* buffer de leitura de cada ligação */
#define IO_SZ      8192   /* buffer partilhado para ficheiros */
#define PATH_MAX_  300
#define LINE_MAX_  512

typedef struct {
	int fd;
	char buf[CONN_BUF];
	int pos, len;
	uint32_t ip;
	time_t last;   /* último pedido atendido (ou a hora da ligação) */
	bool served;   /* já foi atendido pelo menos um pedido */
} conn_t;

typedef struct {
	char method[16];
	char path[PATH_MAX_];      /* caminho descodificado, começa por "/" */
	char raw_path[PATH_MAX_];
	char dest[PATH_MAX_];      /* Destination (MOVE, COPY), descodificado */
	char ctype[160];
	char depth[12];
	char overwrite;            /* 'T' ou 'F' */
	char range[64];
	char if_hdr[160];          /* If: (token de um bloqueio a renovar) */
	char ua[48];               /* User-Agent (para o registo) */
	bool has_dest, chunked, expect_continue, keep_alive, html;
	long clen;                 /* -1 se não veio */
} req_t;

/* Buffers grandes numa área própria (malloc ao arrancar), e não na pilha:
 * a tarefa do servidor no ESP32 tem pouca pilha. O servidor atende um pedido
 * de cada vez, por isso uma só área chega. Cuidado: uma função não pode usar
 * o mesmo campo que a função que a chamou ainda está a usar. */
typedef struct {
	req_t req;                    /* handle */
	char fmt[768];                /* head, chunkf */
	char href[PATH_MAX_ * 3];     /* prop_entry, do_page, do_get, do_lock, do_proppatch */
	char name[600];               /* prop_entry, do_page */
	char path2[PATH_MAX_ + 256];  /* prop_entry, do_upload, do_get */
	char fp[PATH_MAX_ + 300];     /* do_propfind, do_page (filhos) */
	char child[PATH_MAX_ + 300];  /* do_propfind, do_page (filhos) */
	char line[LINE_MAX_];         /* parse_request, do_upload */
	char disp[LINE_MAX_];         /* do_upload */
	char rel[PATH_MAX_ + 256];    /* do_upload */
	char body[PATH_MAX_ * 3 + 400]; /* do_lock, do_proppatch */
	char acao[16], alvo[256], novo[PATH_MAX_], confirma[8]; /* do_upload (gestão pela página) */
	char dst[PATH_MAX_ + 300];    /* do_manage */
	char sel[3072];               /* do_upload: nomes seleccionados (lote), separados por \0 */
	int nsel, selbytes;
} scratch_t;

static scratch_t *S;
static const webdav_cfg_t *C;
static char *s_io;      /* IO_SZ bytes, só enquanto o servidor corre */
static unsigned s_lock_n;
static uint32_t s_last_ip;
static int s_status;    /* código da última resposta (para o registo) */
static long long s_bytes; /* bytes enviados e recebidos no pedido (para o registo) */

/* ---------------- ligação: leitura com buffer ---------------- */

static int c_fill(conn_t *c)
{
	if (c->pos < c->len)
		return c->len - c->pos;
	int n = recv(c->fd, c->buf, sizeof(c->buf), 0);
	if (n <= 0)
		return -1;
	c->pos = 0;
	c->len = n;
	return n;
}

/* Lê uma linha (sem \r\n). Devolve o tamanho ou -1. */
static int c_line(conn_t *c, char *out, int max)
{
	int n = 0;
	for (;;) {
		if (c_fill(c) < 0)
			return -1;
		char ch = c->buf[c->pos++];
		if (ch == '\n') {
			if (n && out[n - 1] == '\r') n--;
			out[n] = 0;
			return n;
		}
		if (n < max - 1)
			out[n++] = ch;
		else
			return -1; /* linha comprida de mais */
	}
}

static int c_read_(conn_t *c, char *dst, int max);
static int c_read(conn_t *c, char *dst, int max)
{
	int n = c_read_(c, dst, max);
	if (n > 0) s_bytes += n;
	return n;
}

static int c_read_(conn_t *c, char *dst, int max)
{
	if (c->pos < c->len) {
		int k = c->len - c->pos < max ? c->len - c->pos : max;
		memcpy(dst, c->buf + c->pos, k);
		c->pos += k;
		return k;
	}
	int n = recv(c->fd, dst, max, 0);
	return n <= 0 ? -1 : n;
}

static bool send_all(conn_t *c, const void *d, size_t n)
{
	s_bytes += (long long)n;
	const char *p = d;
	while (n) {
		int k = send(c->fd, p, n, MSG_NOSIGNAL);
		if (k <= 0)
			return false;
		p += k;
		n -= k;
	}
	return true;
}

/* ---------------- corpo do pedido ---------------- */

typedef struct {
	conn_t *c;
	long left;        /* Content-Length que falta, ou do pedaço (chunked) */
	bool chunked, done, error;
} body_t;

static void body_init(body_t *b, conn_t *c, const req_t *r)
{
	b->c = c;
	b->chunked = r->chunked;
	b->left = r->chunked ? 0 : (r->clen > 0 ? r->clen : 0);
	b->done = !r->chunked && b->left == 0;
	b->error = false;
	if (r->expect_continue && !b->done)
		send_all(c, "HTTP/1.1 100 Continue\r\n\r\n", 25);
}

static int body_read(body_t *b, char *dst, int max)
{
	if (b->done || b->error)
		return 0;
	if (b->chunked && b->left == 0) {
		char line[64];
		if (c_line(b->c, line, sizeof(line)) < 0) { b->error = true; return -1; }
		if (!line[0] && c_line(b->c, line, sizeof(line)) < 0) { b->error = true; return -1; }
		b->left = strtol(line, NULL, 16);
		if (b->left <= 0) {
			/* último pedaço: ler os cabeçalhos finais até à linha vazia */
			while (c_line(b->c, line, sizeof(line)) > 0)
				;
			b->done = true;
			return 0;
		}
	}
	int k = b->left < max ? (int)b->left : max;
	int n = c_read(b->c, dst, k);
	if (n < 0) { b->error = true; return -1; }
	b->left -= n;
	if (!b->chunked && b->left == 0)
		b->done = true;
	return n;
}

static bool body_skip(body_t *b)
{
	char tmp[256];
	int n;
	while ((n = body_read(b, tmp, sizeof(tmp))) > 0)
		;
	return !b->error;
}

/* ---------------- caminhos ---------------- */

static int hexv(int ch)
{
	if (ch >= '0' && ch <= '9') return ch - '0';
	ch = tolower(ch);
	if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
	return -1;
}

/* Descodifica %XX, tira a query, junta barras, recusa "..". */
static bool url_to_path(const char *u, char *out, size_t cap)
{
	/* Destination vem com esquema e anfitrião: ficar só com o caminho */
	const char *s = strstr(u, "://");
	if (s) {
		s = strchr(s + 3, '/');
		u = s ? s : "/";
	}
	size_t n = 0;
	for (; *u && *u != '?' && *u != '#'; u++) {
		char ch = *u;
		if (ch == '%' && hexv(u[1]) >= 0 && hexv(u[2]) >= 0) {
			ch = (char)(hexv(u[1]) * 16 + hexv(u[2]));
			u += 2;
		}
		if (ch == 0 || ch == '\\')
			return false;
		if (ch == '/' && n && out[n - 1] == '/')
			continue;
		if (n + 1 >= cap)
			return false;
		out[n++] = ch;
	}
	out[n] = 0;
	if (out[0] != '/')
		return false;
	/* recusar ".." como componente */
	for (const char *p = out; (p = strstr(p, "..")); p += 2)
		if ((p == out || p[-1] == '/') && (p[2] == 0 || p[2] == '/'))
			return false;
	return true;
}

/* Caminho no sistema de ficheiros (sem barra final, salvo a raiz). */
static void fs_path(const char *path, char *out, size_t cap)
{
	snprintf(out, cap, "%s%s", C->root, path);
	size_t l = strlen(out), rl = strlen(C->root);
	while (l > rl + 1 && out[l - 1] == '/')
		out[--l] = 0;
}

static void parent_of(const char *p, char *out, size_t cap)
{
	snprintf(out, cap, "%s", p);
	size_t l = strlen(out);
	while (l > 1 && out[l - 1] == '/')
		out[--l] = 0; /* "/a/b/" tem como pai "/a" */
	char *s = strrchr(out, '/');
	if (s && s != out) *s = 0;
	else if (s) s[1] = 0;
}

static const char *base_name(const char *p)
{
	const char *s = strrchr(p, '/');
	return s ? s + 1 : p;
}

/* Ficheiros que o macOS cria e que não interessam ao utilizador. */
static bool is_junk(const char *name)
{
	return !strncmp(name, "._", 2) || !strcmp(name, ".DS_Store") || !strncmp(name, ".Trash", 6) ||
	       !strcmp(name, ".metadata_never_index") || !strcmp(name, ".fseventsd") ||
	       !strcmp(name, ".Spotlight-V100");
}

/* href: codificar tudo o que não é seguro num URL (bytes UTF-8 incluídos). */
static void href_enc(const char *p, char *out, size_t cap)
{
	size_t n = 0;
	for (const unsigned char *s = (const unsigned char *)p; *s && n + 4 < cap; s++) {
		if (isalnum(*s) || strchr("/-_.~", *s))
			out[n++] = *s;
		else
			n += snprintf(out + n, cap - n, "%%%02X", *s);
	}
	out[n] = 0;
}

static void xml_esc(const char *s, char *out, size_t cap)
{
	size_t n = 0;
	for (; *s && n + 7 < cap; s++) {
		const char *r = NULL;
		switch (*s) {
		case '&': r = "&amp;"; break;
		case '<': r = "&lt;"; break;
		case '>': r = "&gt;"; break;
		case '"': r = "&quot;"; break;
		}
		if (r) { strcpy(out + n, r); n += strlen(r); }
		else out[n++] = *s;
	}
	out[n] = 0;
}

static const char *mime(const char *name)
{
	static const struct { const char *ext, *type; } M[] = {
		{ ".txt", "text/plain; charset=utf-8" }, { ".md", "text/markdown; charset=utf-8" },
		{ ".html", "text/html; charset=utf-8" }, { ".htm", "text/html; charset=utf-8" },
		{ ".csv", "text/csv; charset=utf-8" }, { ".mp3", "audio/mpeg" }, { ".wav", "audio/wav" },
		{ ".ogg", "audio/ogg" }, { ".m4a", "audio/mp4" }, { ".pdf", "application/pdf" },
		{ ".epub", "application/epub+zip" }, { ".jpg", "image/jpeg" }, { ".png", "image/png" },
		{ ".docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document" },
		{ ".odt", "application/vnd.oasis.opendocument.text" }, { ".rtf", "application/rtf" },
	};
	const char *e = strrchr(name, '.');
	if (e)
		for (size_t i = 0; i < sizeof(M) / sizeof(M[0]); i++)
			if (!strcasecmp(e, M[i].ext))
				return M[i].type;
	return "application/octet-stream";
}

static void http_date(time_t t, char *out, size_t cap)
{
	struct tm tm;
	gmtime_r(&t, &tm);
	strftime(out, cap, "%a, %d %b %Y %H:%M:%S GMT", &tm);
}

/* ---------------- respostas ---------------- */

static bool head(conn_t *c, const req_t *r, int code, const char *reason, const char *type,
                 long long len, const char *extra)
{
	char *b = S->fmt;
	const int cap = sizeof(S->fmt);
	s_status = code;
	int n = snprintf(b, cap,
	                 "HTTP/1.1 %d %s\r\n"
	                 "Server: CSDA-Cardputer\r\n"
	                 "%s"
	                 "Connection: %s\r\n",
	                 code, reason, C->web_only ? "" : "DAV: 1, 2\r\nMS-Author-Via: DAV\r\n",
	                 r->keep_alive ? "keep-alive" : "close");
	if (type)
		n += snprintf(b + n, cap - n, "Content-Type: %s\r\n", type);
	if (len >= 0)
		n += snprintf(b + n, cap - n, "Content-Length: %lld\r\n", len);
	else
		n += snprintf(b + n, cap - n, "Transfer-Encoding: chunked\r\n");
	if (extra)
		n += snprintf(b + n, cap - n, "%s", extra);
	n += snprintf(b + n, cap - n, "\r\n");
	if (n >= cap) n = cap - 1;
	return send_all(c, b, n);
}

static bool simple(conn_t *c, req_t *r, int code, const char *reason)
{
	/* uma pequena mensagem, para os browsers mostrarem alguma coisa */
	char body[96];
	int n = snprintf(body, sizeof(body), "%d %s\n", code, reason);
	bool ok = head(c, r, code, reason, "text/plain; charset=utf-8", r->method[0] == 'H' ? 0 : n, NULL);
	if (ok && r->method[0] != 'H' && code != 204 && code != 304)
		ok = send_all(c, body, n);
	return ok;
}

static bool chunk(conn_t *c, const char *d, size_t n)
{
	if (!n) return true;
	char h[16];
	int k = snprintf(h, sizeof(h), "%zx\r\n", n);
	return send_all(c, h, k) && send_all(c, d, n) && send_all(c, "\r\n", 2);
}

static bool chunkf(conn_t *c, const char *fmt, ...)
{
	char *b = S->fmt;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(b, sizeof(S->fmt), fmt, ap);
	va_end(ap);
	if (n >= (int)sizeof(S->fmt)) n = sizeof(S->fmt) - 1;
	return chunk(c, b, n);
}

static bool chunk_end(conn_t *c)
{
	return send_all(c, "0\r\n\r\n", 5);
}

static void event(webdav_evt_t e, const char *what)
{
	if (C->event)
		C->event(e, what, C->ctx);
}

/* ---------------- operações de ficheiros ---------------- */

static bool rm_tree(const char *fp)
{
	struct stat st;
	if (stat(fp, &st) != 0)
		return false;
	if (!S_ISDIR(st.st_mode))
		return unlink(fp) == 0;
	DIR *d = opendir(fp);
	/* caminho na heap: a recursão não gasta a pilha (pastas dentro de pastas) */
	char *child = malloc(PATH_MAX_ + 300);
	if (!d || !child) {
		if (d) closedir(d);
		free(child);
		return false;
	}
	struct dirent *e;
	bool ok = true;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		snprintf(child, PATH_MAX_ + 300, "%s/%s", fp, e->d_name);
		ok &= rm_tree(child);
	}
	closedir(d);
	free(child);
	return rmdir(fp) == 0 && ok;
}

static bool copy_file(const char *from, const char *to)
{
	FILE *a = fopen(from, "rb");
	if (!a)
		return false;
	FILE *b = fopen(to, "wb");
	if (!b) {
		fclose(a);
		return false;
	}
	size_t n;
	bool ok = true;
	while ((n = fread(s_io, 1, IO_SZ, a)) > 0)
		if (fwrite(s_io, 1, n, b) != n) {
			ok = false;
			break;
		}
	fclose(a);
	ok &= fclose(b) == 0;
	return ok;
}

static int s_copy_depth;

static bool copy_tree(const char *from, const char *to, bool deep)
{
	struct stat st;
	if (stat(from, &st) != 0 || s_copy_depth > 16)
		return false;
	if (!S_ISDIR(st.st_mode))
		return copy_file(from, to);
	if (mkdir(to, 0775) != 0 && errno != EEXIST)
		return false;
	if (!deep)
		return true;
	DIR *d = opendir(from);
	char *a = malloc(2 * (PATH_MAX_ + 300)); /* na heap, como em rm_tree */
	if (!d || !a) {
		if (d) closedir(d);
		free(a);
		return false;
	}
	char *b = a + PATH_MAX_ + 300;
	struct dirent *e;
	bool ok = true;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		snprintf(a, PATH_MAX_ + 300, "%s/%s", from, e->d_name);
		snprintf(b, PATH_MAX_ + 300, "%s/%s", to, e->d_name);
		s_copy_depth++;
		ok &= copy_tree(a, b, true);
		s_copy_depth--;
	}
	closedir(d);
	free(a);
	return ok;
}

static bool exists(const char *fp, struct stat *st)
{
	struct stat tmp;
	return stat(fp, st ? st : &tmp) == 0;
}

static bool parent_ok(const char *path)
{
	char par[PATH_MAX_], fp[PATH_MAX_ + 32];
	parent_of(path, par, sizeof(par));
	fs_path(par, fp, sizeof(fp));
	struct stat st;
	return stat(fp, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ---------------- PROPFIND ---------------- */

static bool prop_entry(conn_t *c, const char *path, const struct stat *st, bool is_root)
{
	char *href = S->href, *name = S->name, *p2 = S->path2, date[40], cdate[32];
	bool dir = S_ISDIR(st->st_mode);
	snprintf(p2, sizeof(S->path2), "%s%s", path, dir && path[strlen(path) - 1] != '/' ? "/" : "");
	href_enc(p2, href, sizeof(S->href));
	xml_esc(is_root ? (C->title ? C->title : "CSDA") : base_name(path), name, sizeof(S->name));
	http_date(st->st_mtime, date, sizeof(date));
	struct tm tm;
	gmtime_r(&st->st_mtime, &tm);
	strftime(cdate, sizeof(cdate), "%Y-%m-%dT%H:%M:%SZ", &tm);
	bool ok = chunkf(c,
	                 "<D:response><D:href>%s</D:href><D:propstat><D:prop>"
	                 "<D:displayname>%s</D:displayname>"
	                 "<D:getlastmodified>%s</D:getlastmodified>"
	                 "<D:creationdate>%s</D:creationdate>",
	                 href, name, date, cdate);
	if (dir) {
		ok = ok && chunkf(c, "<D:resourcetype><D:collection/></D:resourcetype>");
		uint64_t fr, tot;
		if (is_root && C->space && C->space(&fr, &tot))
			ok = ok && chunkf(c, "<D:quota-available-bytes>%llu</D:quota-available-bytes>"
			                     "<D:quota-used-bytes>%llu</D:quota-used-bytes>",
			                  (unsigned long long)fr, (unsigned long long)(tot - fr));
	} else {
		ok = ok && chunkf(c,
		                  "<D:resourcetype/><D:getcontentlength>%lld</D:getcontentlength>"
		                  "<D:getcontenttype>%s</D:getcontenttype>"
		                  "<D:getetag>\"%lx-%lld\"</D:getetag>",
		                  (long long)st->st_size, mime(path), (long)st->st_mtime, (long long)st->st_size);
	}
	ok = ok && chunkf(c,
	                  "<D:supportedlock><D:lockentry><D:lockscope><D:exclusive/></D:lockscope>"
	                  "<D:locktype><D:write/></D:locktype></D:lockentry></D:supportedlock>"
	                  "</D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response>\n");
	return ok;
}

static bool do_propfind(conn_t *c, req_t *r, body_t *b)
{
	body_skip(b);
	char fp[PATH_MAX_ + 32];
	fs_path(r->path, fp, sizeof(fp));
	struct stat st;
	if (!exists(fp, &st))
		return simple(c, r, 404, "Not Found");
	bool root = !strcmp(r->path, "/");
	if (!head(c, r, 207, "Multi-Status", "application/xml; charset=utf-8", -1, NULL))
		return false;
	bool ok = chunkf(c, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:multistatus xmlns:D=\"DAV:\">\n");
	ok = ok && prop_entry(c, r->path, &st, root);
	if (ok && S_ISDIR(st.st_mode) && strcmp(r->depth, "0") != 0) {
		DIR *d = opendir(fp);
		struct dirent *e;
		char *child_fp = S->fp, *child = S->child;
		while (ok && d && (e = readdir(d))) {
			/* os ficheiros escondidos do Mac não se listam (o Finder pede-os
			 * pelo nome quando precisa): listagens mais curtas e rápidas */
			if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || is_junk(e->d_name))
				continue;
			snprintf(child_fp, sizeof(S->fp), "%s/%s", fp, e->d_name);
			snprintf(child, sizeof(S->child), "%s%s%s", r->path,
			         r->path[strlen(r->path) - 1] == '/' ? "" : "/", e->d_name);
			struct stat cs;
			if (strlen(child) < PATH_MAX_ && stat(child_fp, &cs) == 0)
				ok = prop_entry(c, child, &cs, false);
		}
		if (d) closedir(d);
	}
	ok = ok && chunkf(c, "</D:multistatus>\n") && chunk_end(c);
	return ok;
}

/* ---------------- página web ---------------- */

static const char *PAGE_CSS =
	"body{font-family:system-ui,sans-serif;max-width:46em;margin:1em auto;padding:0 1em;"
	"line-height:1.5;background:#111;color:#eee}a{color:#ffd400}"
	"li{margin:.5em 0}form{margin:1.2em 0;padding:1em;border:2px solid #ffd400;border-radius:8px}"
	"button,input{font-size:1.1em;margin:.3em 0}details{margin:.2em 0 .6em 1em}"
	"details form{margin:.5em 0;padding:.5em;border-width:1px}summary{cursor:pointer}";

static bool do_page(conn_t *c, req_t *r, const char *fp, const char *msg)
{
	char *esc = S->name, *href = S->href;
	if (!head(c, r, 200, "OK", "text/html; charset=utf-8", -1, NULL))
		return false;
	xml_esc(r->path, esc, sizeof(S->name));
	bool ok = chunkf(c,
	                 "<!DOCTYPE html><html lang=\"pt-PT\"><head><meta charset=\"utf-8\">"
	                 "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
	                 "<title>%s: %s</title><style>%s</style></head><body>"
	                 "<h1>%s</h1><p>Pasta: %s</p>",
	                 C->title ? C->title : "CSDA", esc, PAGE_CSS, C->title ? C->title : "CSDA", esc);
	if (ok && msg) {
		xml_esc(msg, esc, sizeof(S->name));
		ok = chunkf(c, "<p role=\"status\"><strong>%s</strong></p>", esc);
	}
	ok = ok && chunkf(c,
	                  "<form method=\"post\" enctype=\"multipart/form-data\">"
	                  "<h2>Enviar ficheiros para esta pasta</h2>"
	                  "<label for=\"f\">Ficheiros</label><br>"
	                  "<input id=\"f\" type=\"file\" name=\"f\" multiple><br>"
	                  "<button type=\"submit\">Enviar</button></form>"
	                  "<form method=\"post\" enctype=\"multipart/form-data\">"
	                  "<h2>Criar uma pasta</h2>"
	                  "<label for=\"p\">Nome da pasta</label><br>"
	                  "<input id=\"p\" type=\"text\" name=\"pasta\"><br>"
	                  "<button type=\"submit\">Criar</button></form>"
	                  "<h2>Conteúdo</h2><ul>");
	if (ok && strcmp(r->path, "/") != 0) {
		char par[PATH_MAX_];
		parent_of(r->path, par, sizeof(par));
		href_enc(par, href, sizeof(S->href));
		ok = chunkf(c, "<li><a href=\"%s%s\">Pasta acima</a></li>", href, strcmp(par, "/") ? "/" : "");
	}
	DIR *d = opendir(fp);
	struct dirent *e;
	int count = 0;
	while (ok && d && (e = readdir(d))) {
		if (e->d_name[0] == '.' || strlen(e->d_name) > 200)
			continue;
		char *child_fp = S->fp, *child = S->child, *name = S->name;
		snprintf(child_fp, sizeof(S->fp), "%s/%s", fp, e->d_name);
		snprintf(child, sizeof(S->child), "%s%s%s", r->path, r->path[strlen(r->path) - 1] == '/' ? "" : "/",
		         e->d_name);
		struct stat cs;
		if (stat(child_fp, &cs) != 0 || strlen(child) >= PATH_MAX_)
			continue;
		href_enc(child, href, sizeof(S->href));
		xml_esc(e->d_name, name, sizeof(S->name));
		bool dir = S_ISDIR(cs.st_mode);
		/* caixa para as acções em lote (formulário "lote", no fim da lista) */
		ok = chunkf(c, "<li><input type=\"checkbox\" form=\"lote\" name=\"sel\" value=\"%s\" id=\"s%d\" "
		               "aria-label=\"Seleccionar %s\"> ", name, count, name);
		if (dir)
			ok = ok && chunkf(c, "<a href=\"%s/\">%s</a> (pasta)", href, name);
		else
			ok = ok && chunkf(c, "<a href=\"%s\">%s</a> (%lld KB)", href, name,
			                  ((long long)cs.st_size + 1023) / 1024);
		/* acções: formulários simples, sem JavaScript (leitores de ecrã) */
		ok = ok && chunkf(c,
		                  "<details><summary>Acções: %s</summary>"
		                  "<form method=\"post\" enctype=\"multipart/form-data\">"
		                  "<input type=\"hidden\" name=\"acao\" value=\"nome\"><input type=\"hidden\" name=\"alvo\" value=\"%s\">"
		                  "<label>Novo nome <input name=\"novo\" value=\"%s\"></label> "
		                  "<button type=\"submit\">Mudar o nome</button></form>",
		                  name, name, name);
		ok = ok && chunkf(c,
		                  "<form method=\"post\" enctype=\"multipart/form-data\">"
		                  "<input type=\"hidden\" name=\"alvo\" value=\"%s\">"
		                  "<label>Pasta de destino <input name=\"novo\" list=\"pastas\" placeholder=\"/documentos\"></label> "
		                  "<button type=\"submit\" name=\"acao\" value=\"mover\">Mover</button> "
		                  "<button type=\"submit\" name=\"acao\" value=\"copiar\">Copiar</button></form>",
		                  name);
		ok = ok && chunkf(c,
		                  "<form method=\"post\" enctype=\"multipart/form-data\">"
		                  "<input type=\"hidden\" name=\"acao\" value=\"apagar\"><input type=\"hidden\" name=\"alvo\" value=\"%s\">"
		                  "<label><input type=\"checkbox\" name=\"confirma\" value=\"sim\" required> "
		                  "Confirmo que quero apagar %s%s</label> <button type=\"submit\">Apagar</button></form>"
		                  "</details></li>",
		                  name, dir ? "a pasta e tudo o que tem dentro: " : "", name);
		count++;
	}
	if (d) closedir(d);
	if (ok && !count)
		ok = chunkf(c, "<li>Pasta vazia.</li>");
	ok = ok && chunkf(c, "</ul>");
	/* em pedaços: chunkf formata em S->fmt (768 bytes) */
	static const char *const LOTE[] = {
		"<form id=\"lote\" method=\"post\" enctype=\"multipart/form-data\">"
		"<h2>Acções nos seleccionados</h2>"
		"<p>Marque as caixas dos itens na lista e escolha a acção.</p>",
		"<p><button type=\"button\" onclick=\"for(const x of document.querySelectorAll('[name=sel]'))x.checked=true\">"
		"Seleccionar todos</button> "
		"<button type=\"button\" onclick=\"for(const x of document.querySelectorAll('[name=sel]'))x.checked=false\">"
		"Limpar a selecção</button></p>",
		"<p><label>Pasta de destino <input name=\"novo\" list=\"pastas\" placeholder=\"/documentos\"></label> "
		"<button type=\"submit\" name=\"acao\" value=\"mover-sel\">Mover os seleccionados</button> "
		"<button type=\"submit\" name=\"acao\" value=\"copiar-sel\">Copiar os seleccionados</button></p>",
		"<p><label><input type=\"checkbox\" name=\"confirma\" value=\"sim\"> "
		"Confirmo que quero apagar os seleccionados (as pastas com tudo o que têm dentro)</label> "
		"<button type=\"submit\" name=\"acao\" value=\"apagar-sel\">Apagar os seleccionados</button></p></form>",
	};
	for (size_t i = 0; ok && count && i < sizeof(LOTE) / sizeof(LOTE[0]); i++)
		ok = chunk(c, LOTE[i], strlen(LOTE[i]));
	/* sugestões para a pasta de destino: a raiz e as pastas da raiz e desta */
	ok = ok && chunkf(c, "<datalist id=\"pastas\"><option value=\"/\">");
	for (int pass = 0; pass < 2 && ok; pass++) {
		const char *base = pass ? r->path : "/";
		if (pass && !strcmp(r->path, "/"))
			break;
		char *bfp = S->path2;
		fs_path(base, bfp, sizeof(S->path2));
		DIR *dd = opendir(bfp);
		while (ok && dd && (e = readdir(dd))) {
			if (e->d_name[0] == '.' || strlen(e->d_name) > 200)
				continue;
			char *child_fp = S->fp, *name = S->name, *child = S->child;
			if (snprintf(child_fp, sizeof(S->fp), "%s/%s", bfp, e->d_name) >= (int)sizeof(S->fp))
				continue;
			struct stat cs;
			if (stat(child_fp, &cs) != 0 || !S_ISDIR(cs.st_mode))
				continue;
			snprintf(child, sizeof(S->child), "%s%s%s", base, base[strlen(base) - 1] == '/' ? "" : "/", e->d_name);
			xml_esc(child, name, sizeof(S->name));
			ok = chunkf(c, "<option value=\"%s\">", name);
		}
		if (dd) closedir(dd);
	}
	ok = ok && chunkf(c, "</datalist></body></html>\n") && chunk_end(c);
	return ok;
}

/* ---------------- gestão pela página: apagar, mudar o nome, mover, copiar ---------------- */

/* Nome de um ficheiro ou pasta (sem barras, não escondido, não vazio). */
static bool name_ok(const char *n)
{
	return n[0] && n[0] != '.' && !strpbrk(n, "/\\:*?\"<>|") && strlen(n) <= 200;
}

/* Pasta de destino escrita pelo utilizador: absoluta ("/documentos") ou
 * relativa à pasta actual ("livros", ".."). Devolve o caminho WebDAV. */
static bool dest_dir(const char *cur, const char *in, char *out, size_t cap)
{
	char tmp[PATH_MAX_ * 2];
	while (*in == ' ') in++;
	if (in[0] == '/')
		snprintf(tmp, sizeof(tmp), "%s", in);
	else
		snprintf(tmp, sizeof(tmp), "%s/%s", cur, in);
	/* normalizar: . e .. e barras repetidas */
	char *seg[32];
	int ns = 0;
	for (char *t = strtok(tmp, "/"); t; t = strtok(NULL, "/")) {
		if (!strcmp(t, ".")) continue;
		if (!strcmp(t, "..")) {
			if (ns) ns--;
			continue;
		}
		if (ns == 32) return false;
		seg[ns++] = t;
	}
	size_t n = 0;
	out[0] = 0;
	for (int i = 0; i < ns; i++)
		n += (size_t)snprintf(out + n, cap > n ? cap - n : 0, "/%s", seg[i]);
	if (!ns)
		snprintf(out, cap, "/");
	return n < cap;
}

static void msgf(char *msg, size_t cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void msgf(char *msg, size_t cap, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, cap, fmt, ap);
	va_end(ap);
}

static bool s_mok; /* a última acção de do_manage correu bem */

static void do_manage(req_t *r, const char *dir_fp, char *msg, size_t mcap)
{
	s_mok = false;
	const char *a = S->acao, *alvo = S->alvo, *novo = S->novo;
	char *src = S->path2, *dst = S->dst;
	if (!name_ok(alvo) && strncmp(alvo, "._", 2) != 0) {
		msgf(msg, mcap, "Nome inválido.");
		return;
	}
	const char *sl0 = dir_fp[strlen(dir_fp) - 1] == '/' ? "" : "/";
	if (snprintf(src, sizeof(S->path2), "%s%s%s", dir_fp, sl0, alvo) >= (int)sizeof(S->path2)) {
		msgf(msg, mcap, "Caminho demasiado comprido.");
		return;
	}
	struct stat st;
	if (!exists(src, &st)) {
		msgf(msg, mcap, "%s já não existe.", alvo);
		return;
	}
	if (!strcmp(a, "apagar")) {
		if (strcmp(S->confirma, "sim")) {
			msgf(msg, mcap, "Para apagar, marque a confirmação.");
		} else if (rm_tree(src)) {
			msgf(msg, mcap, "Apagado: %s.", alvo);
			s_mok = true;
			char *rel = S->rel;
			snprintf(rel, sizeof(S->rel), "%s%s%s", r->path, r->path[strlen(r->path) - 1] == '/' ? "" : "/", alvo);
			event(WD_EVT_DELETED, rel);
		} else {
			msgf(msg, mcap, "Não foi possível apagar %s.", alvo);
		}
		return;
	}
	if (!strcmp(a, "nome")) {
		if (!name_ok(novo)) {
			msgf(msg, mcap, "O novo nome não pode estar vazio, começar por ponto, nem ter / \\ : * ? \" < > |.");
			return;
		}
		snprintf(dst, sizeof(S->dst), "%s%s%s", dir_fp, sl0, novo);
		if (!strcmp(alvo, novo))
			msgf(msg, mcap, "O nome é o mesmo.");
		else if (exists(dst, NULL) && strcasecmp(alvo, novo))
			msgf(msg, mcap, "Já existe %s nesta pasta.", novo);
		else if (rename(src, dst) == 0) {
			msgf(msg, mcap, "%s passou a chamar-se %s.", alvo, novo);
			s_mok = true;
		}
		else
			msgf(msg, mcap, "Não foi possível mudar o nome.");
		return;
	}
	if (!strcmp(a, "mover") || !strcmp(a, "copiar")) {
		bool move = a[0] == 'm';
		char *dpath = S->rel, *dfp = S->fp;
		if (!novo[0] || !dest_dir(r->path, novo, dpath, sizeof(S->rel))) {
			msgf(msg, mcap, "Escreva a pasta de destino, por exemplo /documentos.");
			return;
		}
		fs_path(dpath, dfp, sizeof(S->fp));
		struct stat ds;
		if (!exists(dfp, &ds) || !S_ISDIR(ds.st_mode)) {
			msgf(msg, mcap, "A pasta %s não existe.", dpath);
			return;
		}
		if (snprintf(dst, sizeof(S->dst), "%s%s%s", dfp, dfp[strlen(dfp) - 1] == '/' ? "" : "/", alvo) >=
		    (int)sizeof(S->dst)) {
			msgf(msg, mcap, "Caminho demasiado comprido.");
			return;
		}
		size_t sl = strlen(src);
		if (!strcmp(src, dst)) {
			msgf(msg, mcap, "%s já está nessa pasta.", alvo);
		} else if (!strncmp(dst, src, sl) && dst[sl] == '/') {
			msgf(msg, mcap, "Não se pode pôr uma pasta dentro de si própria.");
		} else if (exists(dst, NULL)) {
			msgf(msg, mcap, "Já existe %s em %s.", alvo, dpath);
		} else {
			bool ok = move ? (rename(src, dst) == 0 || (copy_tree(src, dst, true) && rm_tree(src)))
			               : copy_tree(src, dst, true);
			if (ok) {
				msgf(msg, mcap, "%s %s para %s.", alvo, move ? "movido" : "copiado", dpath);
				s_mok = true;
			}
			else
				msgf(msg, mcap, "Não foi possível %s %s.", move ? "mover" : "copiar", alvo);
		}
		return;
	}
	msgf(msg, mcap, "Acção desconhecida.");
}

/* Acções em lote: "apagar-sel", "mover-sel", "copiar-sel" sobre S->sel. */
static void do_manage_sel(req_t *r, const char *dir_fp, char *msg, size_t mcap)
{
	const char *verb = !strncmp(S->acao, "apagar", 6) ? "apagar" : !strncmp(S->acao, "mover", 5) ? "mover" : "copiar";
	if (!S->nsel) {
		msgf(msg, mcap, "Não há nada seleccionado: marque as caixas dos itens primeiro.");
		return;
	}
	if (verb[0] == 'a' && strcmp(S->confirma, "sim")) {
		msgf(msg, mcap, "Para apagar os seleccionados, marque a confirmação.");
		return;
	}
	snprintf(S->acao, sizeof(S->acao), "%s", verb);
	char one[300], fail[300] = "";
	int ok = 0;
	const char *nm = S->sel;
	for (int i = 0; i < S->nsel; i++, nm += strlen(nm) + 1) {
		size_t nl = strlen(nm);
		if (nl >= sizeof(S->alvo))
			continue;
		memcpy(S->alvo, nm, nl + 1);
		do_manage(r, dir_fp, one, sizeof(one));
		if (s_mok)
			ok++;
		else
			snprintf(fail, sizeof(fail), "%s", one);
	}
	const char *done = verb[0] == 'a' ? "Apagados" : verb[0] == 'm' ? "Movidos" : "Copiados";
	if (ok == S->nsel)
		msgf(msg, mcap, "%s %d de %d.", done, ok, S->nsel);
	else
		msgf(msg, mcap, "%s %d de %d. %s", done, ok, S->nsel, fail);
}

/* ---------------- envio pela página (multipart) ---------------- */

typedef struct {
	body_t *b;
	char *buf;   /* s_io */
	int pos, len;
} mp_t;

static int mp_fill(mp_t *m)
{
	if (m->pos > 0) {
		memmove(m->buf, m->buf + m->pos, m->len - m->pos);
		m->len -= m->pos;
		m->pos = 0;
	}
	int n = body_read(m->b, m->buf + m->len, IO_SZ - m->len);
	if (n > 0) m->len += n;
	return n;
}

static int mp_line(mp_t *m, char *out, int max)
{
	for (;;) {
		char *nl = memchr(m->buf + m->pos, '\n', m->len - m->pos);
		if (nl) {
			int n = nl - (m->buf + m->pos);
			int k = n && nl[-1] == '\r' ? n - 1 : n;
			if (k >= max) k = max - 1;
			memcpy(out, m->buf + m->pos, k);
			out[k] = 0;
			m->pos += n + 1;
			return k;
		}
		if (m->len - m->pos >= IO_SZ - 1 || mp_fill(m) <= 0)
			return -1;
	}
}

static void *memmem_(const void *h, size_t hl, const void *n, size_t nl)
{
	if (nl == 0 || hl < nl) return NULL;
	const char *p = h;
	for (size_t i = 0; i + nl <= hl; i++)
		if (p[i] == *(const char *)n && !memcmp(p + i, n, nl))
			return (void *)(p + i);
	return NULL;
}

/* Copia os dados da parte para f (ou descarta, f NULL; ou para val) até ao
 * delimitador. Devolve 1 se há outra parte, 0 se foi a última, -1 erro. */
static int mp_data(mp_t *m, const char *delim, FILE *f, char *val, int vmax, bool *werr)
{
	size_t dl = strlen(delim);
	int vn = 0;
	for (;;) {
		char *hit = memmem_(m->buf + m->pos, m->len - m->pos, delim, dl);
		int take = hit ? hit - (m->buf + m->pos) : (int)(m->len - m->pos) - (int)dl;
		if (take > 0) {
			if (f && fwrite(m->buf + m->pos, 1, take, f) != (size_t)take) *werr = true;
			if (val) {
				int k = take < vmax - 1 - vn ? take : vmax - 1 - vn;
				if (k > 0) { memcpy(val + vn, m->buf + m->pos, k); vn += k; val[vn] = 0; }
			}
			m->pos += take;
		}
		if (hit) {
			m->pos += dl;
			while (m->len - m->pos < 2)
				if (mp_fill(m) <= 0) return -1;
			bool last = m->buf[m->pos] == '-' && m->buf[m->pos + 1] == '-';
			m->pos += 2;
			if (last) return 0;
			return 1;
		}
		if (mp_fill(m) <= 0)
			return -1;
	}
}

static void hdr_param(const char *h, const char *key, char *out, size_t cap)
{
	out[0] = 0;
	char k[32];
	snprintf(k, sizeof(k), "%s=\"", key);
	const char *p = strstr(h, k);
	if (!p) return;
	p += strlen(k);
	size_t n = 0;
	while (*p && *p != '"' && n + 1 < cap)
		out[n++] = *p++;
	out[n] = 0;
}

static bool do_upload(conn_t *c, req_t *r, body_t *b, const char *dir_fp)
{
	char bnd[100] = "";
	const char *bp = strstr(r->ctype, "boundary=");
	if (!strstr(r->ctype, "multipart/form-data") || !bp) {
		body_skip(b);
		return simple(c, r, 415, "Unsupported Media Type");
	}
	bp += 9;
	if (*bp == '"') bp++;
	size_t n = 0;
	while (*bp && *bp != '"' && *bp != ';' && n + 1 < sizeof(bnd)) bnd[n++] = *bp++;
	bnd[n] = 0;
	char delim[110], *line = S->line;
	snprintf(delim, sizeof(delim), "\r\n--%s", bnd);

	mp_t m = { .b = b, .buf = s_io };
	S->acao[0] = S->alvo[0] = S->novo[0] = S->confirma[0] = 0;
	S->nsel = S->selbytes = 0;
	/* primeira linha: --boundary */
	if (mp_line(&m, line, LINE_MAX_) < 0 || strcmp(line + 2, bnd) != 0) {
		body_skip(b);
		return simple(c, r, 400, "Bad Request");
	}
	int files = 0, more = 1;
	char msg[400] = "";
	bool failed = false;
	while (more == 1) {
		char *disp = S->disp;
		disp[0] = 0;
		int k;
		while ((k = mp_line(&m, line, LINE_MAX_)) > 0)
			if (!strncasecmp(line, "Content-Disposition:", 20))
				snprintf(disp, LINE_MAX_, "%s", line);
		if (k < 0) { failed = true; break; }
		char field[32], fname[200];
		hdr_param(disp, "name", field, sizeof(field));
		hdr_param(disp, "filename", fname, sizeof(fname));
		const char *base = fname;
		for (const char *p = fname; *p; p++)
			if (*p == '/' || *p == '\\') base = p + 1;
		FILE *f = NULL;
		char *path = S->path2;
		const size_t pcap = sizeof(S->path2);
		if (!strcmp(field, "f") && base[0] && base[0] != '.') {
			snprintf(path, pcap, "%s/%s", dir_fp, base);
			f = fopen(path, "wb");
		}
		char val[100] = "", val2[256] = "";
		bool werr = false;
		char *vb = NULL;
		int vcap = 0;
		if (!strcmp(field, "pasta")) { vb = val; vcap = sizeof(val); }
		else if (!strcmp(field, "acao")) { vb = S->acao; vcap = sizeof(S->acao); }
		else if (!strcmp(field, "alvo")) { vb = S->alvo; vcap = sizeof(S->alvo); }
		else if (!strcmp(field, "novo")) { vb = S->novo; vcap = sizeof(S->novo); }
		else if (!strcmp(field, "confirma")) { vb = S->confirma; vcap = sizeof(S->confirma); }
		else if (!strcmp(field, "sel")) { vb = val2; vcap = sizeof(val2); }
		if (vb) vb[0] = 0;
		more = mp_data(&m, delim, f, vb, vcap, &werr);
		if (f) {
			werr |= fclose(f) != 0;
			if (werr || more < 0) {
				unlink(path);
				failed = true;
			} else {
				files++;
				char *rel = S->rel;
				snprintf(rel, sizeof(S->rel), "%s%s%s", r->path, r->path[strlen(r->path) - 1] == '/' ? "" : "/", base);
				event(WD_EVT_RECEIVED, rel);
			}
		}
		if (!strcmp(field, "sel") && val2[0]) {
			int l = (int)strlen(val2) + 1;
			if (S->selbytes + l <= (int)sizeof(S->sel)) {
				memcpy(S->sel + S->selbytes, val2, (size_t)l);
				S->selbytes += l;
				S->nsel++;
			}
		}
		if (!strcmp(field, "pasta") && val[0] && !strchr(val, '/') && val[0] != '.') {
			snprintf(path, pcap, "%s/%s", dir_fp, val);
			if (mkdir(path, 0775) == 0)
				snprintf(msg, sizeof(msg), "Pasta criada.");
			else
				snprintf(msg, sizeof(msg), "Não foi possível criar a pasta.");
		}
	}
	body_skip(b);
	if (!failed && S->acao[0]) {
		size_t al = strlen(S->acao);
		if (al > 4 && !strcmp(S->acao + al - 4, "-sel"))
			do_manage_sel(r, dir_fp, msg, sizeof(msg));
		else
			do_manage(r, dir_fp, msg, sizeof(msg));
	}
	if (failed)
		snprintf(msg, sizeof(msg), "O envio falhou. %d ficheiros recebidos.", files);
	else if (files)
		snprintf(msg, sizeof(msg), "%d %s.", files, files == 1 ? "ficheiro recebido" : "ficheiros recebidos");
	char fp[PATH_MAX_ + 32];
	fs_path(r->path, fp, sizeof(fp));
	snprintf(r->method, sizeof(r->method), "GET");
	return do_page(c, r, fp, msg[0] ? msg : NULL);
}

/* ---------------- GET, PUT e companhia ---------------- */

static bool do_get(conn_t *c, req_t *r)
{
	char fp[PATH_MAX_ + 32];
	fs_path(r->path, fp, sizeof(fp));
	struct stat st;
	if (!exists(fp, &st))
		return simple(c, r, 404, "Not Found");
	if (S_ISDIR(st.st_mode)) {
		if (r->path[strlen(r->path) - 1] != '/') {
			char *loc = S->path2, *href = S->href;
			href_enc(r->path, href, sizeof(S->href));
			snprintf(loc, sizeof(S->path2), "Location: %.500s/\r\n", href);
			return head(c, r, 301, "Moved Permanently", NULL, 0, loc);
		}
		if (r->method[0] == 'H')
			return head(c, r, 200, "OK", "text/html; charset=utf-8", 0, NULL);
		return do_page(c, r, fp, NULL);
	}
	long long size = st.st_size, from = 0, to = size - 1;
	bool partial = false;
	if (r->range[0] && size > 0) {
		long long a = -1, z = -1;
		const char *p = strstr(r->range, "bytes=");
		if (p) {
			p += 6;
			if (*p == '-') {
				z = size - 1;
				a = size - atoll(p + 1);
				if (a < 0) a = 0;
			} else {
				a = atoll(p);
				const char *dash = strchr(p, '-');
				z = dash && isdigit((unsigned char)dash[1]) ? atoll(dash + 1) : size - 1;
			}
		}
		if (a < 0 || a >= size || z < a) {
			char extra[64];
			snprintf(extra, sizeof(extra), "Content-Range: bytes */%lld\r\n", size);
			return head(c, r, 416, "Range Not Satisfiable", NULL, 0, extra);
		}
		if (z >= size) z = size - 1;
		from = a;
		to = z;
		partial = true;
	}
	FILE *f = fopen(fp, "rb");
	if (!f)
		return simple(c, r, 403, "Forbidden");
	char extra[200], date[40];
	http_date(st.st_mtime, date, sizeof(date));
	int n = snprintf(extra, sizeof(extra), "Last-Modified: %s\r\nAccept-Ranges: bytes\r\nETag: \"%lx-%lld\"\r\n",
	                 date, (long)st.st_mtime, size);
	if (partial)
		snprintf(extra + n, sizeof(extra) - n, "Content-Range: bytes %lld-%lld/%lld\r\n", from, to, size);
	bool ok = head(c, r, partial ? 206 : 200, partial ? "Partial Content" : "OK", mime(fp),
	               size ? to - from + 1 : 0, extra);
	if (ok && r->method[0] != 'H' && size) {
		fseek(f, (long)from, SEEK_SET);
		long long left = to - from + 1;
		while (ok && left > 0) {
			size_t k = fread(s_io, 1, left < IO_SZ ? (size_t)left : IO_SZ, f);
			if (!k) { ok = false; break; }
			ok = send_all(c, s_io, k);
			left -= k;
		}
	}
	fclose(f);
	return ok;
}

static bool do_put(conn_t *c, req_t *r, body_t *b)
{
	char fp[PATH_MAX_ + 32];
	fs_path(r->path, fp, sizeof(fp));
	struct stat st;
	bool existed = exists(fp, &st);
	if (existed && S_ISDIR(st.st_mode)) {
		body_skip(b);
		return simple(c, r, 405, "Method Not Allowed");
	}
	if (!parent_ok(r->path)) {
		body_skip(b);
		return simple(c, r, 409, "Conflict");
	}
	FILE *f = fopen(fp, "wb");
	if (!f) {
		body_skip(b);
		return simple(c, r, 403, "Forbidden");
	}
	int n;
	bool werr = false;
	long long total = 0;
	while ((n = body_read(b, s_io, IO_SZ)) > 0) {
		if (fwrite(s_io, 1, n, f) != (size_t)n) {
			werr = true;
			break;
		}
		total += n;
	}
	werr |= fclose(f) != 0;
	if (b->error || werr) {
		unlink(fp);
		r->keep_alive = false;
		if (b->error)
			return false;
		body_skip(b);
		return simple(c, r, 507, "Insufficient Storage");
	}
	/* o Finder envia primeiro um ficheiro vazio e só depois o conteúdo */
	if (total > 0 && !is_junk(base_name(r->path)))
		event(WD_EVT_RECEIVED, r->path);
	return simple(c, r, existed ? 204 : 201, existed ? "No Content" : "Created");
}

static bool do_delete(conn_t *c, req_t *r)
{
	char fp[PATH_MAX_ + 32];
	fs_path(r->path, fp, sizeof(fp));
	if (!strcmp(r->path, "/"))
		return simple(c, r, 403, "Forbidden");
	if (!exists(fp, NULL))
		return simple(c, r, 404, "Not Found");
	if (!rm_tree(fp))
		return simple(c, r, 500, "Internal Server Error");
	if (!is_junk(base_name(r->path)))
		event(WD_EVT_DELETED, r->path);
	return simple(c, r, 204, "No Content");
}

static bool do_mkcol(conn_t *c, req_t *r, body_t *b)
{
	bool had_body = !b->done;
	body_skip(b);
	if (had_body)
		return simple(c, r, 415, "Unsupported Media Type");
	char fp[PATH_MAX_ + 32];
	fs_path(r->path, fp, sizeof(fp));
	if (exists(fp, NULL))
		return simple(c, r, 405, "Method Not Allowed");
	if (!parent_ok(r->path))
		return simple(c, r, 409, "Conflict");
	if (mkdir(fp, 0775) != 0)
		return simple(c, r, 403, "Forbidden");
	return simple(c, r, 201, "Created");
}

static bool do_move_copy(conn_t *c, req_t *r, bool move)
{
	if (!r->has_dest)
		return simple(c, r, 400, "Bad Request");
	char from[PATH_MAX_ + 32], to[PATH_MAX_ + 32];
	fs_path(r->path, from, sizeof(from));
	fs_path(r->dest, to, sizeof(to));
	if (!exists(from, NULL))
		return simple(c, r, 404, "Not Found");
	if (!strcmp(from, to))
		return simple(c, r, 403, "Forbidden");
	size_t fl = strlen(from);
	if (!strncmp(to, from, fl) && to[fl] == '/')
		return simple(c, r, 409, "Conflict"); /* para dentro de si próprio */
	if (!parent_ok(r->dest))
		return simple(c, r, 409, "Conflict");
	bool existed = exists(to, NULL);
	if (existed) {
		if (r->overwrite == 'F')
			return simple(c, r, 412, "Precondition Failed");
		if (!rm_tree(to))
			return simple(c, r, 500, "Internal Server Error");
	}
	bool ok;
	if (move) {
		ok = rename(from, to) == 0;
		if (!ok) /* entre pastas que o sistema não consegue mover: copiar e apagar */
			ok = copy_tree(from, to, true) && rm_tree(from);
	} else {
		ok = copy_tree(from, to, strcmp(r->depth, "0") != 0);
	}
	if (!ok)
		return simple(c, r, 500, "Internal Server Error");
	return simple(c, r, existed ? 204 : 201, existed ? "No Content" : "Created");
}

static bool do_lock(conn_t *c, req_t *r, body_t *b)
{
	bool refresh = b->done && r->if_hdr[0];
	body_skip(b);
	char fp[PATH_MAX_ + 32];
	fs_path(r->path, fp, sizeof(fp));
	int code = 200;
	if (!exists(fp, NULL)) {
		/* bloquear um nome novo cria um ficheiro vazio (o Finder faz isto) */
		if (!parent_ok(r->path))
			return simple(c, r, 409, "Conflict");
		FILE *f = fopen(fp, "wb");
		if (!f)
			return simple(c, r, 403, "Forbidden");
		fclose(f);
		code = 201;
	}
	char token[128], extra[160], *href = S->href;
	const char *t0 = refresh ? strstr(r->if_hdr, "<opaquelocktoken:") : NULL;
	const char *t1 = t0 ? strchr(t0, '>') : NULL;
	if (t0 && t1 && t1 - t0 - 1 < (int)sizeof(token))
		snprintf(token, sizeof(token), "%.*s", (int)(t1 - t0 - 1), t0 + 1); /* renovar: o mesmo */
	else
		snprintf(token, sizeof(token), "opaquelocktoken:csda-%08x-%u", (unsigned)time(NULL), ++s_lock_n);
	snprintf(extra, sizeof(extra), "Lock-Token: <%s>\r\n", token);
	href_enc(r->path, href, sizeof(S->href));
	char *body = S->body;
	int n = snprintf(body, sizeof(S->body),
	                 "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
	                 "<D:prop xmlns:D=\"DAV:\"><D:lockdiscovery><D:activelock>"
	                 "<D:locktype><D:write/></D:locktype><D:lockscope><D:exclusive/></D:lockscope>"
	                 "<D:depth>%s</D:depth><D:timeout>Second-3600</D:timeout>"
	                 "<D:locktoken><D:href>%s</D:href></D:locktoken>"
	                 "<D:lockroot><D:href>%s</D:href></D:lockroot>"
	                 "</D:activelock></D:lockdiscovery></D:prop>\n",
	                 strcmp(r->depth, "0") ? "infinity" : "0", token, href);
	return head(c, r, code, code == 201 ? "Created" : "OK", "application/xml; charset=utf-8", n,
	            refresh ? NULL : extra) && send_all(c, body, n);
}

static bool do_proppatch(conn_t *c, req_t *r, body_t *b)
{
	/* propriedades "mortas" não são guardadas: responde que ficaram */
	body_skip(b);
	char fp[PATH_MAX_ + 32], *href = S->href;
	fs_path(r->path, fp, sizeof(fp));
	if (!exists(fp, NULL))
		return simple(c, r, 404, "Not Found");
	href_enc(r->path, href, sizeof(S->href));
	char *body = S->body;
	int n = snprintf(body, sizeof(S->body),
	                 "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<D:multistatus xmlns:D=\"DAV:\">"
	                 "<D:response><D:href>%s</D:href><D:propstat><D:prop/>"
	                 "<D:status>HTTP/1.1 200 OK</D:status></D:propstat></D:response></D:multistatus>\n",
	                 href);
	return head(c, r, 207, "Multi-Status", "application/xml; charset=utf-8", n, NULL) && send_all(c, body, n);
}

/* ---------------- pedido ---------------- */

static bool parse_request(conn_t *c, req_t *r)
{
	char *line = S->line;
	int n;
	do {
		n = c_line(c, line, LINE_MAX_);
	} while (n == 0); /* linhas vazias entre pedidos */
	if (n < 0)
		return false;
	memset(r, 0, sizeof(*r));
	r->clen = -1;
	r->overwrite = 'T';
	char ver[16] = "";
	if (sscanf(line, "%15s %299s %15s", r->method, r->raw_path, ver) < 2)
		return false;
	r->keep_alive = strcmp(ver, "HTTP/1.0") != 0;
	snprintf(r->depth, sizeof(r->depth), "infinity");
	while ((n = c_line(c, line, LINE_MAX_)) > 0) {
		char *v = strchr(line, ':');
		if (!v) continue;
		*v++ = 0;
		while (*v == ' ' || *v == '\t') v++;
		if (!strcasecmp(line, "Content-Length")) r->clen = atol(v);
		else if (!strcasecmp(line, "Transfer-Encoding")) r->chunked = strcasestr(v, "chunked") != NULL;
		else if (!strcasecmp(line, "Content-Type")) snprintf(r->ctype, sizeof(r->ctype), "%s", v);
		else if (!strcasecmp(line, "Depth")) snprintf(r->depth, sizeof(r->depth), "%s", v);
		else if (!strcasecmp(line, "Overwrite")) r->overwrite = toupper((unsigned char)*v);
		else if (!strcasecmp(line, "Range")) snprintf(r->range, sizeof(r->range), "%s", v);
		else if (!strcasecmp(line, "If")) snprintf(r->if_hdr, sizeof(r->if_hdr), "%s", v);
		else if (!strcasecmp(line, "Expect")) r->expect_continue = strcasestr(v, "100-continue") != NULL;
		else if (!strcasecmp(line, "Accept")) r->html = strstr(v, "text/html") != NULL;
		else if (!strcasecmp(line, "User-Agent")) snprintf(r->ua, sizeof(r->ua), "%s", v);
		else if (!strcasecmp(line, "Connection")) {
			if (strcasestr(v, "close")) r->keep_alive = false;
			else if (strcasestr(v, "keep-alive")) r->keep_alive = true;
		} else if (!strcasecmp(line, "Destination")) {
			r->has_dest = url_to_path(v, r->dest, sizeof(r->dest));
		}
	}
	return n == 0;
}

/* Atende um pedido. Devolve false para fechar a ligação. */
static bool handle(conn_t *c)
{
	req_t *rp = &S->req;
#define r (*rp)
	if (!parse_request(c, &r))
		return false;
	struct timespec t0;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	s_bytes = 0;
	body_t b;
	body_init(&b, c, &r);
	if (!url_to_path(r.raw_path, r.path, sizeof(r.path))) {
		body_skip(&b);
		r.keep_alive = false;
		simple(c, &r, 400, "Bad Request");
		return false;
	}
	if (c->ip != s_last_ip) {
		s_last_ip = c->ip;
		char ip[20];
		struct in_addr a = { .s_addr = c->ip };
		snprintf(ip, sizeof(ip), "%s", inet_ntoa(a));
		event(WD_EVT_CLIENT, ip);
	}
	bool ok;
	const char *m = r.method;
	if (C->web_only && strcmp(m, "GET") && strcmp(m, "HEAD") && strcmp(m, "POST")) {
		body_skip(&b);
		ok = head(c, &r, 405, "Method Not Allowed", "text/plain; charset=utf-8", 0, "Allow: GET, HEAD, POST\r\n");
	} else if (!strcmp(m, "OPTIONS")) {
		body_skip(&b);
		ok = head(c, &r, 200, "OK", NULL, 0,
		          "Allow: OPTIONS, GET, HEAD, POST, PUT, DELETE, MKCOL, COPY, MOVE, PROPFIND, PROPPATCH, LOCK, UNLOCK\r\n");
	} else if (!strcmp(m, "PROPFIND")) {
		ok = do_propfind(c, &r, &b);
	} else if (!strcmp(m, "GET") || !strcmp(m, "HEAD")) {
		body_skip(&b);
		ok = do_get(c, &r);
	} else if (!strcmp(m, "PUT")) {
		ok = do_put(c, &r, &b);
	} else if (!strcmp(m, "POST")) {
		char fp[PATH_MAX_ + 32];
		fs_path(r.path, fp, sizeof(fp));
		struct stat st;
		if (exists(fp, &st) && S_ISDIR(st.st_mode)) {
			ok = do_upload(c, &r, &b, fp);
		} else {
			body_skip(&b);
			ok = simple(c, &r, 405, "Method Not Allowed");
		}
	} else if (!strcmp(m, "DELETE")) {
		body_skip(&b);
		ok = do_delete(c, &r);
	} else if (!strcmp(m, "MKCOL")) {
		ok = do_mkcol(c, &r, &b);
	} else if (!strcmp(m, "MOVE") || !strcmp(m, "COPY")) {
		body_skip(&b);
		ok = do_move_copy(c, &r, m[0] == 'M');
	} else if (!strcmp(m, "LOCK")) {
		ok = do_lock(c, &r, &b);
	} else if (!strcmp(m, "UNLOCK")) {
		body_skip(&b);
		ok = simple(c, &r, 204, "No Content");
	} else if (!strcmp(m, "PROPPATCH")) {
		ok = do_proppatch(c, &r, &b);
	} else {
		body_skip(&b);
		ok = simple(c, &r, 501, "Not Implemented");
	}
	if (C->log) {
		struct timespec t1;
		clock_gettime(CLOCK_MONOTONIC, &t1);
		long ms = (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);
		char l[PATH_MAX_ + 160], rate[32] = "";
		if (ms > 0 && s_bytes > 65536)
			snprintf(rate, sizeof(rate), ", %lld KB/s", s_bytes * 1000 / 1024 / ms);
		snprintf(l, sizeof(l), "%s %.200s%s%s -> %d%s, %ld ms, %lld KB%s [%.47s]", m, r.raw_path,
		         strcmp(m, "PROPFIND") ? "" : " depth ", strcmp(m, "PROPFIND") ? "" : r.depth, s_status,
		         ok ? "" : " (falhou)", ms, s_bytes / 1024, rate, r.ua);
		C->log(l, C->ctx);
	}
	return ok && r.keep_alive && !b.error;
#undef r
}

/* ---------------- ciclo principal ---------------- */

int webdav_run(const webdav_cfg_t *cfg)
{
	C = cfg;
	int ls = socket(AF_INET, SOCK_STREAM, 0);
	if (ls < 0)
		return -1;
	int one = 1;
	setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(cfg->port), .sin_addr.s_addr = htonl(INADDR_ANY) };
	if (bind(ls, (struct sockaddr *)&a, sizeof(a)) != 0 || listen(ls, 4) != 0) {
		close(ls);
		return -1;
	}
	conn_t *conns = calloc(MAX_CONN, sizeof(conn_t));
	s_io = malloc(IO_SZ);
	S = calloc(1, sizeof(scratch_t));
	if (!conns || !s_io || !S) {
		free(conns);
		free(s_io);
		free(S);
		s_io = NULL;
		S = NULL;
		close(ls);
		return -1;
	}
	for (int i = 0; i < MAX_CONN; i++)
		conns[i].fd = -1;
	s_last_ip = 0;

	while (!*cfg->stop) {
		fd_set rd;
		FD_ZERO(&rd);
		FD_SET(ls, &rd);
		int mx = ls;
		for (int i = 0; i < MAX_CONN; i++)
			if (conns[i].fd >= 0) {
				FD_SET(conns[i].fd, &rd);
				if (conns[i].fd > mx) mx = conns[i].fd;
			}
		struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
		int n = select(mx + 1, &rd, NULL, NULL, &tv);
		if (n <= 0)
			continue;
		/* primeiro os pedidos que já chegaram */
		for (int i = 0; i < MAX_CONN; i++) {
			conn_t *c = &conns[i];
			if (c->fd < 0 || !FD_ISSET(c->fd, &rd))
				continue;
			/* atender todos os pedidos já recebidos nesta ligação */
			do {
				if (!handle(c)) {
					close(c->fd);
					c->fd = -1;
					break;
				}
			} while (c->pos < c->len && !*cfg->stop);
			if (c->fd >= 0) {
				c->last = time(NULL);
				c->served = true;
			}
		}
		/* depois as ligações novas. Se não há lugar, fecha-se a ligação
		 * parada há mais tempo (nunca uma com um pedido à espera); se todas
		 * têm pedidos, a nova espera na fila do listen. */
		if (FD_ISSET(ls, &rd)) {
			int slot = -1;
			for (int i = 0; i < MAX_CONN && slot < 0; i++)
				if (conns[i].fd < 0) slot = i;
			if (slot < 0) {
				/* só se fecha uma ligação parada: já atendida, ou calada há 5 s
				 * (uma ligação acabada de abrir ainda vai mandar o pedido) */
				time_t now = time(NULL);
				for (int i = 0; i < MAX_CONN; i++) {
					bool idle = !FD_ISSET(conns[i].fd, &rd) && (conns[i].served || now - conns[i].last >= 5);
					if (idle && (slot < 0 || conns[i].last < conns[slot].last))
						slot = i;
				}
				if (slot >= 0) {
					close(conns[slot].fd);
					conns[slot].fd = -1;
				}
			}
			if (slot >= 0) {
				struct sockaddr_in pa;
				socklen_t pl = sizeof(pa);
				int fd = accept(ls, (struct sockaddr *)&pa, &pl);
				if (fd >= 0) {
					struct timeval to = { .tv_sec = 20 };
					setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
					setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));
					conns[slot].fd = fd;
					conns[slot].pos = conns[slot].len = 0;
					conns[slot].ip = pa.sin_addr.s_addr;
					conns[slot].last = time(NULL);
					conns[slot].served = false;
				}
			}
		}
	}
	for (int i = 0; i < MAX_CONN; i++)
		if (conns[i].fd >= 0) close(conns[i].fd);
	close(ls);
	free(conns);
	free(s_io);
	free(S);
	s_io = NULL;
	S = NULL;
	return 0;
}
