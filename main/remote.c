#include "remote.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "keycodes.h"

static const struct {
	const char *key, *name;
} ACT[RA_COUNT] = {
	[RA_NONE] = { "", "" },
	[RA_POWER] = { "LIGAR", "Ligar ou desligar" },
	[RA_VOL_UP] = { "VOLUME_MAIS", "Volume mais" },
	[RA_VOL_DOWN] = { "VOLUME_MENOS", "Volume menos" },
	[RA_MUTE] = { "SILENCIO", "Silêncio" },
	[RA_CH_UP] = { "CANAL_MAIS", "Canal mais" },
	[RA_CH_DOWN] = { "CANAL_MENOS", "Canal menos" },
	[RA_UP] = { "CIMA", "Cima" },
	[RA_DOWN] = { "BAIXO", "Baixo" },
	[RA_LEFT] = { "ESQUERDA", "Esquerda" },
	[RA_RIGHT] = { "DIREITA", "Direita" },
	[RA_OK] = { "OK", "OK" },
	[RA_BACK] = { "VOLTAR", "Voltar" },
	[RA_HOME] = { "INICIO", "Início" },
	[RA_MENU] = { "MENU", "Menu" },
	[RA_INPUT] = { "ENTRADA", "Entrada" },
	[RA_PLAYPAUSE] = { "REPRODUZIR", "Reproduzir ou pausa" },
	[RA_STOP] = { "PARAR", "Parar" },
	[RA_INFO] = { "INFO", "Informação" },
	[RA_GUIDE] = { "GUIA", "Guia" },
	[RA_EXIT] = { "SAIR", "Sair" },
	[RA_0] = { "0", "0" }, [RA_1] = { "1", "1" }, [RA_2] = { "2", "2" }, [RA_3] = { "3", "3" },
	[RA_4] = { "4", "4" }, [RA_5] = { "5", "5" }, [RA_6] = { "6", "6" }, [RA_7] = { "7", "7" },
	[RA_8] = { "8", "8" }, [RA_9] = { "9", "9" },
};

const char *remote_action_name(remote_action_t a)
{
	return a > RA_NONE && a < RA_COUNT ? ACT[a].name : "";
}

const char *remote_action_key(remote_action_t a)
{
	return a > RA_NONE && a < RA_COUNT ? ACT[a].key : "";
}

remote_action_t remote_key_action(uint16_t code, uint16_t base)
{
	switch (code) {
	case KEY_UP: return RA_UP;
	case KEY_DOWN: return RA_DOWN;
	case KEY_LEFT: return RA_LEFT;
	case KEY_RIGHT: return RA_RIGHT;
	case KEY_ENTER: return RA_OK;
	case KEY_BACKSPACE: return RA_BACK;
	default: break;
	}
	if (base >= '0' && base <= '9')
		return (remote_action_t)(RA_0 + (base - '0'));
	switch (base) {
	case ';': return RA_UP;
	case '.': return RA_DOWN;
	case ',': return RA_LEFT;
	case '/': return RA_RIGHT;
	case ' ': return RA_PLAYPAUSE;
	case ']': return RA_VOL_UP;
	case '[': return RA_VOL_DOWN;
	case '=': return RA_CH_UP;
	case '-': return RA_CH_DOWN;
	case 'p': return RA_POWER;
	case 's': return RA_MUTE;
	case 'h': return RA_HOME;
	case 'm': return RA_MENU;
	case 'f': return RA_INPUT;
	case 'x': return RA_STOP;
	case 'i': return RA_INFO;
	case 'g': return RA_GUIDE;
	case 'e': return RA_EXIT;
	default: return RA_NONE;
	}
}

/* Televisões por infravermelhos. Os códigos são os comandos de origem de
 * cada marca, tal como as bases de códigos públicas os dão (NEC e Samsung
 * já convertidos para o byte que se manda, com o bit menos significativo
 * primeiro). Onde não há a certeza de um código, a tecla fica de fora. */
typedef struct {
	const char *name;
	remote_proto_t proto;
	uint16_t address;
	const uint8_t (*codes)[2];
	int n;
} tv_t;

