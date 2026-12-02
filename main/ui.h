#pragma once
/*
 * Peças comuns da interface: barra de estado, área de conteúdo, comandos
 * globais (tecla Opt) e lista falada. Todas as aplicações usam estas peças,
 * para falarem e se navegarem da mesma maneira.
 *
 * Só a tarefa da interface (app_main) desenha no ecrã.
 */
#include <stdbool.h>
#include <stddef.h>
#include "freertos/FreeRTOS.h"
#include "keyboard.h"

#define UI_BAR_H 16   /* barra de estado: sempre em letra normal */
#define UI_TOP   18   /* primeira linha da área de conteúdo */

void ui_init(void);

/* Nome do ecrã actual, mostrado na barra de estado e dito por Opt+Enter. */
void ui_set_title(const char *title);
const char *ui_get_title(void);
/* Desenha a barra de estado (título, voz desligada, bateria). */
void ui_status_draw(void);
/* O que Opt+Enter diz depois do título (item seleccionado, posição...). */
void ui_set_where(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Área de conteúdo, na escala de letra actual. */
int ui_rows(void);
int ui_cols(void);
int ui_row_y(int row);
void ui_clear(void);                       /* limpa a área de conteúdo */
void ui_row(int row, const char *text, bool selected);
/* Texto com quebra de linha a partir de `row`; limpa as linhas que sobram.
 * Devolve o número de linhas usadas. */
int ui_wrapped(const char *text, int row);

/* Resultado de ui_key() */
typedef enum {
	UI_NONE = 0,  /* a tecla não é global: a aplicação trata-a */
	UI_HANDLED,   /* tratada (voz, volume, bateria...) */
	UI_REDRAW,    /* tratada e o ecrã mudou de escala: redesenhar */
	UI_HOME,      /* Opt+`: voltar ao ecrã inicial */
} ui_result_t;

/*
 * Trata os comandos globais. `help` é o texto de ajuda do ecrã actual.
 * `nav` = ecrã de navegação: aceita também os atalhos sem Opt
 * (- = velocidade, [ ] volume, Tab ajuda).
 */
ui_result_t ui_key(const key_event_t *k, const char *help, bool nav);

/* Espera por uma tecla, actualizando a barra de estado e avisando de
 * bateria fraca enquanto espera. */
bool ui_get_key(key_event_t *k, TickType_t timeout);

/* Fala o texto e mostra-o na área de conteúdo. */
void ui_message(const char *text, bool interrupt);

/* Pergunta de sim ou não: só S = sim (para não confirmar sem querer);
 * N, ` ou Backspace = não. */
bool ui_confirm(const char *question);

/* true (uma vez) se o utilizador carregou em Opt+` (num diálogo, num jogo...)
 * e ainda não se chegou ao ecrã inicial: quem chamou deve sair também. */
bool ui_take_home_request(void);

/* Bip de limite (início ou fim de uma lista). */
void ui_bump(void);

/* Editor de uma linha, falado (ui_edit.c). Devolve true se o utilizador
 * aceitou com Enter (buf fica com o texto novo); false se cancelou. */
bool ui_edit_line(const char *prompt, char *buf, size_t cap, const char *help);

/* ---------------- lista falada ---------------- */

#define UI_BACK  (-1)  /* voltou atrás (`, Backspace, vírgula) */
#define UI_GO_HOME (-2)

/* Resposta do tratamento de teclas próprio de uma lista */
typedef enum {
	LIST_IGNORED = 0,  /* a lista trata a tecla normalmente */
	LIST_HANDLED,      /* tratada, nada a fazer */
	LIST_REFRESH,      /* o item mudou: redesenhar e dizer o item */
	LIST_REDRAW,       /* redesenhar sem falar (a aplicação já falou) */
	LIST_SELECT,       /* devolver o item seleccionado */
	LIST_BACK,         /* sair da lista */
} list_key_t;

typedef struct ui_list ui_list_t;
struct ui_list {
	const char *title;     /* barra de estado */
	const char *help;      /* ajuda (Tab) */
	int count;
	/* Texto do item i (mostrado e dito). */
	void (*label)(const ui_list_t *l, int i, char *buf, size_t cap);
	/* Opcional: teclas próprias, antes das da lista. */
	list_key_t (*on_key)(ui_list_t *l, int sel, const key_event_t *k);
	void *ctx;
	bool say_title;        /* ao entrar, diz o título antes do item */
	/* Opcional: ao entrar, dito antes do item (depois do título), sem o cortar. */
	const char *say_first;
	/* Opcional: ao entrar, diz "N documentos" (singular e plural). */
	const char *count_one, *count_many;
};

/*
 * Corre a lista a partir de `sel`. Devolve o índice escolhido (Enter, /),
 * UI_BACK ou UI_GO_HOME.
 * ; e . anterior e seguinte; Fn+; e Fn+. saltam 10; uma letra salta para a
 * próxima inicial; Enter ou / abre; `, Backspace ou vírgula volta.
 */
int ui_list_run(ui_list_t *l, int sel);
