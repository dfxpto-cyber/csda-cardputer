/*
 * Sons das aventuras do cartão, por nome (FAZ: som porta; AMBIENTE: fonte).
 * A lista está no guia docs/Escrever-jogos.md. Um nome desconhecido não faz
 * nada (o jogo continua).
 */
#include "advsnd.h"
#include <string.h>
#include "esp_random.h"
#include "sfx.h"

static void notes(const uint16_t *hz, const uint16_t *ms, int n, sfx_wave_t w, int vol)
{
	for (int i = 0; i < n; i++) {
		if (hz[i])
			sfx_play(w, hz[i], hz[i], ms[i], vol);
		else
			sfx_pause(ms[i]);
	}
}

static void vira(int vol)
{
	static const uint16_t hz[] = { 392, 494, 587, 494, 392, 494, 587, 659, 587, 494, 440, 494, 392, 0, 587, 392 };
	static const uint16_t ms[] = { 240, 120, 240, 120, 240, 120, 240, 120, 240, 120, 240, 120, 360, 60, 120, 480 };
	notes(hz, ms, 16, SFX_SQUARE, vol);
}

bool advsnd_play(const char *n)
{
	if (!n || !*n)
		return false;
	if (!strcmp(n, "pontos")) {
		static const uint16_t hz[] = { 784, 988, 1319 }, ms[] = { 70, 70, 140 };
		notes(hz, ms, 3, SFX_SINE, 45);
	} else if (!strcmp(n, "morte")) {
		sfx_play(SFX_SQUARE, 392, 370, 300, 40);
		sfx_play(SFX_SQUARE, 349, 330, 300, 40);
		sfx_play(SFX_SQUARE, 294, 120, 900, 45);
	} else if (!strcmp(n, "vitoria")) {
		static const uint16_t hz[] = { 587, 740, 880, 1175, 0, 880, 1175 }, ms[] = { 150, 150, 150, 300, 80, 150, 600 };
		notes(hz, ms, 7, SFX_SINE, 50);
	} else if (!strcmp(n, "passos")) {
		for (int i = 0; i < 3; i++) {
			sfx_play(SFX_NOISE, 900, 500, 45, 18);
			sfx_pause(170);
		}
	} else if (!strcmp(n, "porta")) {
		sfx_play(SFX_SQUARE, 330, 220, 260, 12);
		sfx_play(SFX_NOISE, 300, 120, 90, 30);
	} else if (!strcmp(n, "sino")) {
		for (int i = 0; i < 4; i++) {
			sfx_play(SFX_SINE, 523, 520, 500, 55 - i * 10);
			sfx_play(SFX_SINE, 1046, 1040, 150, 15);
			sfx_pause(150);
		}
	} else if (!strcmp(n, "agua")) {
		sfx_play(SFX_NOISE, 2500, 600, 450, 30);
	} else if (!strcmp(n, "cabra")) {
		for (int i = 0; i < 6; i++)
			sfx_play(SFX_SQUARE, i % 2 ? 560 : 620, i % 2 ? 540 : 600, 60, 30);
	} else if (!strcmp(n, "beijo")) {
		sfx_play(SFX_NOISE, 4000, 4000, 25, 25);
		sfx_play(SFX_SINE, 1400, 1900, 50, 25);
	} else if (!strcmp(n, "musica") || !strcmp(n, "vira")) {
		vira(28);
	} else if (!strcmp(n, "moeda")) {
		sfx_play(SFX_NOISE, 3000, 3000, 40, 20);
		sfx_play(SFX_SINE, 1500, 1500, 60, 30);
	} else if (!strcmp(n, "campainha")) {
		sfx_play(SFX_SINE, 1800, 1800, 120, 25);
		sfx_play(SFX_SINE, 1500, 1500, 200, 20);
	} else if (!strcmp(n, "cao")) {
		for (int i = 0; i < 2; i++) {
			sfx_play(SFX_SQUARE, 420, 300, 90, 35);
			sfx_play(SFX_NOISE, 900, 600, 40, 20);
			sfx_pause(140);
		}
	} else if (!strcmp(n, "galo")) {
		/* cocoricó */
		sfx_play(SFX_SQUARE, 700, 760, 120, 28);
		sfx_play(SFX_SQUARE, 760, 820, 120, 28);
		sfx_play(SFX_SQUARE, 900, 1100, 220, 30);
		sfx_play(SFX_SQUARE, 1100, 700, 500, 26);
	} else if (!strcmp(n, "trovao")) {
		sfx_play(SFX_NOISE, 300, 60, 1200, 45);
	} else if (!strcmp(n, "erro")) {
		sfx_play(SFX_SQUARE, 200, 180, 250, 30);
	} else {
		return false;
	}
	return true;
}

void advsnd_ambient(const char *n)
{
	if (!n || !*n || !strcmp(n, "nenhum"))
		return;
	uint32_t r = esp_random();
	if (!strcmp(n, "grilos")) {
		for (int i = 0; i < 3; i++) {
			sfx_play(SFX_SINE, 4200, 4200, 30, 8);
			sfx_pause(40);
		}
	} else if (!strcmp(n, "fonte")) {
		sfx_play(SFX_NOISE, 1800, 1500, 700, 6);
	} else if (!strcmp(n, "copos")) {
		sfx_play(SFX_SINE, 2600, 2600, 30, 12);
		sfx_pause(120);
		sfx_play(SFX_SINE, 3100, 3100, 30, 10);
	} else if (!strcmp(n, "pinga")) {
		sfx_play(SFX_SINE, 1300, 800, 40, 14);
	} else if (!strcmp(n, "campainha")) {
		if (r % 3 == 0)
			sfx_play(SFX_SINE, 1800, 1800, 120, 10);
	} else if (!strcmp(n, "igreja")) {
		sfx_play(SFX_SINE, 110, 110, 900, 8);
	} else if (!strcmp(n, "ribeira")) {
		sfx_play(SFX_NOISE, 1200, 900, 900, 8);
	} else if (!strcmp(n, "borbulhar")) {
		for (int i = 0; i < 3; i++) {
			int f = 220 + (int)(r >> (i * 4) & 0xFF);
			sfx_play(SFX_SINE, f, f + 80, 40, 12);
			sfx_pause(90);
		}
	} else if (!strcmp(n, "arraial")) {
		static const uint16_t hz[] = { 392, 440, 392, 349, 330 }, ms[] = { 400, 200, 400, 400, 700 };
		notes(hz, ms, 5, SFX_SINE, 10);
	} else if (!strcmp(n, "vira")) {
		vira(10);
	} else if (!strcmp(n, "vento")) {
		sfx_play(SFX_NOISE, 600, 1400, 900, 7);
		sfx_play(SFX_NOISE, 1400, 500, 900, 6);
	} else if (!strcmp(n, "mar")) {
		sfx_play(SFX_NOISE, 500, 1500, 1200, 9);
		sfx_play(SFX_NOISE, 1500, 400, 1500, 7);
	} else if (!strcmp(n, "passaros")) {
		for (int i = 0; i < 3; i++) {
			int f = 2500 + (int)(r >> (i * 5) & 0x3FF);
			sfx_play(SFX_SINE, f, f + 600, 60, 8);
			sfx_pause(80);
		}
	} else if (!strcmp(n, "galinhas")) {
		for (int i = 0; i < 3; i++)
			sfx_play(SFX_SQUARE, 500 + i * 40, 450, 70, 8);
	}
}
