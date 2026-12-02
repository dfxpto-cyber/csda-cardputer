#pragma once
#include <stdbool.h>
#include "esp_err.h"

/* Síntese de voz em português (eSpeak NG) numa tarefa própria. */
esp_err_t tts_init(void);

/* Põe texto (UTF-8) na fila. Se `interrupt`, cala o que está a ser dito e
 * descarta a fila antes. */
void tts_say(const char *text, bool interrupt);
/* Como tts_say, com printf. */
void tts_sayf(bool interrupt, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* Soletra um carácter (UTF-8), ex.: eco de teclas. */
void tts_say_char(const char *utf8_char, bool interrupt);
/* Fala mesmo com a voz desligada (avisos de "voz ligada/desligada"). */
void tts_say_always(const char *text, bool interrupt);
/* Voz ligada/desligada. Desligada, tts_say não fala (os bips continuam). */
void tts_set_enabled(bool on);
bool tts_get_enabled(void);
/* Cala imediatamente e esvazia a fila. */
void tts_stop(void);
/* true se não há nada a falar nem na fila. */
bool tts_idle(void);

/* Velocidade em palavras/minuto (80-450, por omissão 175). */
void tts_set_rate(int wpm);
int tts_get_rate(void);
/* Tom (0-100, por omissão 50). */
void tts_set_pitch(int pitch);
int tts_get_pitch(void);
