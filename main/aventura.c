/*
 * "A Festa de Vale de Cegonhas" (aventura.h).
 *
 * Vale de Cegonhas é uma aldeia de xisto inventada, no interior transmontano,
 * ao pé do Douro Internacional (onde há cegonhas-pretas). Sábado à
 * noite, Festa do Medronho: para dançar o vira com Ari, a pessoa
 * mais desejada da aldeia, é preciso cheirar a alfazema, levar-lhe um
 * medronho da Ti Glória, saber dançar e pôr a banda a tocar o vira.
 *
 * Marcas no texto: {masculino|feminino|neutro} conforme a personagem, e
 * {N} para o nome dela.
 */
#include "aventura.h"
#include <stdio.h>
#include <string.h>

/* ---------------- mundo ---------------- */

enum { R_PARAGEM, R_LARGO, R_CAFE, R_WC, R_MERCEARIA, R_IGREJA, R_HORTA, R_RIBEIRA,
       R_ALAMBIQUE, R_ARRAIAL, R_COUNT };

static const char *const ROOM_NAME[R_COUNT] = {
	"Paragem do autocarro", "Largo da Igreja", "Café O Bicas", "Casa de banho do café",
	"Mercearia da Dona Albertina", "Igreja", "Horta do Ti Zé", "Ribeira",
	"Alambique da Ti Glória", "Arraial",
};

static const int8_t EXITS[R_COUNT][7] = {
	[R_PARAGEM] = { R_LARGO, -1 },
	[R_LARGO] = { R_ARRAIAL, R_CAFE, R_MERCEARIA, R_IGREJA, R_HORTA, R_PARAGEM, -1 },
	[R_CAFE] = { R_LARGO, R_WC, -1 },
	[R_WC] = { R_CAFE, -1 },
	[R_MERCEARIA] = { R_LARGO, -1 },
	[R_IGREJA] = { R_LARGO, -1 },
	[R_HORTA] = { R_LARGO, R_RIBEIRA, -1 },
	[R_RIBEIRA] = { R_HORTA, R_ALAMBIQUE, -1 },
	[R_ALAMBIQUE] = { R_RIBEIRA, -1 },
	[R_ARRAIAL] = { R_LARGO, -1 },
};

/* coisas e pessoas */
enum {
	T_HORARIO, T_CARTAZ, T_BANCO,
	T_FONTE, T_ZE,
	T_BICAS, T_JUKEBOX, T_ODETE,
	T_ESPELHO, T_PAREDE,
	T_ALBERTINA, T_PRATELEIRA,
	T_PRIOR, T_ESMOLAS, T_SINO,
	T_CABRA, T_FIGUEIRA, T_CANA,
	T_AGUA, T_BRILHO,
	T_GLORIA, T_ALAMBIQUE,
	T_ARI, T_BANDA, T_FARTURAS,
	T_COUNT
};

static const struct {
	uint8_t room;
	bool person;
	const char *name;
} THING[T_COUNT] = {
	[T_HORARIO] = { R_PARAGEM, false, "Horário" },
	[T_CARTAZ] = { R_PARAGEM, false, "Cartaz da festa" },
	[T_BANCO] = { R_PARAGEM, false, "Banco de pedra" },
	[T_FONTE] = { R_LARGO, false, "Fonte" },
	[T_ZE] = { R_LARGO, true, "Ti Zé Manel" },
	[T_BICAS] = { R_CAFE, true, "O Bicas" },
	[T_JUKEBOX] = { R_CAFE, false, "Jukebox" },
	[T_ODETE] = { R_CAFE, true, "Dona Odete" },
	[T_ESPELHO] = { R_WC, false, "Espelho" },
	[T_PAREDE] = { R_WC, false, "Recados na parede" },
	[T_ALBERTINA] = { R_MERCEARIA, true, "Dona Albertina" },
	[T_PRATELEIRA] = { R_MERCEARIA, false, "Água de Alfazema na prateleira" },
	[T_PRIOR] = { R_IGREJA, true, "Prior Anselmo" },
	[T_ESMOLAS] = { R_IGREJA, false, "Caixa das esmolas" },
	[T_SINO] = { R_IGREJA, false, "Corda do sino" },
	[T_CABRA] = { R_HORTA, true, "Jacinta, a cabra" },
	[T_FIGUEIRA] = { R_HORTA, false, "Figueira" },
	[T_CANA] = { R_HORTA, false, "Cana de pesca" },
	[T_AGUA] = { R_RIBEIRA, false, "Água da ribeira" },
	[T_BRILHO] = { R_RIBEIRA, false, "Coisa a brilhar no fundo" },
	[T_GLORIA] = { R_ALAMBIQUE, true, "Ti Glória" },
	[T_ALAMBIQUE] = { R_ALAMBIQUE, false, "Alambique" },
	[T_ARI] = { R_ARRAIAL, true, "Ari" },
	[T_BANDA] = { R_ARRAIAL, true, "Os Cegonhas do Ritmo, a banda" },
	[T_FARTURAS] = { R_ARRAIAL, false, "Barraca das farturas" },
};

enum { I_TELEMOVEL, I_BILHETE, I_CARTAZ, I_MOEDA, I_FIGOS, I_CANA, I_DENTADURA,
       I_COLONIA, I_MEDRONHO, I_NOTA, I_COUNT };

static const char *const ITEM_NAME[I_COUNT] = {
	"Telemóvel", "Bilhete do autocarro", "Cartaz da festa", "Moeda de dois euros",
	"Figos", "Cana de pesca", "Dentadura", "Água de Alfazema", "Garrafa de medronho",
	"Nota de cinco euros",
};

/* estados (flags) */
enum {
	F_CARTAZ = 1u << 0,      /* cartaz tirado do poste */
	F_MOEDA = 1u << 1,       /* moeda tirada da fonte (volta a 0 se for atirada) */
	F_CABRA = 1u << 2,       /* a cabra está a comer o cartaz */
	F_FIGOS = 1u << 3,
	F_CANA = 1u << 4,
	F_DENTADURA = 1u << 5,
	F_COLONIA = 1u << 6,     /* trocada pelos figos */
	F_PERFUME = 1u << 7,
	F_MEDRONHO = 1u << 8,    /* recebido da Ti Glória */
	F_ARI_MEDRONHO = 1u << 9,
	F_DANCA = 1u << 10,      /* aprendeu com a Dona Odete */
	F_SINO_PEDIDO = 1u << 11,
	F_SINO = 1u << 12,
	F_BANDA = 1u << 13,
	F_ARI = 1u << 14,        /* apresentou-se */
	F_ZE_ARI = 1u << 15,
	F_ALB_PEDIU = 1u << 16,
	F_GLORIA_PEDIU = 1u << 17,
	/* pontos já dados */
	P_CARTAZ = 1u << 20, P_MOEDA = 1u << 21, P_CABRA = 1u << 22, P_FIGOS = 1u << 23,
	P_CANA = 1u << 24, P_DENTADURA = 1u << 25, P_MEDRONHO = 1u << 26, P_COLONIA = 1u << 27,
	P_PERFUME = 1u << 28, P_DANCA = 1u << 29, P_SINO = 1u << 30, P_BANDA = 1u << 31,
};

#define HAS(g, i) ((g)->inv & (1u << (i)))
#define GIVE(g, i) ((g)->inv |= (1u << (i)))
#define TAKE(g, i) ((g)->inv &= ~(1u << (i)))
#define FL(g, f) (((g)->flags & (f)) != 0)

/* ---------------- texto ---------------- */

static const char *const NAMES[3] = { "Cláudio", "Cláudia", "Claude" };

const char *adv_player_name(int gender)
{
	return NAMES[gender >= 0 && gender < 3 ? gender : 0];
}

