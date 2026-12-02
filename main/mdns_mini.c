#include "mdns_mini.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define MDNS_GROUP "224.0.0.251"

void (*mdns_mini_log)(const char *line);

static void logf_(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void logf_(const char *fmt, ...)
{
	if (!mdns_mini_log)
		return;
	char b[120];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	mdns_mini_log(b);
}

/* Lê um nome DNS (com ponteiros) para "a.b.c". Devolve a posição a seguir. */
static int read_name(const uint8_t *m, int len, int pos, char *out, int cap)
{
	int n = 0, ret = -1, jumps = 0;
	while (pos < len) {
		uint8_t l = m[pos];
		if (l == 0) {
			if (ret < 0) ret = pos + 1;
			break;
		}
		if ((l & 0xC0) == 0xC0) {
			if (pos + 1 >= len || ++jumps > 8) return -1;
			if (ret < 0) ret = pos + 2;
			pos = ((l & 0x3F) << 8) | m[pos + 1];
			continue;
		}
		if (pos + 1 + l > len || n + l + 2 > cap) return -1;
		if (n) out[n++] = '.';
		memcpy(out + n, m + pos + 1, l);
		n += l;
		pos += 1 + l;
	}
	out[n] = 0;
	return ret;
}

static int put_name(uint8_t *o, int cap, const char *host)
{
	int n = 0, hl = strlen(host);
	if (hl + 8 > cap) return -1;
	o[n++] = hl;
	memcpy(o + n, host, hl);
	n += hl;
	o[n++] = 5;
	memcpy(o + n, "local", 5);
	n += 5;
	o[n++] = 0;
	return n;
}

static int put_answer(uint8_t *o, int cap, const char *host, uint32_t ip, bool flush)
{
	int n = put_name(o, cap, host);
	if (n < 0 || n + 14 > cap) return -1;
	o[n++] = 0; o[n++] = 1;                      /* A */
	o[n++] = flush ? 0x80 : 0; o[n++] = 1;       /* IN (+ apagar o que havia) */
	o[n++] = 0; o[n++] = 0; o[n++] = 0; o[n++] = 120; /* TTL 120 s */
	o[n++] = 0; o[n++] = 4;
	memcpy(o + n, &ip, 4);
	return n + 4;
}

int mdns_mini_answer(const char *host, uint32_t ip, const uint8_t *q, int qlen, uint8_t *out, int cap,
                     bool legacy)
{
	if (qlen < 12 || (q[2] & 0x80))
		return 0; /* curto de mais, ou é uma resposta */
	int qd = (q[4] << 8) | q[5], pos = 12;
	char want[80], name[260];
	snprintf(want, sizeof(want), "%s.local", host);
	for (int i = 0; i < qd; i++) {
		int qstart = pos;
		pos = read_name(q, qlen, pos, name, sizeof(name));
		if (pos < 0 || pos + 4 > qlen)
			return 0;
		int type = (q[pos] << 8) | q[pos + 1];
		pos += 4;
		if (strcasecmp(name, want) || (type != 1 && type != 255))
			continue;
		/* cabeçalho: resposta com autoridade */
		memset(out, 0, 12);
		if (legacy) { out[0] = q[0]; out[1] = q[1]; }
		out[2] = 0x84;
		out[7] = 1; /* uma resposta */
		int n = 12;
		if (legacy) {
			/* resposta "à antiga" (porta de origem não é 5353): repetir a pergunta */
			int ql = pos - qstart;
			if (n + ql > cap) return 0;
			memcpy(out + n, q + qstart, ql);
			out[n + ql - 2] &= 0x7F; /* sem o bit de resposta directa */
			n += ql;
			out[5] = 1;
		}
		int a = put_answer(out + n, cap - n, host, ip, !legacy);
		return a < 0 ? 0 : n + a;
	}
	return 0;
}

int mdns_mini_run(const char *host, uint32_t ip, int port, volatile bool *stop)
{
	int s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0)
		return -1;
	int one = 1;
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = htonl(INADDR_ANY) };
	if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
		logf_("mDNS: não consegui abrir a porta %d", port);
		close(s);
		return -1;
	}
	struct ip_mreq mr;
	mr.imr_multiaddr.s_addr = inet_addr(MDNS_GROUP);
	mr.imr_interface.s_addr = ip;
	if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mr, sizeof(mr)) != 0)
		logf_("mDNS: não consegui entrar no grupo multicast");
	struct in_addr me = { .s_addr = ip };
	logf_("mDNS: a responder por %s.local com %s", host, inet_ntoa(me));
	unsigned seen = 0, answered = 0;
	uint8_t ttl = 255;
	setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
	struct timeval tv = { .tv_sec = 0, .tv_usec = 250000 };
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

	struct sockaddr_in group = { .sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = inet_addr(MDNS_GROUP) };
	uint8_t q[512], o[512];
	/* anunciar ao arrancar (duas vezes, como pede a norma) */
	for (int i = 0; i < 2; i++) {
		memset(o, 0, 12);
		o[2] = 0x84;
		o[7] = 1;
		int n = put_answer(o + 12, sizeof(o) - 12, host, ip, true);
		if (n > 0)
			sendto(s, o, 12 + n, 0, (struct sockaddr *)&group, sizeof(group));
		if (!i) {
			struct timeval w = { .tv_sec = 1 };
			select(0, NULL, NULL, NULL, &w);
		}
	}
	while (!*stop) {
		struct sockaddr_in from;
		socklen_t fl = sizeof(from);
		int n = recvfrom(s, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);
		if (n <= 0)
			continue;
		if (++seen == 1)
			logf_("mDNS: recebi o primeiro pacote da rede (de %s)", inet_ntoa(from.sin_addr));
		bool legacy = ntohs(from.sin_port) != 5353;
		int r = mdns_mini_answer(host, ip, q, n, o, sizeof(o), legacy);
		if (r <= 0)
			continue;
		if (++answered <= 10)
			logf_("mDNS: pergunta por %s.local de %s, respondi%s", host, inet_ntoa(from.sin_addr),
			      legacy ? " (directo)" : "");
		if (legacy)
			sendto(s, o, r, 0, (struct sockaddr *)&from, fl);
		else
			sendto(s, o, r, 0, (struct sockaddr *)&group, sizeof(group));
	}
	setsockopt(s, IPPROTO_IP, IP_DROP_MEMBERSHIP, &mr, sizeof(mr));
	close(s);
	return 0;
}
