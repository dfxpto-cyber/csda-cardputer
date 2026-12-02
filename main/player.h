/*
 * Leitor de música em fundo: uma lista de ficheiros (MP3 ou WAV) tocada por
 * uma tarefa própria, que só existe enquanto há música. A Música, as Notas
 * áudio e os comandos globais (Opt+P, Opt+vírgula, Opt+barra, G0) usam-no.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { PL_STOPPED = 0, PL_PLAYING, PL_PAUSED } pl_state_t;
typedef enum { PL_REPEAT_NONE = 0, PL_REPEAT_ALL, PL_REPEAT_ONE } pl_repeat_t;

typedef struct {
	pl_state_t state;
	int index, count;
	uint32_t pos_ms, dur_ms;
	char title[96], artist[64];
	char path[200];
} pl_info_t;

/* Começa a tocar paths[index] (o leitor copia a lista). false se não há
 * memória ou se o ficheiro não abre. */
bool player_play(char *const *paths, int count, int index, uint32_t start_ms);
/* Som de um jogo (WAV ou MP3): toca uma vez, ou em ciclo (som de fundo).
 * Não mexe no "onde ia" da Música. */
bool player_play_effect(const char *path, bool loop);
/* O que está a tocar é um som de jogo (e não música)? */
bool player_is_effect(void);
void player_toggle(void);
void player_pause(void);
void player_resume(void);
void player_stop(void);
/* Faixa seguinte / anterior (anterior: volta ao início se já passou de 3 s). */
void player_next(void);
void player_prev(void);
void player_seek(int32_t delta_ms);
void player_seek_to(uint32_t ms);

pl_state_t player_state(void);
void player_info(pl_info_t *i);
/* Aumenta quando muda de faixa ou acaba (para a interface anunciar). */
uint32_t player_changes(void);
/* Último erro: ficheiro que não abriu (NULL se nenhum desde a última vez). */
const char *player_take_error(void);

void player_set_shuffle(bool on);
bool player_get_shuffle(void);
void player_set_repeat(pl_repeat_t r);
pl_repeat_t player_get_repeat(void);

/* Para o leitor guardar onde ia (NVS "musica"): caminho e posição. */
bool player_last(char *path, int cap, uint32_t *pos_ms);
