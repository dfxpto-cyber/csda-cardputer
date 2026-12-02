#pragma once
/*
 * Comando: perfis dos aparelhos (televisões por infravermelhos, boxes e
 * Apple TV por Bluetooth, teclado para smartphones) e o que cada tecla do
 * Cardputer faz. Portátil: testado no PC (tests/host/test_remote.c).
 *
 * Perfis de infravermelhos no cartão, pasta comandos, ficheiros .txt:
 *
 *     COMANDO: Televisão da sala
 *     PROTOCOLO: NEC            (NEC, SAMSUNG, SONY ou RC5)
 *     ENDERECO: 0x04
 *     LIGAR: 0x08
 *     VOLUME_MAIS: 0x02
 *     ...
 *
 * (nomes das teclas em remote_action_key(); # é comentário; sem PROTOCOLO
 * é NEC; ENDERECO com mais de 8 bits é NEC estendido, sem o endereço
 * invertido; SONY é o de 12 bits, endereço até 31 e códigos até 127; RC5
 * tem endereço até 31 e códigos até 127).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	RA_NONE = 0,
	RA_POWER, RA_VOL_UP, RA_VOL_DOWN, RA_MUTE, RA_CH_UP, RA_CH_DOWN,
	RA_UP, RA_DOWN, RA_LEFT, RA_RIGHT, RA_OK, RA_BACK, RA_HOME, RA_MENU,
	RA_INPUT, RA_PLAYPAUSE, RA_STOP, RA_INFO, RA_GUIDE, RA_EXIT,
	RA_0, RA_1, RA_2, RA_3, RA_4, RA_5, RA_6, RA_7, RA_8, RA_9,
	RA_COUNT
} remote_action_t;

typedef enum { RK_IR = 0, RK_BOX, RK_APPLETV, RK_PHONE } remote_kind_t;

/* protocolos de infravermelhos */
typedef enum { RP_NEC = 0, RP_SAMSUNG, RP_SONY, RP_RC5 } remote_proto_t;

#define REMOTE_NO_CODE 0xFFFF

typedef struct {
	char name[48];
	remote_kind_t kind;
	remote_proto_t proto;        /* infravermelhos */
	uint16_t address;            /* infravermelhos: endereço NEC (8 ou 16 bits) */
	uint16_t code[RA_COUNT];     /* infravermelhos: comando NEC, ou REMOTE_NO_CODE */
} remote_profile_t;

/* Nome falado da acção ("Volume mais"). */
const char *remote_action_name(remote_action_t a);
/* Nome da acção nos ficheiros (VOLUME_MAIS). */
const char *remote_action_key(remote_action_t a);
/* Acção de uma tecla do Cardputer no modo comando (base, código, Fn). */
remote_action_t remote_key_action(uint16_t code, uint16_t base);

/* Perfis do firmware: primeiro as televisões por infravermelhos (LG,
 * Samsung, Sony, Philips, Toshiba, Hisense: remote_builtin_ir_count()), depois a
 * box Android (Digi), a Apple TV e o teclado para smartphones. */
int remote_builtin_ir_count(void);
int remote_builtin_count(void);
void remote_builtin(int i, remote_profile_t *p);

/* Nome falado do protocolo ("NEC"). */
const char *remote_proto_name(remote_proto_t p);

/* Trama de infravermelhos: durações em µs, positivas as marcas (portadora
 * ligada) e negativas os espaços, já juntas quando seguidas. toggle: o bit
 * de alternância do RC5 (muda a cada tecla). Devolve o número de durações
 * (0 se não couber). Portadora: remote_ir_carrier(). */
int remote_ir_frame(remote_proto_t proto, uint16_t addr, uint8_t cmd, bool toggle, int32_t *out, int max);
unsigned remote_ir_carrier(remote_proto_t proto);

/* Lê um perfil de infravermelhos. false e err com a linha, se falhar. */
bool remote_parse(const char *text, remote_profile_t *p, char *err, size_t errcap);

/* Bluetooth: o que mandar por cada acção. Devolve false se o aparelho
 * não tem essa tecla. *consumer: página 0x0C (multimédia); se não, é
 * uma tecla de teclado (página 0x07). */
bool remote_hid_usage(remote_kind_t kind, remote_action_t a, uint16_t *usage, bool *consumer);

/* Escrita por Bluetooth: tecla de teclado (página 0x07) e modificador
 * (bit 1 = Shift) de um carácter ASCII. false se não há (acentos). */
bool remote_ascii_key(char c, uint8_t *key, uint8_t *mod);
