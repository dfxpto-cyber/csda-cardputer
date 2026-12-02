#pragma once
/*
 * Efeitos sonoros (jogos, bips): tons gerados e misturados com a voz pela
 * tarefa de saída de áudio (audio.c). Nenhuma chamada bloqueia.
 */
#include <stdint.h>

typedef enum { SFX_SQUARE, SFX_SINE, SFX_NOISE } sfx_wave_t;

/* Sem efeito (os efeitos arrancam com audio_init); mantido por clareza. */
void sfx_init(void);
/* Põe um som na fila: frequência de f0 a f1 Hz (igual = tom fixo),
 * duração em ms, volume 0-100. Se a fila estiver cheia, descarta. */
void sfx_play(sfx_wave_t w, int f0, int f1, int ms, int vol);
/* Silêncio de `ms` (para separar sons na fila). */
void sfx_pause(int ms);
/* Esvazia a fila e acaba depressa o som em curso. */
void sfx_flush(void);
/* true quando não há sons por tocar. */
int sfx_idle(void);
