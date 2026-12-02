#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"

#include "keycodes.h"


#define MOD_SHIFT 0x01
#define MOD_FN    0x02
#define MOD_CTRL  0x04
#define MOD_ALT   0x08
#define MOD_OPT   0x10

typedef struct {
	uint16_t code;   /* carácter ASCII (com shift aplicado) ou KEY_* */
	uint16_t base;   /* carácter sem modificadores (ex.: ';' mesmo com Fn) */
	uint8_t mods;    /* MOD_* activos no momento */
	uint8_t row, col;
	bool repeat;     /* gerado por auto-repetição */
} key_event_t;

/* Arranca a tarefa de leitura do teclado (varrimento a cada 10 ms). */
void keyboard_init(void);
/* Teclas presas (ver stickykeys.h): ligadas por omissão. */
void keyboard_set_sticky(bool on);
bool keyboard_get_sticky(void);
/* Modificadores presos (só para a próxima tecla) e fixos, para a barra de estado. */
void keyboard_sticky_state(uint8_t *latched, uint8_t *locked);
/* Teste do teclado: com o modo ligado, as teclas não geram eventos e
 * keyboard_raw() dá as teclas carregadas nesse momento (linha 0 a 3, coluna
 * 0 a 13, como no teclado) e devolve se o botão G0 está carregado. */
void keyboard_raw_mode(bool on);
bool keyboard_raw(bool out[4][14]);
/* Espera por uma tecla até `timeout` ticks. */
bool keyboard_get(key_event_t *ev, TickType_t timeout);