/* Escreve o texto com as marcas resolvidas e manda-o para a voz. */
static void say(const adv_state_t *g, const adv_io_t *io, const char *t)
{
	char out[1400];
	size_t n = 0;
	for (const char *p = t; *p && n < sizeof(out) - 1; p++) {
		if (*p == '{') {
			const char *end = strchr(p, '}');
			if (!end)
				break;
			if (end == p + 2 && p[1] == 'N') {
				const char *nm = adv_player_name(g->gender);
				size_t k = strlen(nm);
				if (n + k < sizeof(out)) {
					memcpy(out + n, nm, k);
					n += k;
				}
			} else {
				/* escolher a parte g->gender entre as barras */
				const char *s = p + 1;
				for (int i = 0; i < g->gender; i++) {
					const char *bar = memchr(s, '|', (size_t)(end - s));
					if (!bar) break;
					s = bar + 1;
				}
				const char *e = memchr(s, '|', (size_t)(end - s));
				if (!e) e = end;
				size_t k = (size_t)(e - s);
				if (n + k < sizeof(out)) {
					memcpy(out + n, s, k);
					n += k;
				}
			}
			p = end;
		} else {
			out[n++] = *p;
		}
	}
	out[n] = 0;
	if (io && io->say)
		io->say(io->ctx, out);
}

static void sound(const adv_io_t *io, int s)
{
	if (io && io->sound)
		io->sound(io->ctx, s);
}

static void award(adv_state_t *g, const adv_io_t *io, uint32_t pflag, int pts)
{
	if (g->flags & pflag)
		return;
	g->flags |= pflag;
	g->score += (uint8_t)pts;
	sound(io, SND_PONTOS);
	char b[48];
	snprintf(b, sizeof(b), "Mais %d pontos.", pts);
	say(g, io, b);
}

/* ---------------- estado ---------------- */

void adv_new(adv_state_t *g, int gender)
{
	memset(g, 0, sizeof(*g));
	g->magic = ADV_MAGIC;
	g->gender = (uint8_t)(gender >= 0 && gender < 3 ? gender : 0);
	g->room = R_PARAGEM;
	GIVE(g, I_TELEMOVEL);
	GIVE(g, I_BILHETE);
}

bool adv_valid(const adv_state_t *g)
{
	return g->magic == ADV_MAGIC && g->room < R_COUNT && g->gender < 3 && g->score <= 100;
}

bool adv_vira_playing(const adv_state_t *g)
{
	return FL(g, F_BANDA);
}

int adv_room(const adv_state_t *g)
{
	return g->room;
}

const char *adv_room_name(const adv_state_t *g)
{
	return ROOM_NAME[g->room];
}

const char *adv_verb_name(adv_verb_t v)
{
	static const char *const N[V_COUNT] = { "Olhar", "Falar", "Apanhar", "Usar", "Dar", "Ir",
		"Tentar", "Mochila" };
	return v < V_COUNT ? N[v] : "";
}

void adv_intro(const adv_state_t *g, const adv_io_t *io)
{
	say(g, io,
	    "Vale de Cegonhas, aldeia de xisto do interior transmontano, ao pé do Douro Internacional, sábado à noite. O último autocarro deixou-te na paragem "
	    "e o próximo só passa na segunda-feira. Por azar, ou por sorte, hoje é a Festa do Medronho, e a "
	    "aldeia inteira só fala de uma coisa: Ari, a pessoa mais desejada de Trás-os-Montes. Diz-se que quem "
	    "dançar o vira com Ari à meia-noite nunca mais volta igual para a cidade. Tu, {N}, "
	    "acabad{o|a|e} de levar com os pés em Lisboa, achas que mereces uma noite assim. Boa sorte. "
	    "Vais precisar.");
}

static bool visible(const adv_state_t *g, int t)
{
	if (THING[t].room != g->room)
		return false;
	switch (t) {
	case T_CARTAZ: return !FL(g, F_CARTAZ);
	case T_CANA: return !FL(g, F_CANA);
	case T_BRILHO: return !FL(g, F_DENTADURA);
	case T_PRATELEIRA: return !FL(g, F_COLONIA);
	default: return true;
	}
}

void adv_look(const adv_state_t *g, const adv_io_t *io)
{
	char b[1200];
	switch (g->room) {
	case R_PARAGEM:
		snprintf(b, sizeof(b), "Paragem do autocarro. Um banco de pedra e um horário desbotado pelo sol%s. "
		         "Ao fundo ouve-se a música do arraial. O caminho segue para o Largo da Igreja.",
		         FL(g, F_CARTAZ) ? "" : ", e um cartaz da festa colado ao poste");
		break;
	case R_LARGO:
		snprintf(b, sizeof(b), "Largo da Igreja. No meio, uma fonte velha cheia de moedas e de desejos por "
		         "cumprir. O Ti Zé Manel está sentado no banco, a ver quem passa, que é o desporto oficial da "
		         "aldeia. Daqui vai-se ao arraial, ao Café O Bicas, à mercearia, à igreja, à horta do Ti Zé e à "
		         "paragem do autocarro.");
		break;
	case R_CAFE:
		snprintf(b, sizeof(b), "Café O Bicas. Cheira a bagaço e a tremoços. O Bicas limpa copos atrás do "
		         "balcão; a Dona Odete, setenta anos e saia de folhos, bate o pé ao ritmo de coisa nenhuma; e ao "
		         "canto brilha uma jukebox dos anos setenta. Há uma porta para a casa de banho.");
		break;
	case R_WC:
		snprintf(b, sizeof(b), "A casa de banho do café. Um espelho rachado, um lavatório que pinga e uma "
		         "parede cheia de recados escritos à mão.");
		break;
	case R_MERCEARIA:
		snprintf(b, sizeof(b), "Mercearia da Dona Albertina. Vende-se de tudo: chouriços, pilhas, rebuçados e "
		         "notícias da vida alheia. %s",
		         FL(g, F_COLONIA) ? "Na prateleira das velas ficou um espaço vazio onde estava a Água de Alfazema."
		                          : "Numa prateleira, ao lado das velas, há um frasco de Água de Alfazema.");
		break;
	case R_IGREJA:
		snprintf(b, sizeof(b), "Igreja de Vale de Cegonhas, fresca e silenciosa. %s Ao pé da porta há uma "
		         "caixa das esmolas e, num canto, a corda do sino.",
		         FL(g, F_SINO) ? "O Prior Anselmo, aliviado, conta as velas."
		                       : "O Prior Anselmo anda de um lado para o outro, aflito.");
		break;
	case R_HORTA:
		snprintf(b, sizeof(b), "Horta do Ti Zé. %s%s A guardar tudo isto está a Jacinta, %s Um carreiro "
		         "desce para a ribeira.",
		         FL(g, F_FIGOS) ? "Uma figueira, já sem figos ao alcance da mão."
		                        : "Uma figueira carregada de figos maduros.",
		         FL(g, F_CANA) ? "" : " Encostada ao muro, uma cana de pesca.",
		         FL(g, F_CABRA) ? "uma cabra que agora só tem olhos para o cartaz da festa que está a mastigar."
		                        : "uma cabra com cara de poucos amigos.");
		break;
	case R_RIBEIRA:
		snprintf(b, sizeof(b), "A ribeira. A água corre fria e escura entre os juncos, e a lua faz-lhe "
		         "reflexos.%s Subindo, volta-se à horta; seguindo a margem, chega-se ao alambique da Ti Glória.",
		         FL(g, F_DENTADURA) ? "" : " No fundo, perto da margem, há qualquer coisa a brilhar.");
		break;
	case R_ALAMBIQUE:
		snprintf(b, sizeof(b), "O alambique da Ti Glória. Um caldeirão de cobre a fumegar e um cheiro a "
		         "medronho que embebeda só de respirar. A Ti Glória, oitenta e dois anos e um olhar de quem já "
		         "viu tudo e ainda quer ver mais, mexe no lume.");
		break;
	case R_ARRAIAL:
		snprintf(b, sizeof(b), "O arraial. Luzes coloridas, cheiro a farturas, e no palco Os Cegonhas do "
		         "Ritmo tocam %s. Junto à barraca das farturas está Ari: olhos escuros e o sorriso de quem sabe que todos olham. Meia aldeia finge que não está a olhar.",
		         FL(g, F_BANDA) ? "o vira, com toda a força" : "um bolero arrastado");
		break;
	default:
		b[0] = 0;
	}
	say(g, io, b);
}

