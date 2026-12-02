#pragma once
/*
 * Escrita braille com teclas presas: os pontos carregam-se um de cada vez
 * e a célula só é aceite com o espaço. As teclas seguem a forma da célula:
 *
 *     -  =  apagar      pontos 1  4
 *     [  ]  \  (tab)     pontos 2  5
 *     ;  '  enter       pontos 3  6
 *           espaço      aceita a célula
 *
 * Braille português (Grafia Braille para a Língua Portuguesa, grau 1):
 * letras, vogais acentuadas, ç, pontuação; sinal de número (3456) com as
 * letras a a j a darem 1 a 0; sinal de maiúscula (46), duas vezes para a
 * palavra toda. Portátil: testado no PC (tests/host/test_braille.c).
 */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef struct {
	uint8_t dots;   /* célula em construção: bit 0 = ponto 1 ... bit 5 = ponto 6 */
	bool number;    /* depois do sinal de número, até ao espaço */
	uint8_t caps;   /* 0; 1 = só a próxima letra; 2 = a palavra toda */
	bool cap_sign;  /* a última célula foi um sinal de maiúscula */
} braille_t;

typedef enum {
	BR_NONE = 0,  /* célula vazia: nada (quem chama escreve o espaço) */
	BR_TEXT,      /* out tem o carácter (UTF-8) */
	BR_NUMBER,    /* sinal de número */
	BR_CAP,       /* sinal de maiúscula (próxima letra) */
	BR_CAPS_WORD, /* duas vezes: a palavra toda em maiúsculas */
	BR_LETTERS,   /* sinal 56: acaba os números, a seguir vêm letras */
	BR_UNKNOWN,   /* célula que não corresponde a nada */
} braille_res_t;

void braille_reset(braille_t *b);
/* Ponto (1 a 6) da tecla, ou 0 se a tecla não é de pontos. */
int braille_key_dot(char key);
/* Liga ou desliga um ponto da célula; devolve true se ficou ligado. */
bool braille_toggle(braille_t *b, int dot);
/* Aceita a célula (espaço). out recebe o texto (até 7 bytes + 0). */
braille_res_t braille_commit(braille_t *b, char out[8]);
/* Espaço sem pontos: acaba a palavra (números e maiúsculas). */
void braille_space(braille_t *b);
/* "pontos 1, 2 e 5" (ou "nenhum ponto"), para dizer. */
void braille_dots_text(uint8_t dots, char *out, size_t cap);
/* Carácter (UTF-8, minúscula) de uma célula, ou NULL. */
const char *braille_cell_char(uint8_t dots);