/* LG, NEC 0x04 (os códigos do comando do relógio CSD) */
static const uint8_t TV_LG[][2] = {
	{ RA_POWER, 0x08 }, { RA_VOL_UP, 0x02 }, { RA_VOL_DOWN, 0x03 }, { RA_MUTE, 0x09 },
	{ RA_CH_UP, 0x00 }, { RA_CH_DOWN, 0x01 }, { RA_UP, 0x40 }, { RA_DOWN, 0x41 },
	{ RA_LEFT, 0x07 }, { RA_RIGHT, 0x06 }, { RA_OK, 0x44 }, { RA_BACK, 0x28 },
	{ RA_HOME, 0x7C }, { RA_MENU, 0x43 }, { RA_INPUT, 0x0B }, { RA_PLAYPAUSE, 0xB0 },
	{ RA_STOP, 0xB1 }, { RA_INFO, 0xAA }, { RA_GUIDE, 0xAB }, { RA_EXIT, 0x5B },
	{ RA_0, 0x10 }, { RA_1, 0x11 }, { RA_2, 0x12 }, { RA_3, 0x13 }, { RA_4, 0x14 },
	{ RA_5, 0x15 }, { RA_6, 0x16 }, { RA_7, 0x17 }, { RA_8, 0x18 }, { RA_9, 0x19 },
};

/* Samsung, protocolo Samsung, endereço 0x07 (E0E0...) */
static const uint8_t TV_SAMSUNG[][2] = {
	{ RA_POWER, 0x02 }, { RA_VOL_UP, 0x07 }, { RA_VOL_DOWN, 0x0B }, { RA_MUTE, 0x0F },
	{ RA_CH_UP, 0x12 }, { RA_CH_DOWN, 0x10 }, { RA_UP, 0x60 }, { RA_DOWN, 0x61 },
	{ RA_LEFT, 0x65 }, { RA_RIGHT, 0x62 }, { RA_OK, 0x68 }, { RA_BACK, 0x58 },
	{ RA_HOME, 0x79 }, { RA_MENU, 0x1A }, { RA_INPUT, 0x01 }, { RA_PLAYPAUSE, 0x47 },
	{ RA_STOP, 0x46 }, { RA_INFO, 0x1F }, { RA_GUIDE, 0x4F }, { RA_EXIT, 0x2D },
	{ RA_0, 0x11 }, { RA_1, 0x04 }, { RA_2, 0x05 }, { RA_3, 0x06 }, { RA_4, 0x08 },
	{ RA_5, 0x09 }, { RA_6, 0x0A }, { RA_7, 0x0C }, { RA_8, 0x0D }, { RA_9, 0x0E },
};

/* Sony, SIRC de 12 bits, endereço 1 */
static const uint8_t TV_SONY[][2] = {
	{ RA_POWER, 21 }, { RA_VOL_UP, 18 }, { RA_VOL_DOWN, 19 }, { RA_MUTE, 20 },
	{ RA_CH_UP, 16 }, { RA_CH_DOWN, 17 }, { RA_INPUT, 37 },
	{ RA_1, 0 }, { RA_2, 1 }, { RA_3, 2 }, { RA_4, 3 }, { RA_5, 4 },
	{ RA_6, 5 }, { RA_7, 6 }, { RA_8, 7 }, { RA_9, 8 }, { RA_0, 9 },
};

/* Philips, RC5, endereço 0 */
static const uint8_t TV_PHILIPS[][2] = {
	{ RA_POWER, 12 }, { RA_VOL_UP, 16 }, { RA_VOL_DOWN, 17 }, { RA_MUTE, 13 },
	{ RA_CH_UP, 32 }, { RA_CH_DOWN, 33 },
	{ RA_0, 0 }, { RA_1, 1 }, { RA_2, 2 }, { RA_3, 3 }, { RA_4, 4 },
	{ RA_5, 5 }, { RA_6, 6 }, { RA_7, 7 }, { RA_8, 8 }, { RA_9, 9 },
};

/* Toshiba, NEC 0x40 (02FD...) */
static const uint8_t TV_TOSHIBA[][2] = {
	{ RA_POWER, 0x12 }, { RA_VOL_UP, 0x1A }, { RA_VOL_DOWN, 0x1E }, { RA_MUTE, 0x10 },
	{ RA_CH_UP, 0x1B }, { RA_CH_DOWN, 0x1F },
	{ RA_0, 0x00 }, { RA_1, 0x01 }, { RA_2, 0x02 }, { RA_3, 0x03 }, { RA_4, 0x04 },
	{ RA_5, 0x05 }, { RA_6, 0x06 }, { RA_7, 0x07 }, { RA_8, 0x08 }, { RA_9, 0x09 },
};