int adv_scene_variant(const adv_state_t *g)
{
	switch (g->room) {
	case R_PARAGEM: return !FL(g, F_CARTAZ);
	case R_MERCEARIA: return !FL(g, F_COLONIA);
	case R_HORTA: return (!FL(g, F_CANA) ? 1 : 0) + (FL(g, F_CABRA) ? 2 : 0);
	case R_RIBEIRA: return !FL(g, F_DENTADURA);
	case R_ARRAIAL: return FL(g, F_BANDA);
	default: return 0;
	}
}

void adv_describe_scene(const adv_state_t *g, const adv_io_t *io)
{
	char b[900];
	switch (g->room) {
	case R_PARAGEM:
		snprintf(b, sizeof(b), "Na imagem: céu azul-escuro com estrelas e a lua cheia, à direita. À esquerda, o poste da "
		         "paragem com a placa BUS%s. Ao centro, um banco de pedra cinzento. Ao fundo, os montes e três casas de "
		         "xisto com telhados vermelhos e janelas acesas. Em baixo, a estrada.",
		         FL(g, F_CARTAZ) ? "" : " e um cartaz amarelo colado");
		break;
	case R_LARGO:
		snprintf(b, sizeof(b), "Na imagem: ao centro, a igreja branca, com porta de madeira e o sino amarelo na torre. À "
		         "volta, casas de xisto de telhados vermelhos e janelas acesas. À frente da igreja, a fonte azul. À "
		         "direita, o Ti Zé Manel sentado no banco, de boina preta. A lua no canto de cima, à direita.");
		break;
	case R_CAFE:
		snprintf(b, sizeof(b), "Na imagem: um interior castanho. Em cima, uma fila de garrafas verdes e cor de laranja. À "
		         "esquerda, o Bicas atrás do balcão, de camisa branca e bigode preto. Ao meio, a Dona Odete, de saia "
		         "vermelha e cabelo grisalho. À direita, a jukebox vermelha e amarela com luzes coloridas, e a porta da "
		         "casa de banho.");
		break;
	case R_WC:
		snprintf(b, sizeof(b), "Na imagem: azulejos brancos. À esquerda, um espelho azul rachado por cima do lavatório, "
		         "que pinga. Ao meio, riscos coloridos na parede: são os recados. À direita, a sanita.");
		break;
	case R_MERCEARIA:
		snprintf(b, sizeof(b), "Na imagem: duas prateleiras cheias de frascos e caixas de todas as cores%s. À direita, uma "
		         "fila de chouriços vermelhos pendurados. Atrás do balcão, a Dona Albertina, de bata azul e permanente "
		         "branca.",
		         FL(g, F_COLONIA) ? "" : "; na de baixo, à direita, o frasco lilás da Água de Alfazema");
		break;
	case R_IGREJA:
		snprintf(b, sizeof(b), "Na imagem: um interior branco. Ao centro, o altar de madeira com uma cruz dourada e duas "
		         "velas. Bancos de madeira dos dois lados. À esquerda, a caixa das esmolas. À direita, o Prior, de batina "
		         "preta e colarinho branco, e encostada à parede a corda do sino.");
		break;
	case R_HORTA:
		snprintf(b, sizeof(b), "Na imagem: noite, com a lua à esquerda. Um muro de pedra cinzenta de ponta a ponta. À "
		         "direita, a figueira verde cheia de figos lilases. À esquerda, a Jacinta, uma cabra branca de cornos%s.%s",
		         FL(g, F_CABRA) ? ", com o cartaz amarelo na boca" : "",
		         FL(g, F_CANA) ? "" : " Encostada ao muro, à direita, a cana de pesca.");
		break;
	case R_RIBEIRA:
		snprintf(b, sizeof(b), "Na imagem: a lua no alto e o reflexo amarelo dela na água. Uma faixa de margem verde com "
		         "juncos dos dois lados, e em baixo a água azul às riscas.%s",
		         FL(g, F_DENTADURA) ? "" : " No fundo, à esquerda, uma coisa branca a brilhar.");
		break;
	case R_ALAMBIQUE:
		snprintf(b, sizeof(b), "Na imagem: um caldeirão de cobre cor de laranja sobre o lume, com um tubo que vai até "
		         "outra bola de cobre. À esquerda, duas pipas de madeira. À direita, a Ti Glória, toda de preto, de "
		         "cabelo branco e batom vermelho.");
		break;
	case R_ARRAIAL:
		snprintf(b, sizeof(b), "Na imagem: um fio de luzes coloridas de ponta a ponta. À esquerda, a barraca branca das "
		         "farturas, de telhado vermelho. Ao meio, Ari, de camisa cor-de-rosa aberta e cabelo preto, e ao lado "
		         "duas pessoas a olhar. À direita, no palco de madeira, a banda: acordeão, bombo e vocalista%s.",
		         FL(g, F_BANDA) ? ", com notas de música no ar" : "");
		break;
	default:
		b[0] = 0;
	}
	say(g, io, b);
}

void adv_score(const adv_state_t *g, const adv_io_t *io)
{
	char b[80];
	snprintf(b, sizeof(b), "%d pontos de 100.", g->score);
	say(g, io, b);
}

/* ---------------- opções ---------------- */

enum { O_VOLTA = 0, O_SELF = 1, O_THING = 100, O_ITEM = 200, O_TOPIC = 300, O_ACTION = 400 };

/* acções de Tentar */
enum { A_DESEJO, A_BEBIDA, A_ESPELHO, A_AUTOCLISMO, A_SINO, A_ESMOLAS, A_MERGULHAR, A_PROVAR,
       A_DANCAR, A_FARTURA, A_BEBER, A_COUNT };
static const char *const ACTION_NAME[A_COUNT] = {
	"Fazer um desejo na fonte", "Pedir uma bebida ao Bicas", "Ver-me ao espelho", "Puxar o autoclismo",
	"Puxar a corda do sino", "Tirar dinheiro da caixa das esmolas", "Mergulhar na ribeira",
	"Provar o medronho do alambique", "Convidar Ari para dançar", "Comprar uma fartura",
	"Beber o medronho",
};

static int add(adv_opt_t *out, int n, int max, int id, const char *name)
{
	if (n < max) {
		out[n].id = id;
		snprintf(out[n].name, sizeof(out[n].name), "%s", name);
		n++;
	}
	return n;
}

static int items(const adv_state_t *g, adv_opt_t *out, int n, int max)
{
	for (int i = 0; i < I_COUNT; i++)
		if (HAS(g, i))
			n = add(out, n, max, O_ITEM + i, ITEM_NAME[i]);
	return n;
}

