#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

/* Saída de áudio mono 16 bits para o NS4168 por I2S. */
esp_err_t audio_init(uint32_t sample_rate);
/* Amostras da voz (só a tarefa do eSpeak chama isto). Bloqueia enquanto
 * a fila da voz estiver cheia. O ganho é aplicado na mistura. */
void audio_write(const int16_t *samples, size_t n);
/* Ganho em percentagem (10-400). 100 = sem alteração. */
void audio_set_gain(int percent);
int audio_get_gain(void);
/* Bip curto (feedback de teclas, limites de lista). Não bloqueia: toca por
 * cima da voz, na tarefa de mistura. */
void audio_beep(int freq_hz, int ms);
/* Som de arranque (não bloqueia; o arranque continua enquanto toca). */
void audio_startup_sound(void);
/* Espera que o som de arranque acabe (se estiver a tocar). */
void audio_startup_sound_wait(void);
/* Música (player.c): amostras mono à frequência AUDIO_RATE. Bloqueia até
 * ms milissegundos se a fila estiver cheia; devolve quantas aceitou. */
size_t audio_music_write(const int16_t *samples, size_t n, int ms);
/* Liga/desliga a fonte da música na mistura (desligada: a saída volta ao
 * modo de só voz e efeitos). Limpa a fila ao desligar. */
bool audio_music_enable(bool on); /* false: sem memória para a fila */
/* Nível da música em relação à voz (10-100). Baixa sozinha enquanto há voz. */
void audio_music_level(int percent);
int audio_music_get_level(void);

/* Liberta o I2S e o pino G43 (partilhado com o microfone) para gravar; a
 * voz e os efeitos ficam em espera até audio_resume. */
void audio_suspend(void);
void audio_resume(void);

/* Frequência de amostragem do eSpeak NG (a saída I2S usa a mesma). */
#define AUDIO_RATE 22050
