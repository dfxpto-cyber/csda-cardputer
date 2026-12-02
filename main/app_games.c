/*
 * Jogos: os que vêm no aparelho e as aventuras da pasta "jogos" do cartão
 * (manual 08a). Uma aventura do cartão pode ser:
 *  - um ficheiro .txt que começa por "JOGO: título";
 *  - uma pasta com jogo.txt, e as imagens e os sons ao lado (pacote);
 *  - um .zip com essa pasta (prepara-se da primeira vez, gamepkg.c).
 */
#include "apps.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "board.h"
#include "games.h"
#include "motor.h"
#include "gamepkg.h"
#include <sys/stat.h>
#include "player.h"
#include "sdcard.h"
#include "tts.h"
#include "ui.h"

#define GAMES_DIR SD_MOUNT "/jogos"
#define MAX_CARD 24

static const struct { const char *name; void (*run)(void); } BUILTIN[] = {
	{ "Vinte e um", game_21 },
	{ "A Festa de Vale de Cegonhas", game_adventure },
};
#define N_BUILTIN ((int)(sizeof(BUILTIN) / sizeof(BUILTIN[0])))

typedef struct {
	char file[120];   /* caminho dentro de /jogos */
	char title[80];
	char err[100];    /* pacote .zip que não se pôde preparar */
} card_game_t;

static card_game_t *s_card;
static int s_ncard;

static int cmp(const void *a, const void *b)
{
	return strcasecmp(((const card_game_t *)a)->title, ((const card_game_t *)b)->title);
}

static void busy(void *ctx)
{
	(void)ctx;
	ui_message("A preparar um jogo novo...", true);
}

static card_game_t *add(void)
{
	if (s_ncard >= MAX_CARD)
		return NULL;
	card_game_t *g = &s_card[s_ncard];
	memset(g, 0, sizeof(*g));
	return g;
}

static void scan(void)
{
	s_ncard = 0;
	if (!sdcard_mounted())
		sdcard_mount();
	DIR *d = sdcard_mounted() ? opendir(GAMES_DIR) : NULL;
	if (!d)
		return;
	struct dirent *e;
	char path[300];
	while ((e = readdir(d)) && s_ncard < MAX_CARD) {
		const char *n = e->d_name;
		if (n[0] == '.' || strlen(n) > 100)
			continue;
		const char *ext = strrchr(n, '.');
		card_game_t *g = add();
		if (!g)
			break;
		snprintf(path, sizeof(path), "%s/%s", GAMES_DIR, n);
		struct stat st;
		if (stat(path, &st))
			continue;
		if (S_ISDIR(st.st_mode)) {
			snprintf(g->file, sizeof(g->file), "%s/jogo.txt", n);
		} else if (ext && !strcasecmp(ext, ".txt")) {
			snprintf(g->file, sizeof(g->file), "%s", n);
		} else if (ext && !strcasecmp(ext, ".zip")) {
			if (!gamepkg_prepare(GAMES_DIR, n, g->file, sizeof(g->file), g->err, sizeof(g->err), busy, NULL)) {
				snprintf(g->title, sizeof(g->title), "%.*s", (int)(ext - n), n);
				s_ncard++;
				continue;
			}
		} else {
			continue;
		}
		snprintf(path, sizeof(path), "%s/%s", GAMES_DIR, g->file);
		if (motor_peek_title(path, g->title, sizeof(g->title)))
			s_ncard++;
	}
	closedir(d);
	qsort(s_card, (size_t)s_ncard, sizeof(card_game_t), cmp);
}

static void label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	if (i < N_BUILTIN)
		snprintf(b, cap, "%s", BUILTIN[i].name);
	else if (s_card[i - N_BUILTIN].err[0])
		snprintf(b, cap, "%s, pacote com erro", s_card[i - N_BUILTIN].title);
	else
		snprintf(b, cap, "%s, no cartão", s_card[i - N_BUILTIN].title);
}

void app_games(void)
{
	if (player_state() == PL_PLAYING) {
		player_pause();
		tts_say("Música em pausa.", true);
	}
	s_card = calloc(MAX_CARD, sizeof(card_game_t));
	if (!s_card) {
		tts_say("Memória insuficiente.", true);
		return;
	}
	int sel = 0;
	for (;;) {
		scan();
		ui_list_t l = {
			.title = "Jogos", .count = N_BUILTIN + s_ncard, .label = label, .say_title = true,
			.help = "Jogos. Ponto e vírgula e ponto: jogo anterior e seguinte. Enter: jogar. "
			        "Acento grave: voltar. Dentro de cada jogo, Tab explica as regras. "
			        "Os jogos que dizem no cartão vêm da pasta jogos do cartão: qualquer pessoa pode escrever um.",
		};
		sel = ui_list_run(&l, sel);
		if (sel < 0)
			break;
		if (sel < N_BUILTIN) {
			BUILTIN[sel].run();
		} else if (s_card[sel - N_BUILTIN].err[0]) {
			char t[200];
			snprintf(t, sizeof(t), "Este pacote não abre: %s.", s_card[sel - N_BUILTIN].err);
			tts_say(t, true);
			continue;
		} else {
			char path[300];
			snprintf(path, sizeof(path), "%s/%s", GAMES_DIR, s_card[sel - N_BUILTIN].file);
			game_card(path);
		}
		if (ui_take_home_request())
			break;
	}
	free(s_card);
	s_card = NULL;
}
