/*
 * Motor de aventuras do cartão: joga aventuras escritas num ficheiro de
 * texto (pasta "jogos" do cartão). Qualquer pessoa pode escrever um jogo
 * com um editor de texto: o formato está em docs/Escrever-jogos.md.
 *
 * Código portátil (FILE*), testado no PC (tests/host/test_motor.c). A
 * interface (menus, voz, sons) está em game_cartao.c, igual à da Festa de
 * Vale de Cegonhas: um verbo, depois o alvo, e às vezes um segundo alvo.
 *
 * Memória: os textos ficam no ficheiro e lêem-se quando são precisos; na
 * memória ficam só os nomes, as regras e o estado (poucos KB).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	MV_OLHAR, MV_FALAR, MV_APANHAR, MV_USAR, MV_DAR, MV_IR, MV_TENTAR, MV_MOCHILA, MV_COUNT
} mverb_t;

/* resultado de motor_act */
enum { MOTOR_OK = 0, MOTOR_MORREU = 1, MOTOR_GANHOU = 2, MOTOR_MUDOU_SALA = 4 };

typedef struct {
	int id;
	char name[96];
} mopt_t;

#define MOTOR_MAX_OPTS 32

typedef struct {
	void (*say)(void *ctx, const char *text);     /* um pedaço de texto (frase ou parágrafo) */
	/* "pontos", "porta", "vitoria"... ou o caminho de um ficheiro do jogo
	 * (WAV ou MP3), se tiver ponto */
	void (*sound)(void *ctx, const char *name);
	void *ctx;
} motor_io_t;

typedef struct motor motor_t;

/* Lê o jogo. Se houver um erro, devolve NULL e escreve em err uma frase
 * para dizer ao autor ("Linha 34: a sala igrja não existe."). O ficheiro
 * fica aberto enquanto o jogo existir (os textos lêem-se dele). */
motor_t *motor_load(const char *path, char *err, size_t errcap);
void motor_free(motor_t *m);

/* Título de um ficheiro de jogo, sem o carregar todo: a primeira linha
 * "JOGO: ..." (antes dela só comentários e linhas vazias). */
bool motor_peek_title(const char *path, char *title, size_t cap);

const char *motor_title(const motor_t *m);
const char *motor_author(const motor_t *m);
/* Texto SOBRE (apresentação do jogo), se houver. */
bool motor_about(motor_t *m, const motor_io_t *io);

/* Personagens à escolha (PERSONAGENS: Cláudio, Cláudia, Claude). 0 ou 1:
 * não há escolha. */
int motor_characters(const motor_t *m);
void motor_character_name(const motor_t *m, int i, char *out, size_t cap);
int motor_character(const motor_t *m);

void motor_new(motor_t *m, int character);
void motor_intro(motor_t *m, const motor_io_t *io);
void motor_look(motor_t *m, const motor_io_t *io);
void motor_room_name(const motor_t *m, char *out, size_t cap);
/* Som de fundo da sala: nome de um som do aparelho, ou o caminho de um
 * ficheiro (tem ponto). false se a sala não tem. */
bool motor_ambient(motor_t *m, char *out, size_t cap);
/* Imagem da sala (caminho do ficheiro), a primeira cujas condições servem. */
bool motor_image(motor_t *m, char *out, size_t cap);
bool motor_has_images(const motor_t *m);
/* Diz a LEGENDA da imagem da sala; false se não há imagem. */
bool motor_describe_image(motor_t *m, const motor_io_t *io);
int motor_room(const motor_t *m);
int motor_score(const motor_t *m);
int motor_max_score(const motor_t *m);
int motor_moves(const motor_t *m);
void motor_say_score(motor_t *m, const motor_io_t *io);

bool motor_verb_used(const motor_t *m, mverb_t v);
const char *motor_verb_name(mverb_t v);
/* Primeira lista de um verbo; 0 se não há nada. */
int motor_options(motor_t *m, mverb_t v, mopt_t *out, int max);
/* Segunda lista (Usar em quê, Dar a quem, Falar sobre quê); 0 se não há. */
int motor_options2(motor_t *m, mverb_t v, int a, mopt_t *out, int max);
/* Faz a acção (b = -1 ou 0 se não houve segunda escolha). */
int motor_act(motor_t *m, mverb_t v, int a, int b, const motor_io_t *io);

/* Gravação: só vale para o mesmo ficheiro de jogo (mesmo tamanho). */
bool motor_save(const motor_t *m, const char *path);
bool motor_restore(motor_t *m, const char *path);

/* Para os testes: número de um identificador (sala, objecto, tema...). */
int motor_find(const motor_t *m, const char *id);