int adv_options(const adv_state_t *g, adv_verb_t v, adv_opt_t *out, int max)
{
	int n = 0;
	switch (v) {
	case V_OLHAR:
		n = add(out, n, max, O_VOLTA, "À volta");
		for (int t = 0; t < T_COUNT; t++)
			if (visible(g, t))
				n = add(out, n, max, O_THING + t, THING[t].name);
		n = items(g, out, n, max);
		break;
	case V_FALAR:
		for (int t = 0; t < T_COUNT; t++)
			if (visible(g, t) && THING[t].person)
				n = add(out, n, max, O_THING + t, THING[t].name);
		break;
	case V_APANHAR:
		for (int t = 0; t < T_COUNT; t++)
			if (visible(g, t) && !THING[t].person)
				n = add(out, n, max, O_THING + t, THING[t].name);
		break;
	case V_USAR:
	case V_DAR:
	case V_MOCHILA:
		n = items(g, out, n, max);
		break;
	case V_IR:
		for (int i = 0; EXITS[g->room][i] >= 0; i++)
			n = add(out, n, max, EXITS[g->room][i], ROOM_NAME[EXITS[g->room][i]]);
		break;
	case V_TENTAR:
		switch (g->room) {
		case R_LARGO: n = add(out, n, max, O_ACTION + A_DESEJO, ACTION_NAME[A_DESEJO]); break;
		case R_CAFE: n = add(out, n, max, O_ACTION + A_BEBIDA, ACTION_NAME[A_BEBIDA]); break;
		case R_WC:
			n = add(out, n, max, O_ACTION + A_ESPELHO, ACTION_NAME[A_ESPELHO]);
			n = add(out, n, max, O_ACTION + A_AUTOCLISMO, ACTION_NAME[A_AUTOCLISMO]);
			break;
		case R_IGREJA:
			n = add(out, n, max, O_ACTION + A_SINO, ACTION_NAME[A_SINO]);
			n = add(out, n, max, O_ACTION + A_ESMOLAS, ACTION_NAME[A_ESMOLAS]);
			break;
		case R_RIBEIRA: n = add(out, n, max, O_ACTION + A_MERGULHAR, ACTION_NAME[A_MERGULHAR]); break;
		case R_ALAMBIQUE: n = add(out, n, max, O_ACTION + A_PROVAR, ACTION_NAME[A_PROVAR]); break;
		case R_ARRAIAL:
			n = add(out, n, max, O_ACTION + A_DANCAR, ACTION_NAME[A_DANCAR]);
			n = add(out, n, max, O_ACTION + A_FARTURA, ACTION_NAME[A_FARTURA]);
			break;
		}
		if (HAS(g, I_MEDRONHO))
			n = add(out, n, max, O_ACTION + A_BEBER, ACTION_NAME[A_BEBER]);
		break;
	default:
		break;
	}
	return n;
}

/* temas de conversa */
enum {
	TP_ZE_ARI, TP_ZE_FONTE, TP_ZE_ALDEIA, TP_ZE_CONSELHO,
	TP_BICAS_JUKEBOX, TP_BICAS_BEBIDA, TP_BICAS_ARI,
	TP_ODETE_DANCAR, TP_ODETE_CORRIDINHO,
	TP_ALB_COLONIA, TP_ALB_MEXERICOS, TP_ALB_ARI,
	TP_PRIOR_PASSA, TP_PRIOR_CONFESSAR, TP_PRIOR_ARI,
	TP_CABRA_OLA, TP_CABRA_FESTAS,
	TP_GLORIA_MEDRONHO, TP_GLORIA_ELOGIO, TP_GLORIA_ARI,
	TP_ARI_APRESENTAR, TP_ARI_PIROPO, TP_ARI_GOSTOS, TP_ARI_DANCAR,
	TP_BANDA_PEDIR, TP_BANDA_ELOGIO,
};

static const struct {
	uint8_t who;
	const char *name;
} TOPIC[] = {
	{ T_ZE, "Quem é Ari?" }, { T_ZE, "A fonte" }, { T_ZE, "A aldeia" }, { T_ZE, "Pedir um conselho amoroso" },
	{ T_BICAS, "A jukebox" }, { T_BICAS, "Pedir uma bebida" }, { T_BICAS, "Ari" },
	{ T_ODETE, "Pedir para dançar" }, { T_ODETE, "O vira" },
	{ T_ALBERTINA, "Comprar a Água de Alfazema" }, { T_ALBERTINA, "Mexericos" }, { T_ALBERTINA, "Ari" },
	{ T_PRIOR, "Perguntar o que se passa" }, { T_PRIOR, "Confessar-me" }, { T_PRIOR, "Ari" },
	{ T_CABRA, "Dizer olá" }, { T_CABRA, "Fazer-lhe festas" },
	{ T_GLORIA, "Pedir uma garrafa de medronho" }, { T_GLORIA, "Fazer-lhe um elogio" }, { T_GLORIA, "Ari" },
	{ T_ARI, "Apresentar-me" }, { T_ARI, "Dizer um piropo" }, { T_ARI, "Perguntar do que Ari gosta" },
	{ T_ARI, "Convidar para dançar" },
	{ T_BANDA, "Pedir o vira" }, { T_BANDA, "Elogiar a banda" },
};
#define N_TOPICS ((int)(sizeof(TOPIC) / sizeof(TOPIC[0])))

int adv_options2(const adv_state_t *g, adv_verb_t v, int a, adv_opt_t *out, int max)
{
	int n = 0;
	if (v == V_FALAR) {
		for (int i = 0; i < N_TOPICS; i++)
			if (O_THING + TOPIC[i].who == a)
				n = add(out, n, max, O_TOPIC + i, TOPIC[i].name);
	} else if (v == V_USAR) {
		n = add(out, n, max, O_SELF, "Em mim");
		for (int t = 0; t < T_COUNT; t++)
			if (visible(g, t))
				n = add(out, n, max, O_THING + t, THING[t].name);
	} else if (v == V_DAR) {
		for (int t = 0; t < T_COUNT; t++)
			if (visible(g, t) && THING[t].person)
				n = add(out, n, max, O_THING + t, THING[t].name);
	}
	return n;
}

/* ---------------- acções ---------------- */

static int lose(adv_state_t *g, const adv_io_t *io, const char *text)
{
	sound(io, SND_MORTE);
	say(g, io, text);
	char b[96];
	snprintf(b, sizeof(b), "Perdeste, com %d pontos de 100. A aventura recomeça do início.", g->score);
	say(g, io, b);
	return ADV_MORREU;
}

static void nothing(adv_state_t *g, const adv_io_t *io)
{
	static const char *const L[] = {
		"Isso não resulta.", "Não me parece boa ideia.",
		"Experimentas, mas nada acontece. Felizmente, ninguém viu.",
		"Hum. Não.",
	};
	say(g, io, L[g->moves % 4]);
}

