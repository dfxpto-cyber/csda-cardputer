#pragma once
#include <stdbool.h>

/* Definições partilhadas por todas as aplicações, guardadas na NVS.
 * Velocidade, tom, volume, letra e brilho ficam nos próprios módulos
 * (tts, audio, display); aqui só se carregam e guardam. */
void settings_load(void);
void settings_save(void);
/* Repõe os valores de origem (e guarda). */
void settings_reset(void);

bool settings_boot_sound(void);
/* Eco ao escrever: bit 0 = caracteres, bit 1 = palavras (0 a 3). */
int settings_echo(void);
void settings_set_echo(int e);
void settings_set_boot_sound(bool on);

/* Valores de origem */
#define DEF_RATE    175
#define DEF_PITCH   50
#define DEF_GAIN    200
#define DEF_SCALE   1
#define DEF_BRIGHT  80
