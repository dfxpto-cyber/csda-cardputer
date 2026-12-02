#pragma once
#include <stdbool.h>
/* Sons das aventuras do cartão, por nome (ver advsnd.c). */
bool advsnd_play(const char *name);   /* false se o nome não existe */
void advsnd_ambient(const char *name); /* som de fundo da sala, baixinho */