static void look_thing(adv_state_t *g, const adv_io_t *io, int t)
{
	switch (t) {
	case T_HORARIO: say(g, io, "Próximo autocarro: segunda-feira às sete e um quarto. Alguém escreveu por baixo, à caneta: se tiveres sorte."); break;
	case T_CARTAZ: say(g, io, "Festa do Medronho de Vale de Cegonhas. Arraial, farturas e baile até de madrugada. Em letra pequena: patrocínio da Mercearia Albertina, do Café O Bicas e da Funerária Paz Eterna."); break;
	case T_BANCO: say(g, io, "Um banco de pedra, frio, onde gerações de namorados gravaram as iniciais. Algumas estão riscadas com raiva."); break;
	case T_FONTE:
		say(g, io, FL(g, F_MOEDA) ? "Na fonte só sobram cêntimos e um botão de calças. De quem será o botão, ninguém pergunta."
		                          : "A fonte tem moedas de todos os tamanhos. Uma de dois euros brilha mesmo à beira.");
		break;
	case T_ZE: say(g, io, "Oitenta anos, boina, palito ao canto da boca. Sabe tudo sobre toda a gente, e o que não sabe inventa."); break;
	case T_BICAS: say(g, io, "Bigode farto e um avental com nódoas de três festas diferentes. Olha para ti como quem calcula quanto vais gastar."); break;
	case T_JUKEBOX: say(g, io, "Uma jukebox antiga. Um papel colado diz: só moedas de dois euros. Vira, número sete."); break;
	case T_ODETE: say(g, io, "A Dona Odete foi campeã de vira em mil novecentos e setenta e quatro, e não deixa ninguém esquecer."); break;
	case T_ESPELHO:
		say(g, io, FL(g, F_PERFUME) ? "Vês {N} no espelho rachado, a cheirar a alfazema. Se fosses Ari, também te davas uma oportunidade."
		                            : "Vês {N} no espelho rachado. Com boa vontade e pouca luz, até tens o teu encanto.");
		break;
	case T_PAREDE: say(g, io, "Recados na parede: o Bicas põe água no vinho. Ari, liga-me. E, em letra tremida: para uma noite inesquecível, Ti Glória, desde mil novecentos e cinquenta e dois."); break;
	case T_ALBERTINA: say(g, io, "Sessenta anos, permanente feita no sábado, e uma memória de elefante para a vida dos outros."); break;
	case T_PRATELEIRA: say(g, io, "Um frasco de Água de Alfazema, o perfume das avós portuguesas. Cinco euros, diz a etiqueta."); break;
	case T_PRIOR: say(g, io, FL(g, F_SINO) ? "O Prior Anselmo, redondo, corado e finalmente sossegado." : "O Prior Anselmo, redondo e corado. Está nervoso e não pára de olhar para o relógio."); break;
	case T_ESMOLAS: say(g, io, "Uma caixa de madeira com uma ranhura e um cadeado velho. Lá dentro tilintam as moedas dos pecadores arrependidos."); break;
	case T_SINO: say(g, io, "Uma corda grossa que sobe até ao campanário."); break;
	case T_CABRA:
		say(g, io, FL(g, F_CABRA) ? "A Jacinta mastiga o cartaz de olhos fechados, em êxtase."
		                          : "A Jacinta olha para ti, baixa a cabeça e raspa o chão com a pata. Não é um convite para dançar.");
		break;
	case T_FIGUEIRA: say(g, io, FL(g, F_FIGOS) ? "Já só há figos lá em cima, onde só os pássaros chegam." : "Figos roxos, maduros, a pedir para ser colhidos."); break;
	case T_CANA: say(g, io, "Uma cana de pesca comprida, com anzol e tudo."); break;
	case T_AGUA: say(g, io, "Água gelada da serra. Corre com mais força do que parece."); break;
	case T_BRILHO: say(g, io, "Está no fundo, a um braço e meio da margem. Parece... uma dentadura."); break;
	case T_GLORIA: say(g, io, "Pequena, enrugada, de avental preto e batom vermelho. Pisca-te o olho sem pudor nenhum."); break;
	case T_ALAMBIQUE: say(g, io, "Cobre velho, remendado com arame. Pinga medronho gota a gota, como um relógio que conta bebedeiras."); break;
	case T_ARI: say(g, io, "Ari. Cabelo solto, camisa aberta no ponto exacto entre o decente e o perigoso, e um riso que se ouve por cima da banda. Toda a gente quer dançar com Ari. Ari, pelos vistos, quer dançar com quem perceber o que Ari quer."); break;
	case T_BANDA: say(g, io, "Os Cegonhas do Ritmo: um acordeão, uma bateria e um vocalista que já viu melhores dias. Tocam o que se lhes pedir, se o pedido vier acompanhado."); break;
	case T_FARTURAS: say(g, io, "Farturas a fritar. O cheiro é quase tão tentador como Ari."); break;
	}
}

static void look_item(adv_state_t *g, const adv_io_t *io, int i)
{
	static const char *const D[I_COUNT] = {
		"O teu telemóvel. Sem rede. Em Vale de Cegonhas, a rede social é o Ti Zé Manel.",
		"O bilhete do autocarro, só de ida. Na altura pareceu boa ideia.",
		"O cartaz da Festa do Medronho. Papel grosso, cola ainda fresca.",
		"Uma moeda de dois euros, ainda molhada de desejos alheios.",
		"Figos maduros, quentes do sol do dia.",
		"Uma cana de pesca comprida, com anzol e tudo.",
		"Uma dentadura postiça, com um dente de ouro. Sorri-te sozinha.",
		"Água de Alfazema. Cheira a domingo de manhã e a casamento na aldeia.",
		"Uma garrafa de medronho da Ti Glória. Cinquenta graus de pura lenda.",
		"Uma nota de cinco euros, abençoada pelo Prior.",
	};
	say(g, io, D[i]);
}

static int goat_guard(adv_state_t *g, const adv_io_t *io)
{
	if (FL(g, F_CABRA))
		return -1;
	sound(io, SND_CABRA);
	if (g->goat_warn == 0) {
		g->goat_warn = 1;
		say(g, io, "Mal estendes a mão, a Jacinta baixa a cabeça e avança dois passos. É o último aviso que vais ter.");
		return ADV_OK;
	}
	return lose(g, io, "A Jacinta marra-te com a força de um comboio. Voas por cima do muro, rolas pelo carreiro e "
	                   "cais na ribeira, onde a corrente te leva, com muita dignidade, até ao mar. Dizem que deste à "
	                   "costa do lado espanhol do Douro, sem calças e sem vontade de voltar.");
}

static int take(adv_state_t *g, const adv_io_t *io, int t)
{
	int r;
	switch (t) {
	case T_CARTAZ:
		g->flags |= F_CARTAZ;
		GIVE(g, I_CARTAZ);
		say(g, io, "Descolas o cartaz do poste com cuidado. Fica contigo.");
		award(g, io, P_CARTAZ, 5);
		return ADV_OK;
	case T_FONTE:
		if (FL(g, F_MOEDA) || HAS(g, I_MOEDA)) {
			say(g, io, "Só sobram cêntimos. Nem para um desejo pequenino.");
			return ADV_OK;
		}
		g->flags |= F_MOEDA;
		GIVE(g, I_MOEDA);
		say(g, io, "Olhas à volta e ninguém vê, excepto o Ti Zé, que vê sempre tudo. Lá se vai a tua sorte no amor, diz ele. Ficas com uma moeda de dois euros.");
		award(g, io, P_MOEDA, 5);
		return ADV_OK;
	case T_FIGUEIRA:
		if ((r = goat_guard(g, io)) >= 0)
			return r;
		if (FL(g, F_FIGOS)) {
			say(g, io, "Os que sobram estão lá no alto. Os pássaros agradecem.");
			return ADV_OK;
		}
		g->flags |= F_FIGOS;
		GIVE(g, I_FIGOS);
		say(g, io, "Colhes uma mão-cheia de figos maduros. O Ti Zé vai jurar que foi a cabra.");
		award(g, io, P_FIGOS, 5);
		return ADV_OK;
	case T_CANA:
		if ((r = goat_guard(g, io)) >= 0)
			return r;
		g->flags |= F_CANA;
		GIVE(g, I_CANA);
		say(g, io, "Ficas com a cana de pesca. Comprida, flexível, e sem ninguém a reclamar.");
		award(g, io, P_CANA, 5);
		return ADV_OK;
	case T_BRILHO:
		say(g, io, "Está fundo e a água está gelada. Precisavas de qualquer coisa comprida para lá chegar.");
		return ADV_OK;
	case T_PRATELEIRA:
		if (g->steal_warn++ == 0)
			say(g, io, "A Dona Albertina dá-te uma palmada na mão. Isto não é Lisboa! Aqui paga-se, ou troca-se.");
		else
			say(g, io, "A Dona Albertina nem levanta os olhos: já te disse, querid{o|a|e}. Paga-se, ou troca-se.");
		return ADV_OK;
	case T_AGUA:
		say(g, io, "Molhas a mão. Está gelada. Ficas com a mão molhada, e mais nada.");
		return ADV_OK;
	default:
		say(g, io, "Não dá para levar isso.");
		return ADV_OK;
	}
}