/* Hisense (VIDAA, os modelos europeus), NEC estendido 0xBF00 (00 BF):
 * códigos da base de dados Flipper-IRDB (TVs/Hisense) */
static const uint8_t TV_HISENSE[][2] = {
	{ RA_POWER, 0x0D }, { RA_VOL_UP, 0x44 }, { RA_VOL_DOWN, 0x43 }, { RA_MUTE, 0x0E },
	{ RA_CH_UP, 0x4A }, { RA_CH_DOWN, 0x4B }, { RA_UP, 0x16 }, { RA_DOWN, 0x17 },
	{ RA_LEFT, 0x19 }, { RA_RIGHT, 0x18 }, { RA_OK, 0x15 }, { RA_BACK, 0x48 },
	{ RA_HOME, 0x20 }, { RA_MENU, 0x14 }, { RA_INPUT, 0x12 }, { RA_PLAYPAUSE, 0xA8 },
	{ RA_STOP, 0x5A }, { RA_INFO, 0x0C }, { RA_GUIDE, 0x1D }, { RA_EXIT, 0x5C },
	{ RA_0, 0x00 }, { RA_1, 0x01 }, { RA_2, 0x02 }, { RA_3, 0x03 }, { RA_4, 0x04 },
	{ RA_5, 0x05 }, { RA_6, 0x06 }, { RA_7, 0x07 }, { RA_8, 0x08 }, { RA_9, 0x09 },
};

#define TV(n, pr, ad, t) { n, pr, ad, t, (int)(sizeof(t) / sizeof(t[0])) }
static const tv_t TVS[] = {
	TV("Televisão LG, infravermelhos", RP_NEC, 0x04, TV_LG),
	TV("Televisão Samsung, infravermelhos", RP_SAMSUNG, 0x07, TV_SAMSUNG),
	TV("Televisão Sony, infravermelhos", RP_SONY, 1, TV_SONY),
	TV("Televisão Philips, infravermelhos", RP_RC5, 0, TV_PHILIPS),
	TV("Televisão Toshiba, infravermelhos", RP_NEC, 0x40, TV_TOSHIBA),
	TV("Televisão Hisense, infravermelhos", RP_NEC, 0xBF00, TV_HISENSE),
};
#define N_TVS ((int)(sizeof(TVS) / sizeof(TVS[0])))

const char *remote_proto_name(remote_proto_t p)
{
	switch (p) {
	case RP_SAMSUNG: return "Samsung";
	case RP_SONY: return "Sony";
	case RP_RC5: return "RC5";
	default: return "NEC";
	}
}

typedef struct {
	int32_t *out;
	int n, max;
} frame_t;

static void emit(frame_t *f, int32_t us)
{
	if (f->n > 0 && ((f->out[f->n - 1] > 0) == (us > 0))) {
		f->out[f->n - 1] += us; /* do mesmo tipo: junta */
		return;
	}
	if (f->n < f->max)
		f->out[f->n] = us;
	f->n++;
}

/* NEC e Samsung: 32 bits, o menos significativo primeiro */
static void pulse_distance(frame_t *f, int32_t hm, int32_t hs, uint32_t data)
{
	emit(f, hm);
	emit(f, -hs);
	for (int i = 0; i < 32; i++) {
		emit(f, 560);
		emit(f, (data >> i) & 1 ? -1690 : -560);
	}
	emit(f, 560);
}

