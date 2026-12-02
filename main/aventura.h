/*
 * "A Festa de Vale de Cegonhas": aventura falada e desenhada, sem escrever.
 * O motor e a história são código portátil (testado no PC); a interface
 * (menus, voz, sons) está em game_aventura.c.
 *
 * Cada acção escolhe-se em listas: um verbo, depois o alvo (e, para Usar e
 * Dar, um segundo alvo). O texto vem pela função say; os sons pela sound.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
	V_OLHAR, V_FALAR, V_APANHAR, V_USAR, V_DAR, V_IR, V_TENTAR, V_MOCHILA, V_COUNT
} adv_verb_t;

enum { G_MASC, G_FEM, G_NEUTRO };

/* sons pedidos à interface */
enum {
	SND_PONTOS = 1, SND_MORTE, SND_VITORIA, SND_PASSOS, SND_JUKEBOX, SND_SINO,
	SND_AGUA, SND_CABRA, SND_PORTA, SND_BEIJO, SND_CORRIDINHO,
};

/* resultado de uma acção */
enum { ADV_OK = 0, ADV_MORREU = 1, ADV_GANHOU = 2, ADV_MUDOU_SALA = 4 };

#define ADV_MAGIC 0x41445631u /* "ADV1" */

typedef struct {
	uint32_t magic;
	uint8_t room, gender, score, ari_fails;
	uint8_t goat_warn, steal_warn;
	uint16_t moves;
	uint32_t flags;
	uint32_t inv;
} adv_state_t;

typedef struct {
	void (*say)(void *ctx, const char *text);
	void (*sound)(void *ctx, int snd);
	void *ctx;
} adv_io_t;

typedef struct {
	int id;
	char name[64];
} adv_opt_t;

#define ADV_MAX_OPTS 16

void adv_new(adv_state_t *g, int gender);
bool adv_valid(const adv_state_t *g);
/* Texto da introdução (depois de escolher a personagem). */
void adv_intro(const adv_state_t *g, const adv_io_t *io);
/* Descrição da sala onde se está. */
void adv_look(const adv_state_t *g, const adv_io_t *io);
const char *adv_room_name(const adv_state_t *g);
const char *adv_verb_name(adv_verb_t v);
const char *adv_player_name(int gender);

/* Primeira lista de um verbo (alvos, saídas, objectos da mochila...).
 * Devolve quantas opções; 0 se o verbo não tem nada aqui. */
int adv_options(const adv_state_t *g, adv_verb_t v, adv_opt_t *out, int max);
/* Segunda lista: Usar (em quê), Dar (a quem), Falar (sobre quê).
 * Devolve 0 se o verbo não precisa de segunda escolha. */
int adv_options2(const adv_state_t *g, adv_verb_t v, int a, adv_opt_t *out, int max);
/* Faz a acção; b = -1 se não há segunda escolha. */
int adv_act(adv_state_t *g, adv_verb_t v, int a, int b, const adv_io_t *io);
/* Para os sons de ambiente: a banda já toca o vira? */
bool adv_vira_playing(const adv_state_t *g);
int adv_room(const adv_state_t *g);
/* Variante da imagem da sala (tools/make_scenes.py: cartaz, cana, cabra a
 * comer, dentadura, colónia, banda a tocar o vira). */
int adv_scene_variant(const adv_state_t *g);
/* Descrição falada da imagem do ecrã (para quem não a vê). */
void adv_describe_scene(const adv_state_t *g, const adv_io_t *io);
/* Diz a pontuação. */
void adv_score(const adv_state_t *g, const adv_io_t *io);
