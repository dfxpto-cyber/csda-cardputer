#pragma once
/*
 * Buffer de texto do editor (código portátil, testado no PC).
 * Texto UTF-8 num só bloco; o cursor é uma posição em bytes, sempre no
 * início de um carácter. As linhas são separadas por '\n'.
 */
#include <stdbool.h>
#include <stddef.h>

typedef struct {
	char *s;
	size_t len, cap;   /* cap inclui o 0 final */
	size_t cur;
	bool modified;
	/* acentos por ciclo (Alt + vogal): onde acaba o último e qual era */
	size_t acc_end;
	char acc_base;
	int acc_idx;
} textbuf_t;

bool tb_init(textbuf_t *t, size_t cap);
void tb_free(textbuf_t *t);
/* Substitui o texto (cursor no fim). false se não couber. */
bool tb_set(textbuf_t *t, const char *text, size_t n);

/* Escreve no cursor. false se não couber. */
bool tb_insert(textbuf_t *t, const char *utf8, size_t n);
/* Apaga o carácter antes (backspace) ou no cursor (delete). Copia-o para
 * out (até 8 bytes). false se não havia nada. */
bool tb_backspace(textbuf_t *t, char out[8]);
bool tb_delete(textbuf_t *t, char out[8]);

/* Movimentos: devolvem false se já estava no limite. */
bool tb_left(textbuf_t *t);
bool tb_right(textbuf_t *t);
bool tb_word_left(textbuf_t *t);
bool tb_word_right(textbuf_t *t);
bool tb_up(textbuf_t *t);     /* mantém a coluna, se der */
bool tb_down(textbuf_t *t);
bool tb_line_start(textbuf_t *t);
bool tb_line_end(textbuf_t *t);
bool tb_home(textbuf_t *t);
bool tb_end(textbuf_t *t);

/* Leitura */
void tb_char_at(const textbuf_t *t, char out[8]);          /* "" no fim */
void tb_line_at(const textbuf_t *t, size_t pos, size_t *start, size_t *end);
size_t tb_word_at(const textbuf_t *t, char *out, size_t cap); /* palavra no cursor */
/* Palavra que acaba mesmo antes do cursor (para o eco de palavras). */
size_t tb_word_before(const textbuf_t *t, char *out, size_t cap);
/* Linha (1..) e coluna (1.., em caracteres) do cursor; total de linhas. */
void tb_position(const textbuf_t *t, int *line, int *col, int *lines);

/* Acentos: Alt + letra. Na primeira vez escreve a primeira variante; se a
 * mesma tecla vier logo a seguir, troca pela variante seguinte
 * (a: á à â ã a). Devolve o carácter escrito em out, ou false se a letra
 * não tem acentos ou não coube. */
bool tb_accent(textbuf_t *t, char base, bool upper, char out[8]);

/* Bytes do carácter UTF-8 que começa em p (1 a 4). */
size_t utf8_len(unsigned char c);