int remote_ir_frame(remote_proto_t proto, uint16_t addr, uint8_t cmd, bool toggle, int32_t *out, int max)
{
	frame_t f = { out, 0, max };
	switch (proto) {
	case RP_SAMSUNG: {
		uint8_t a = (uint8_t)addr;
		pulse_distance(&f, 4500, 4500,
		               (uint32_t)a | ((uint32_t)a << 8) | ((uint32_t)cmd << 16) | ((uint32_t)(uint8_t)~cmd << 24));
		break;
	}
	case RP_SONY: {
		/* 7 bits do comando e 5 do endereço, o menos significativo primeiro; 3 vezes, de 45 em 45 ms */
		uint32_t data = (cmd & 0x7Fu) | ((uint32_t)(addr & 0x1F) << 7);
		for (int r = 0; r < 3; r++) {
			int32_t len = 2400;
			emit(&f, 2400);
			for (int i = 0; i < 12; i++) {
				int32_t m = (data >> i) & 1 ? 1200 : 600;
				emit(&f, -600);
				emit(&f, m);
				len += 600 + m;
			}
			if (r < 2)
				emit(&f, -(45000 - len));
		}
		break;
	}
	case RP_RC5: {
		/* 14 bits, o mais significativo primeiro: 1, campo (comando < 64), alternância, endereço, comando;
		 * 1 = espaço e marca, 0 = marca e espaço (889 µs cada) */
		uint16_t data = (uint16_t)((1u << 13) | ((cmd & 0x40) ? 0 : 1u << 12) | (toggle ? 1u << 11 : 0) |
		                           ((addr & 0x1Fu) << 6) | (cmd & 0x3Fu));
		for (int i = 13; i >= 0; i--) {
			if ((data >> i) & 1) {
				if (f.n) /* o espaço inicial não conta */
					emit(&f, -889);
				emit(&f, 889);
			} else {
				emit(&f, 889);
				emit(&f, -889);
			}
		}
		if (f.n && f.n <= f.max && f.out[f.n - 1] < 0)
			f.n--; /* termina numa marca */
		break;
	}
	default: {
		uint32_t data;
		if (addr > 0xFF) /* NEC estendido: 16 bits de endereço */
			data = (uint32_t)addr | ((uint32_t)cmd << 16) | ((uint32_t)(uint8_t)~cmd << 24);
		else
			data = (uint32_t)addr | ((uint32_t)(uint8_t)~addr << 8) | ((uint32_t)cmd << 16) |
			       ((uint32_t)(uint8_t)~cmd << 24);
		pulse_distance(&f, 9000, 4500, data);
		break;
	}
	}
	return f.n <= max ? f.n : 0;
}

unsigned remote_ir_carrier(remote_proto_t proto)
{
	return proto == RP_SONY ? 40000 : proto == RP_RC5 ? 36000 : 38000;
}

int remote_builtin_ir_count(void)
{
	return N_TVS;
}

int remote_builtin_count(void)
{
	return N_TVS + 3;
}

void remote_builtin(int i, remote_profile_t *p)
{
	memset(p, 0, sizeof(*p));
	for (int a = 0; a < RA_COUNT; a++)
		p->code[a] = REMOTE_NO_CODE;
	if (i >= 0 && i < N_TVS) {
		const tv_t *t = &TVS[i];
		snprintf(p->name, sizeof(p->name), "%s", t->name);
		p->kind = RK_IR;
		p->proto = t->proto;
		p->address = t->address;
		for (int k = 0; k < t->n; k++)
			p->code[t->codes[k][0]] = t->codes[k][1];
		return;
	}
	switch (i - N_TVS) {
	case 0:
		snprintf(p->name, sizeof(p->name), "Box Android, Bluetooth");
		p->kind = RK_BOX;
		break;
	case 1:
		snprintf(p->name, sizeof(p->name), "Apple TV, Bluetooth");
		p->kind = RK_APPLETV;
		break;
	default:
		snprintf(p->name, sizeof(p->name), "Teclado para smartphone, Bluetooth");
		p->kind = RK_PHONE;
		break;
	}
}

static char *trim(char *s)
{
	while (*s == ' ' || *s == '\t')
		s++;
	char *e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r'))
		*--e = 0;
	return s;
}

/* "ENDEREÇO" e "ENDERECO", "SILÊNCIO" e "SILENCIO", "INÍCIO"...: tira os
 * acentos das palavras-chave e passa a maiúsculas. */
static void keyword(const char *in, char *out, size_t cap)
{
	size_t n = 0;
	for (const unsigned char *p = (const unsigned char *)in; *p && n + 1 < cap; p++) {
		if (*p == 0xC3 && p[1]) {
			unsigned char c = p[1];
			char r = 0;
			if (c == 0x81 || c == 0x80 || c == 0x82 || c == 0x83 || c == 0xA1 || c == 0xA0 || c == 0xA2 || c == 0xA3)
				r = 'A';
			else if (c == 0x89 || c == 0x8A || c == 0xA9 || c == 0xAA)
				r = 'E';
			else if (c == 0x8D || c == 0xAD)
				r = 'I';
			else if (c == 0x93 || c == 0x94 || c == 0x95 || c == 0xB3 || c == 0xB4 || c == 0xB5)
				r = 'O';
			else if (c == 0x9A || c == 0xBA)
				r = 'U';
			else if (c == 0x87 || c == 0xA7)
				r = 'C';
			if (r) {
				out[n++] = r;
				p++;
				continue;
			}
		}
		out[n++] = (char)(*p == ' ' || *p == '-' ? '_' : toupper(*p));
	}
	out[n] = 0;
}

