#pragma once
/*
 * Teclas presas (código portátil, testado no PC em tests/host).
 *
 * Carregar e largar uma tecla de modificação sozinha (Shift, Fn, Ctrl, Opt,
 * Alt) deixa-a presa para a tecla seguinte. Shift e Fn carregadas duas vezes
 * ficam fixas (Shift fixo = maiúsculas) até se carregar outra vez.
 * Ctrl, Opt e Alt carregadas outra vez soltam-se.
 * Continua a ser possível carregar as duas teclas ao mesmo tempo.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint8_t latched;  /* presas só para a próxima tecla */
	uint8_t locked;   /* fixas até nova carga */
	uint8_t held;     /* fisicamente em baixo */
	uint8_t armed;    /* em baixo sem outra tecla pelo meio: largar = toque */
	uint8_t lockable; /* as que podem ficar fixas (Shift, Fn) */
	bool enabled;
} sticky_t;

typedef enum {
	STICKY_NONE = 0,  /* nada mudou */
	STICKY_OFF,       /* soltou-se */
	STICKY_LATCHED,   /* presa para a próxima tecla */
	STICKY_LOCKED,    /* fixa */
} sticky_change_t;

void sticky_init(sticky_t *s, uint8_t lockable, bool enabled);
void sticky_enable(sticky_t *s, bool on);
/* A tecla de modificação `bit` foi carregada / largada. */
void sticky_mod_down(sticky_t *s, uint8_t bit);
sticky_change_t sticky_mod_up(sticky_t *s, uint8_t bit);
/* Foi carregada uma tecla normal: devolve os modificadores a aplicar e
 * gasta os que estavam presos só para esta tecla. */
uint8_t sticky_key(sticky_t *s);
/* Estado de um modificador (para avisos e para a barra de estado). */
sticky_change_t sticky_state(const sticky_t *s, uint8_t bit);