static int drink(adv_state_t *g, const adv_io_t *io)
{
	return lose(g, io, "Dás um gole. Depois outro. A partir do terceiro, as memórias falham. Acordas na segunda-feira "
	                   "de manhã na paragem, abraçad{o|a|e} ao horário, com o autocarro a buzinar. A festa acabou, Ari "
	                   "dançou com outra pessoa, e dizem que cantaste o hino nacional em cima da fonte.");
}

static int dance(adv_state_t *g, const adv_io_t *io)
{
	const char *why = NULL;
	if (!FL(g, F_PERFUME))
		why = "Ari aproxima-se, cheira o ar e recua. Cheiras a autocarro e a desilusão. Volta quando cheirares como deve ser.";
	else if (!FL(g, F_ARI_MEDRONHO))
		why = "Dançar a seco? Nem pensar, diz Ari. Ninguém me tira para dançar sem me trazer um medronho a sério.";
	else if (!FL(g, F_DANCA))
		why = "Ari puxa-te para a pista. Pisas-lhe o pé. Duas vezes. Não sabes o vira, pois não? Vai aprender, e depois falamos.";
	else if (!FL(g, F_BANDA))
		why = "Com este bolero? Eu só danço o vira, diz Ari. Convence a banda.";
	if (why) {
		g->ari_fails++;
		say(g, io, why);
		if (g->ari_fails >= 3)
			return lose(g, io, "Ari suspira: três vezes já é teimosia. E vai dançar com o Presidente da Junta, que, diga-se, "
			                   "dança muito bem. Ficas a comer farturas sozinh{o|a|e} até de madrugada.");
		say(g, io, g->ari_fails == 1 ? "Ari já te disse que não uma vez. À terceira, desiste de ti."
		                             : "Ari já te disse que não duas vezes. Mais uma e acabou.");
		return ADV_OK;
	}
	sound(io, SND_CORRIDINHO);
	say(g, io, "Ari pega-te na mão e leva-te para o meio da pista. O vira acelera, a Dona Odete grita da beira do "
	           "palco, e tu rodas com Ari como se tivesses nascido em Vale de Cegonhas. À meia-noite em ponto, Ari "
	           "encosta a boca ao teu ouvido: cheiras a alfazema e danças como gente. Sabes que o próximo autocarro "
	           "só passa na segunda-feira? Sabes. E, pela primeira vez, ainda bem. O que aconteceu a seguir fica entre "
	           "vocês, a lua e o Ti Zé Manel, que, claro, viu tudo.");
	sound(io, SND_VITORIA);
	char b[120];
	snprintf(b, sizeof(b), "Fim. Ganhaste, com %d pontos de 100. Parabéns, {N}!", g->score);
	say(g, io, b);
	return ADV_GANHOU;
}

static int talk(adv_state_t *g, const adv_io_t *io, int topic)
{
	switch (topic) {
	case TP_ZE_ARI:
		g->flags |= F_ZE_ARI;
		say(g, io, "Ari? Ah, Ari... Metade da aldeia suspira por Ari e a outra metade mente. Mas eu sei o segredo, que "
		           "eu sei tudo. Ari só dança o vira, nunca o bolero. Só com quem cheire a alfazema, como as avós "
		           "de antigamente. E nunca diz que não a um medronho da Ti Glória. Agora, o vira também se tem de "
		           "saber dançar, e isso já é contigo.");
		break;
	case TP_ZE_FONTE:
		say(g, io, "A fonte? Diz-se que quem lá tira uma moeda perde a sorte no amor. Eu tirei uma em mil novecentos e sessenta e casei três vezes. Tira as tuas conclusões.");
		break;
	case TP_ZE_ALDEIA:
		say(g, io, "Aqui não se passa nada, e o que se passa, sei eu primeiro. Por exemplo: o Presidente da Junta vai regar a horta da cabeleireira todas as terças-feiras. E ela nem tem horta.");
		break;
	case TP_ZE_CONSELHO:
		say(g, io, "Conselho? Na minha idade, o melhor conselho que te dou é este: aproveita enquanto as costas deixam.");
		break;
	case TP_BICAS_JUKEBOX:
		say(g, io, "A jukebox só come moedas de dois euros. O vira é o número sete. Se o puseres, a Dona Odete ensina-te os passos de graça. Bem, de graça não: ela apalpa um bocadinho.");
		break;
	case TP_BICAS_BEBIDA:
		say(g, io, "Mostra-me o dinheiro primeiro. Fiado, só para quem casou cá na terra. Queres casar? A minha prima está livre, e tem quintal.");
		break;
	case TP_BICAS_ARI:
		say(g, io, "Ari esteve cá às oito. Bebeu um galão e deixou três corações partidos e uma gorjeta. Quem me dera ser assim.");
		break;
	case TP_ODETE_DANCAR:
		say(g, io, FL(g, F_DANCA) ? "Já te ensinei tudo o que sei. Bem, quase tudo. O resto só depois das duas da manhã."
		                          : "Sem música não danço, meu amor. Põe o número sete na jukebox e logo vês o que estas ancas ainda fazem.");
		break;
	case TP_ODETE_CORRIDINHO:
		say(g, io, "O vira é como o amor: vira, vira, vira, e no fim ficas tont{o|a|e} e sem fôlego.");
		break;
	case TP_ALB_COLONIA:
		if (FL(g, F_COLONIA)) {
			say(g, io, "Já a levaste, e fizeste bom negócio. Os figos estavam divinais.");
		} else if (!FL(g, F_ALB_PEDIU)) {
			g->flags |= F_ALB_PEDIU;
			say(g, io, "São cinco euros. Não tens? Então faz-me um favor: traz-me figos da figueira do Ti Zé. A minha "
			           "compota de figo é famosa, e aquele forreta nunca mos dá. Figos por perfume, é negócio justo.");
		} else {
			say(g, io, "Figos, querid{o|a|e}. Sem figos não há perfume.");
		}
		break;
	case TP_ALB_MEXERICOS:
		say(g, io, "Não sou de mexericos, Deus me livre. Mas olha: o Prior anda aflito, porque o sacristão bebeu medronho "
		           "a mais e não há quem toque o sino das onze. E a Ti Glória perdeu a dentadura. Onde, não sei, mas anda "
		           "para aí a falar de banhos ao luar.");
		break;
	case TP_ALB_ARI:
		say(g, io, "Ari comprou aqui um frasco de Água de Alfazema para a avó, no Natal. Disse que é o cheiro de que mais gosta no mundo. Eu só estou a dizer.");
		break;
	case TP_PRIOR_PASSA:
		if (FL(g, F_SINO)) {
			say(g, io, "Graças a ti, já nada. Vai à festa, filh{o|a|e}, e porta-te mais ou menos bem.");
		} else {
			g->flags |= F_SINO_PEDIDO;
			say(g, io, "Ai, filh{o|a|e}, uma desgraça! O sacristão bebeu medronho a mais e está a dormir atrás do altar. Se "
			           "o sino não tocar às onze, a festa não começa a sério e a aldeia culpa-me a mim. Toca-me tu o sino, "
			           "por caridade, e dou-te cinco euros. E uma absolvição antecipada, que pela tua cara vais precisar.");
		}
		break;
	case TP_PRIOR_CONFESSAR:
		say(g, io, "Confessar o quê? Pensamentos com Ari? Ó filh{o|a|e}, nessa fila está meia freguesia. Três avé-marias e um banho frio.");
		break;
	case TP_PRIOR_ARI:
		say(g, io, "Ari vem à missa todos os domingos. Desde que Ari começou a vir, a igreja enche. Não sei se é da fé.");
		break;
	case TP_CABRA_OLA:
		sound(io, SND_CABRA);
		say(g, io, FL(g, F_CABRA) ? "A Jacinta nem levanta os olhos do cartaz." : "Mééé. A Jacinta não está para conversas.");
		break;
	case TP_CABRA_FESTAS:
		say(g, io, FL(g, F_CABRA) ? "A Jacinta deixa-te fazer-lhe festas. Cheira a papel e a felicidade."
		                          : "A Jacinta mostra-te os dentes. Melhor não.");
		break;
	case TP_GLORIA_MEDRONHO:
		if (FL(g, F_MEDRONHO)) {
			say(g, io, "Já tens a tua garrafa, malandr{o|a|e}. Bebe com cabeça, ou melhor, dá-a a quem a mereça.");
		} else {
			g->flags |= F_GLORIA_PEDIU;
			say(g, io, "O meu medronho não se vende, troca-se. E agora só o troco por uma coisa: a minha dentadura. Perdi-a "
			           "ontem à noite na ribeira, no meu banho ao luar. Sim, ao luar, e nuinha como vim ao mundo, que eu "
			           "ainda tenho muito para mostrar. Traz-ma e a garrafa é tua.");
		}
		break;
	case TP_GLORIA_ELOGIO:
		say(g, io, "Ai, que atrevid{o|a|e}! Se eu tivesse menos cinquenta anos, levava-te para trás do alambique e ensinava-te a destilar outra coisa. Assim, contento-me com o elogio.");
		break;
	case TP_GLORIA_ARI:
		say(g, io, "Fui eu que segurei Ari no baptizado. Já nessa altura chorava menos do que os que agora suspiram por Ari. E tem bom gosto: só bebe o meu medronho.");
		break;
	case TP_ARI_APRESENTAR:
		g->flags |= F_ARI;
		say(g, io, "Ari olha-te de cima a baixo, devagar. Gente nova. Gosto. Chamas-te {N}? Bom nome para se gritar no meio de uma festa.");
		break;
	case TP_ARI_PIROPO: {
		static const char *const P[3] = {
			"Dizes: se a beleza pagasse imposto, as Finanças vinham buscar-te a casa. Ari ri-se: esse é velho. Mas ao menos não falaste do tempo.",
			"Dizes: o teu pai era pasteleiro? É que és um doce. Ari revira os olhos com tanta força que quase se ouve.",
			"Dizes: não sou daqui, mas posso ficar. Ari sorri, pela primeira vez a sério. Veremos.",
		};
		say(g, io, P[g->moves % 3]);
		break;
	}
	case TP_ARI_GOSTOS:
		say(g, io, "Ari encolhe os ombros. Gosto de música com alma, de quem cheire a casa de avó, e de medronho a sério. O resto vem por arrasto.");
		break;
	case TP_ARI_DANCAR:
		return dance(g, io);
	case TP_BANDA_PEDIR:
		say(g, io, FL(g, F_BANDA) ? "Já estamos a tocar, não ouves? Vai mas é dançar!"
		                          : "O vocalista esfrega o polegar no indicador. Pedidos, só com gorjeta, amig{o|a|e}. A arte não vive do ar.");
		break;
	case TP_BANDA_ELOGIO:
		say(g, io, "Obrigado! Somos os melhores do distrito. Também somos os únicos, mas isso não interessa.");
		break;
	}
	return ADV_OK;
}