static bool number(const char *s, unsigned long *v)
{
	char *end;
	if (!*s)
		return false;
	*v = strtoul(s, &end, 0);
	return *trim(end) == 0;
}

bool remote_parse(const char *text, remote_profile_t *p, char *err, size_t errcap)
{
	memset(p, 0, sizeof(*p));
	for (int a = 0; a < RA_COUNT; a++)
		p->code[a] = REMOTE_NO_CODE;
	p->kind = RK_IR;
	bool have_addr = false, have_name = false;
	int line = 0, keys = 0;
	const char *s = text;
	if (!strncmp(s, "\xEF\xBB\xBF", 3))
		s += 3;
	while (*s) {
		const char *e = strchr(s, '\n');
		size_t len = e ? (size_t)(e - s) : strlen(s);
		char buf[160];
		if (len >= sizeof(buf))
			len = sizeof(buf) - 1;
		memcpy(buf, s, len);
		buf[len] = 0;
		s = e ? e + 1 : s + strlen(s);
		line++;
		char *l = trim(buf);
		if (!*l || *l == '#')
			continue;
		char *colon = strchr(l, ':');
		if (!colon) {
			snprintf(err, errcap, "Linha %d: falta o sinal de dois pontos.", line);
			return false;
		}
		*colon = 0;
		char kw[32];
		keyword(trim(l), kw, sizeof(kw));
		char *val = trim(colon + 1);
		unsigned long v;
		if (!strcmp(kw, "COMANDO")) {
			snprintf(p->name, sizeof(p->name), "%s", val);
			have_name = *val != 0;
		} else if (!strcmp(kw, "PROTOCOLO")) {
			char pr[16];
			keyword(val, pr, sizeof(pr));
			if (!strcmp(pr, "NEC"))
				p->proto = RP_NEC;
			else if (!strcmp(pr, "SAMSUNG"))
				p->proto = RP_SAMSUNG;
			else if (!strcmp(pr, "SONY") || !strcmp(pr, "SIRC"))
				p->proto = RP_SONY;
			else if (!strcmp(pr, "RC5"))
				p->proto = RP_RC5;
			else {
				snprintf(err, errcap, "Linha %d: protocolo desconhecido; conhecem-se NEC, SAMSUNG, SONY e RC5.", line);
				return false;
			}
		} else if (!strcmp(kw, "ENDERECO")) {
			if (!number(val, &v) || v > 0xFFFF) {
				snprintf(err, errcap, "Linha %d: o endereço tem de ser um número até 0xFFFF.", line);
				return false;
			}
			p->address = (uint16_t)v;
			have_addr = true;
		} else {
			remote_action_t a = RA_NONE;
			for (int i = 1; i < RA_COUNT; i++)
				if (!strcmp(kw, ACT[i].key)) {
					a = (remote_action_t)i;
					break;
				}
			if (a == RA_NONE) {
				snprintf(err, errcap, "Linha %d: tecla desconhecida, %s.", line, l);
				return false;
			}
			if (!number(val, &v) || v > 0xFF) {
				snprintf(err, errcap, "Linha %d: o código tem de ser um número até 0xFF.", line);
				return false;
			}
			p->code[a] = (uint16_t)v;
			keys++;
		}
	}
	if (!have_name) {
		snprintf(err, errcap, "Falta a linha COMANDO, com o nome.");
		return false;
	}
	if (!have_addr) {
		snprintf(err, errcap, "Falta a linha ENDERECO.");
		return false;
	}
	if (!keys) {
		snprintf(err, errcap, "Não tem nenhuma tecla.");
		return false;
	}
	/* limites de cada protocolo */
	unsigned amax = p->proto == RP_SONY || p->proto == RP_RC5 ? 31 : p->proto == RP_SAMSUNG ? 0xFF : 0xFFFF;
	if (p->address > amax) {
		snprintf(err, errcap, "O endereço é grande de mais para o protocolo %s (máximo %u).",
		         remote_proto_name(p->proto), amax);
		return false;
	}
	if (p->proto == RP_SONY || p->proto == RP_RC5)
		for (int a = 1; a < RA_COUNT; a++)
			if (p->code[a] != REMOTE_NO_CODE && p->code[a] > 127) {
				snprintf(err, errcap, "%s: o código é grande de mais para o protocolo %s (máximo 127).",
				         ACT[a].key, remote_proto_name(p->proto));
				return false;
			}
	return true;
}

