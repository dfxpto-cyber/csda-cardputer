/*
 * Divisão de texto em frases/parágrafos para leitura em voz alta.
 * Código portátil (testado no PC em tests/host).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define SEG_MAX 360  /* tamanho máximo de um segmento falado (bytes) */

/* true se os primeiros n bytes são UTF-8 válido (ignora sequência
 * incompleta no fim). */
bool text_is_utf8(const char *s, size_t n);

/* Número de bytes de espaço em branco (incluindo \r \n \t e NBSP) no início. */
size_t text_skip_space(const char *s, size_t n, bool latin1);

/* Procura o fim do segmento que começa em s[0] (não-espaço).
 * Devolve o comprimento do segmento, ou 0 se precisa de mais dados (e não é
 * o fim do ficheiro). *par = true se o segmento termina um parágrafo. */
size_t text_segment(const char *s, size_t n, bool eof, bool latin1, bool *par);

/* true se a quebra de linha em s[k] separa parágrafos. */
bool text_is_par_break(const char *s, size_t n, size_t k);

/* Converte um segmento para UTF-8 "falável" em out (cap bytes):
 * Latin-1/CP1252 -> UTF-8 se latin1, quebras de linha e tabs -> espaço. */
void text_to_speech(const char *s, size_t n, bool latin1, char *out, size_t cap);