static int feed_goat(adv_state_t *g, const adv_io_t *io)
{
	TAKE(g, I_CARTAZ);
	g->flags |= F_CABRA;
	sound(io, SND_CABRA);
	say(g, io, "Estendes o cartaz à Jacinta. Ela cheira-o, pensa, e come-o com um prazer quase indecente. Agora só tem olhos para o papel. A figueira e a cana de pesca estão livres.");
	award(g, io, P_CABRA, 10);
	return ADV_OK;
}

static int use(adv_state_t *g, const adv_io_t *io, int item, int target)
{
	int t = target >= O_THING && target < O_ITEM ? target - O_THING : -1;
	bool self = target == O_SELF;
	switch (item) {
	case I_TELEMOVEL:
		say(g, io, "Sem rede. Nem uma barrinha. Em Vale de Cegonhas, quem quer falar com alguém vai a casa dele.");
		return ADV_OK;
	case I_CARTAZ:
		if (t == T_CABRA)
			return feed_goat(g, io);
		break;
	case I_MOEDA:
		if (t == T_JUKEBOX) {
			TAKE(g, I_MOEDA);
			g->flags |= F_DANCA;
			sound(io, SND_JUKEBOX);
			say(g, io, "A moeda cai, a jukebox estremece e arranca o vira. A Dona Odete salta do banco como se tivesse "
			           "vinte anos, agarra-te pela cintura, e roda, roda, pé para a frente, pé para trás. Mexe essas ancas, "
			           "que o vira é como o amor: no fim ficas tont{o|a|e} e sem fôlego! Quando a música acaba, sabes "
			           "dançar o vira. E a Dona Odete sabe mais sobre o teu corpo do que o teu médico.");
			award(g, io, P_DANCA, 10);
			return ADV_OK;
		}
		if (t == T_FONTE) {
			TAKE(g, I_MOEDA);
			g->flags &= ~(uint32_t)F_MOEDA;
			say(g, io, "Atiras a moeda à fonte e pedes um desejo. Ficas sem moeda. A fonte fica com mais um desejo para não cumprir.");
			return ADV_OK;
		}
		break;
	case I_CANA:
		if (t == T_BRILHO || t == T_AGUA) {
			if (FL(g, F_DENTADURA)) {
				say(g, io, "Pescas um bocado. Nada morde. Os peixes da ribeira são mais espertos do que parecem.");
				return ADV_OK;
			}
			g->flags |= F_DENTADURA;
			GIVE(g, I_DENTADURA);
			sound(io, SND_AGUA);
			say(g, io, "Estendes a cana e pescas com paciência. À terceira tentativa, o anzol prende a dentadura pelo dente de ouro. Sai da água a sorrir-te. É a coisa mais assustadora que viste hoje.");
			award(g, io, P_DENTADURA, 10);
			return ADV_OK;
		}
		break;
	case I_COLONIA:
		if (self || t == T_ESPELHO) {
			g->flags |= F_PERFUME;
			say(g, io, "Borrifas-te com Água de Alfazema. Muito. Talvez demasiado. Cheiras a avó em dia de casamento, que, segundo dizem, é exactamente o que Ari gosta.");
			award(g, io, P_PERFUME, 5);
			return ADV_OK;
		}
		break;
	case I_MEDRONHO:
		if (self)
			return drink(g, io);
		break;
	case I_FIGOS:
		if (self) {
			say(g, io, "Comes um figo. Está divinal. Mas a Dona Albertina queria-os, por isso paras ao primeiro.");
			return ADV_OK;
		}
		break;
	case I_NOTA:
		if (t == T_JUKEBOX) {
			say(g, io, "A jukebox só aceita moedas de dois euros.");
			return ADV_OK;
		}
		break;
	case I_DENTADURA:
		if (self) {
			say(g, io, "Experimentas a dentadura. Não te serve, e agora sabes a que sabe a boca da Ti Glória. Tira-a depressa.");
			return ADV_OK;
		}
		break;
	}
	nothing(g, io);
	return ADV_OK;
}

