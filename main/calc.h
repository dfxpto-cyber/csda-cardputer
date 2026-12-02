/*
 * Calculadora científica: avalia uma conta escrita numa linha e põe o
 * resultado em palavras para a voz. Código portátil (testado no PC).
 *
 * Escreve-se como numa calculadora: 2+3*4, (1+2)^3, 5!, 50%, 2pi, 3(4+1)
 * (multiplicação implícita), vírgula ou ponto decimal (3,5 ou 3.5).
 * Funções (com ou sem parênteses): sen sin cos tg tan asen acos atg,
 * raiz sqrt, cbrt, ln, log (base 10), log2, exp, abs, int, arred.
 * Constantes: pi (ou π), e, ans (o resultado anterior; também "res").
 * Uma conta que começa por + * / ^ continua o resultado anterior.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
	bool degrees;   /* trigonometria em graus (true) ou radianos */
	double ans;     /* resultado anterior */
} calc_t;

enum {
	CALC_OK = 0,
	CALC_EMPTY,
	CALC_SYNTAX,     /* erro de escrita (posição em *pos) */
	CALC_PAREN,      /* parêntese por fechar */
	CALC_DIV0,
	CALC_DOMAIN,     /* fora do domínio: raiz de negativo, log de zero... */
	CALC_OVERFLOW,
	CALC_UNKNOWN,    /* nome desconhecido */
};

int calc_eval(const calc_t *c, const char *expr, double *out, int *pos);
const char *calc_error_text(int err);
/* Para o ecrã: "3,14159265", "-12", "1,5E+20". */
void calc_format(double v, char *out, size_t cap);
/* Para a voz: "menos 3 vírgula 1 4", "1 vírgula 5 vezes 10 elevado a 20". */
void calc_speak_number(double v, char *out, size_t cap);
/* A conta em palavras: "2 mais 3 vezes raiz quadrada de 9". */
void calc_speak_expr(const char *expr, char *out, size_t cap);
/* Nome falado de um símbolo escrito na calculadora ("vezes", "elevado a"),
 * ou NULL se não for um símbolo de conta. */
const char *calc_symbol_name(char ch);
