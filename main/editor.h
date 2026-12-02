#pragma once
/*
 * Editor de texto falado, de uma linha (campos: nomes, senhas, URL) ou de
 * várias (notas). As mesmas teclas em todo o lado:
 *
 *   letras, números, símbolos   escrevem (eco conforme Definições)
 *   Alt + vogal, Alt + c        acentos: repetir troca (a: á à â ã a); ç
 *   Alt + acento grave          escreve o acento grave (`)
 *   Backspace                   apaga para trás     Fn+Backspace: apaga à frente
 *   Fn + vírgula / barra        carácter anterior / seguinte
 *   Fn + ponto e vírgula / ponto  linha anterior / seguinte (uma linha: ler / soletrar)
 *   Alt + vírgula / barra       palavra anterior / seguinte
 *   Alt + ponto e vírgula / ponto  início / fim da linha
 *   Ctrl + ponto e vírgula / ponto  início / fim do texto
 *   Ctrl + R                    ler a partir daqui (qualquer tecla pára)
 *   Ctrl + S                    guardar (notas)
 *   Enter                       nova linha (notas) ou aceitar (campos)
 *   acento grave (ou Fn+acento grave)  sair (notas, guarda) ou cancelar (campos)
 *   Tab                         ajuda
 */
#include <stdbool.h>
#include "keyboard.h"
#include "textbuf.h"

typedef enum { ED_ACCEPT, ED_CANCEL, ED_HOME } ed_result_t;

typedef struct {
	const char *title;      /* barra de estado */
	const char *prompt;     /* campos: o que se pede (mostrado e dito) */
	const char *help;       /* ajuda própria, antes da ajuda das teclas */
	bool multiline;
	/* notas: Ctrl+S e ao sair. Devolve false se não conseguiu. */
	bool (*save)(textbuf_t *t, void *ctx);
	void *ctx;
	/* opcional: teclas próprias antes das do editor. Devolve 0 se não tratou,
	 * 1 se tratou (o editor redesenha), 2 para aceitar já (como Enter). */
	int (*on_key)(textbuf_t *t, const key_event_t *k, void *ctx);
	bool quiet;             /* campos: não dizer o pedido ao começar */
} editor_cfg_t;

ed_result_t editor_run(const editor_cfg_t *cfg, textbuf_t *t);

/* Nome falado de um carácter UTF-8 ("barra", "a agudo", "C maiúsculo"). */
const char *editor_char_name(const char *ch, char *buf, size_t cap);