static int give(adv_state_t *g, const adv_io_t *io, int item, int who)
{
	int t = who - O_THING;
	if (t < 0 || t >= T_COUNT)
		return ADV_OK;
	if (t == T_CABRA) {
		if (item == I_CARTAZ)
			return feed_goat(g, io);
		if (item == I_FIGOS) {
			say(g, io, "A Jacinta cheira os figos e desvia a cara. Prefere papel. Cabras.");
			return ADV_OK;
		}
		say(g, io, "A Jacinta cheira e despreza.");
		return ADV_OK;
	}
	if (item == I_FIGOS && t == T_ALBERTINA) {
		TAKE(g, I_FIGOS);
		GIVE(g, I_COLONIA);
		g->flags |= F_COLONIA;
		say(g, io, "A Dona Albertina agarra nos figos como quem agarra num bebé. Ai, os figos do forreta! Toma lá a Água de Alfazema, e usa-a bem, que ela faz milagres.");
		award(g, io, P_COLONIA, 5);
		return ADV_OK;
	}
	if (item == I_DENTADURA && t == T_GLORIA) {
		TAKE(g, I_DENTADURA);
		GIVE(g, I_MEDRONHO);
		g->flags |= F_MEDRONHO;
		say(g, io, "A Ti Glória põe a dentadura com um estalido e sorri-te com o dente de ouro a brilhar. Agora sim, já posso morder outra vez. Dá-te uma garrafa de medronho e uma palmada no rabo, por esta ordem.");
		award(g, io, P_MEDRONHO, 10);
		return ADV_OK;
	}
	if (item == I_MEDRONHO && t == T_ARI) {
		TAKE(g, I_MEDRONHO);
		g->flags |= F_ARI_MEDRONHO;
		sound(io, SND_BEIJO);
		say(g, io, "Ari pega na garrafa, lê o rótulo escrito à mão e solta uma gargalhada. Medronho da Ti Glória! Andaste a trabalhar. Bebe um gole directo da garrafa e passa-ta. Tu finges que bebes. Ari finge que não reparou.");
		g->score += 10;
		sound(io, SND_PONTOS);
		say(g, io, "Mais 10 pontos.");
		return ADV_OK;
	}
	if (item == I_NOTA && t == T_BANDA) {
		TAKE(g, I_NOTA);
		g->flags |= F_BANDA;
		sound(io, SND_CORRIDINHO);
		say(g, io, "O vocalista guarda a nota no bolso da camisa, pisca o olho ao acordeão e grita: este vai para os apaixonados! A banda arranca o vira. Ari endireita-se e olha para a pista.");
		award(g, io, P_BANDA, 10);
		return ADV_OK;
	}
	if (item == I_NOTA && t == T_BICAS) {
		say(g, io, "O Bicas empurra-te a nota de volta. Guarda isso para coisas mais importantes, que eu bem vejo para quem andas a olhar.");
		return ADV_OK;
	}
	if (item == I_MOEDA && (t == T_BICAS || t == T_ODETE)) {
		say(g, io, "Põe antes essa moeda na jukebox, que é mais útil. Número sete.");
		return ADV_OK;
	}
	if (item == I_DENTADURA) {
		say(g, io, "Recua um passo. Isso não é meu, e espero bem que também não seja teu.");
		return ADV_OK;
	}
	if (item == I_MEDRONHO) {
		say(g, io, "Isso é medronho da Ti Glória? Guarda-o para alguém especial. Toda a gente sabe para quem.");
		return ADV_OK;
	}
	if (item == I_COLONIA) {
		say(g, io, "Isso é para usares tu, e não para ofereceres. Olha que se nota.");
		return ADV_OK;
	}
	say(g, io, "Não, obrigado. Fica com isso.");
	return ADV_OK;
}

static int attempt(adv_state_t *g, const adv_io_t *io, int a)
{
	switch (a) {
	case A_DESEJO:
		if (HAS(g, I_MOEDA))
			return use(g, io, I_MOEDA, O_THING + T_FONTE);
		say(g, io, "Sem moeda, o desejo fica a crédito. A fonte não faz fiado.");
		return ADV_OK;
	case A_BEBIDA:
		return talk(g, io, TP_BICAS_BEBIDA);
	case A_ESPELHO:
		look_thing(g, io, T_ESPELHO);
		return ADV_OK;
	case A_AUTOCLISMO:
		say(g, io, "O autoclismo ruge como um leão e molha-te os sapatos. Ninguém sai daqui com dignidade.");
		return ADV_OK;
	case A_SINO:
		if (FL(g, F_SINO)) {
			say(g, io, "Já tocaste. Mais uma vez e a aldeia pensa que é incêndio.");
		} else if (!FL(g, F_SINO_PEDIDO)) {
			say(g, io, "O Prior dá um salto. Ainda não! O sino toca quando eu disser, e quem manda aqui sou eu. Mais ou menos.");
		} else {
			g->flags |= F_SINO;
			GIVE(g, I_NOTA);
			sound(io, SND_SINO);
			say(g, io, "Puxas a corda com toda a força. O sino toca onze vezes e lá fora a aldeia inteira grita de alegria. O Prior abraça-te, dá-te uma nota de cinco euros e diz: vai em paz, e não peques muito. Ou peca, mas com moderação.");
			award(g, io, P_SINO, 10);
		}
		return ADV_OK;
	case A_ESMOLAS:
		return lose(g, io, "Metes os dedos na ranhura. Ficam presos. O Prior olha para ti, olha para o céu, e chama a GNR. "
		                   "Passas a noite da festa no posto, a explicar a um cabo de bigode que só querias dançar com Ari. "
		                   "Ele não acredita. Ninguém acredita.");
	case A_MERGULHAR:
		sound(io, SND_AGUA);
		return lose(g, io, "Despes-te, que ninguém está a ver (a Ti Glória está), e mergulhas. A água está tão fria que o teu "
		                   "coração pára de pura indignação. Acordas no hospital de Bragança dois dias depois, com uma enfermeira "
		                   "a perguntar se és {o|a|e} da ribeira. És. A festa acabou.");
	case A_PROVAR:
		say(g, io, "A Ti Glória dá-te com a colher de pau na mão. Quieto, que isso ainda não está pronto! Queres ficar ceg{o|a|e} antes de ver Ari a dançar?");
		return ADV_OK;
	case A_DANCAR:
		return dance(g, io);
	case A_FARTURA:
		say(g, io, "Uma fartura custa dois euros, e o teu dinheiro tem destinos mais nobres esta noite.");
		return ADV_OK;
	case A_BEBER:
		return drink(g, io);
	}
	return ADV_OK;
}

int adv_act(adv_state_t *g, adv_verb_t v, int a, int b, const adv_io_t *io)
{
	g->moves++;
	switch (v) {
	case V_OLHAR:
	case V_MOCHILA:
		if (a == O_VOLTA)
			adv_look(g, io);
		else if (a >= O_ITEM && a < O_TOPIC)
			look_item(g, io, a - O_ITEM);
		else if (a >= O_THING && a < O_ITEM)
			look_thing(g, io, a - O_THING);
		return ADV_OK;
	case V_FALAR:
		if (b >= O_TOPIC && b < O_ACTION)
			return talk(g, io, b - O_TOPIC);
		return ADV_OK;
	case V_APANHAR:
		if (a >= O_THING && a < O_ITEM)
			return take(g, io, a - O_THING);
		return ADV_OK;
	case V_USAR:
		if (a >= O_ITEM && a < O_TOPIC)
			return use(g, io, a - O_ITEM, b);
		return ADV_OK;
	case V_DAR:
		if (a >= O_ITEM && a < O_TOPIC)
			return give(g, io, a - O_ITEM, b);
		return ADV_OK;
	case V_IR:
		if (a >= 0 && a < R_COUNT) {
			g->room = (uint8_t)a;
			sound(io, a == R_CAFE || a == R_WC || a == R_MERCEARIA || a == R_IGREJA ? SND_PORTA : SND_PASSOS);
			adv_look(g, io);
			return ADV_MUDOU_SALA;
		}
		return ADV_OK;
	case V_TENTAR:
		if (a >= O_ACTION)
			return attempt(g, io, a - O_ACTION);
		return ADV_OK;
	default:
		return ADV_OK;
	}
}