/* Bluetooth. Teclado (página 0x07): setas 0x4F-0x52, Enter 0x28, Esc 0x29,
 * 1-9 0x1E-0x26, 0 0x27. Multimédia (página 0x0C): ligar 0x30, menu 0x40,
 * canal 0x9C/0x9D, parar 0xB7, reproduzir/pausa 0xCD, silêncio 0xE2,
 * volume 0xE9/0xEA, início 0x223, voltar 0x224, guia 0x8D, info 0x1BD. */
bool remote_hid_usage(remote_kind_t kind, remote_action_t a, uint16_t *usage, bool *consumer)
{
	*consumer = false;
	switch (a) {
	case RA_UP: *usage = 0x52; return true;
	case RA_DOWN: *usage = 0x51; return true;
	case RA_LEFT: *usage = 0x50; return true;
	case RA_RIGHT: *usage = 0x4F; return true;
	case RA_OK: *usage = 0x28; return true;
	case RA_EXIT: *usage = 0x29; return true;
	default: break;
	}
	if (a >= RA_1 && a <= RA_9) {
		*usage = (uint16_t)(0x1E + (a - RA_1));
		return true;
	}
	if (a == RA_0) {
		*usage = 0x27;
		return true;
	}
	*consumer = true;
	switch (a) {
	case RA_BACK:
		/* a box Android tem o botão Voltar (AC Back); a Apple TV e o iPhone
		 * voltam atrás com o Esc do teclado */
		if (kind == RK_BOX) {
			*usage = 0x224;
		} else {
			*consumer = false;
			*usage = 0x29;
		}
		return true;
	case RA_HOME: *usage = 0x223; return true;
	case RA_MENU: *usage = 0x40; return true;
	case RA_PLAYPAUSE: *usage = 0xCD; return true;
	case RA_STOP: *usage = 0xB7; return true;
	case RA_VOL_UP: *usage = 0xE9; return true;
	case RA_VOL_DOWN: *usage = 0xEA; return true;
	case RA_MUTE: *usage = 0xE2; return true;
	case RA_POWER:
		if (kind == RK_PHONE)
			return false;
		*usage = 0x30;
		return true;
	case RA_CH_UP:
		if (kind != RK_BOX)
			return false;
		*usage = 0x9C;
		return true;
	case RA_CH_DOWN:
		if (kind != RK_BOX)
			return false;
		*usage = 0x9D;
		return true;
	case RA_GUIDE:
		if (kind != RK_BOX)
			return false;
		*usage = 0x8D;
		return true;
	case RA_INFO:
		if (kind != RK_BOX)
			return false;
		*usage = 0x1BD;
		return true;
	default:
		return false;
	}
}

bool remote_ascii_key(char c, uint8_t *key, uint8_t *mod)
{
	static const char *UNSHIFT = "1234567890\n\x1b\b\t -=[]\\#;'`,./";
	static const char *SHIFTED = "!@#$%^&*()\n\x1b\b\t _+{}|~:\"~<>?";
	*mod = 0;
	if (c >= 'a' && c <= 'z') {
		*key = (uint8_t)(0x04 + (c - 'a'));
		return true;
	}
	if (c >= 'A' && c <= 'Z') {
		*key = (uint8_t)(0x04 + (c - 'A'));
		*mod = 0x02;
		return true;
	}
	/* a partir de 0x1E: 1..0, Enter, Esc, apagar, Tab, espaço, - = [ ] \ # ; ' ` , . / */
	for (int i = 0; UNSHIFT[i]; i++) {
		if (i == 20) /* o # não-americano (0x32): não se usa */
			continue;
		if (c == UNSHIFT[i]) {
			*key = (uint8_t)(0x1E + i);
			return true;
		}
	}
	for (int i = 0; SHIFTED[i]; i++) {
		if (i >= 10 && i <= 14)
			continue; /* Enter, Esc, apagar, Tab, espaço: sem Shift */
		if (i == 20)
			continue; /* tecla não-americana */
		if (c == SHIFTED[i]) {
			*key = (uint8_t)(0x1E + i);
			*mod = 0x02;
			return true;
		}
	}
	return false;
}
