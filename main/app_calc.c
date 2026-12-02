/*
 * Calculadora científica falada (calc.c).
 *
 * Escreve-se a conta numa linha e Enter dá o resultado ("igual a 14").
 * Os símbolos dizem-se em linguagem de contas: mais, menos, vezes, a dividir
 * por, elevado a, factorial, por cento. Um resultado fica como "ans": uma
 * conta nova que comece por + * / ^ continua a partir dele.
 *
 *   Enter            calcular
 *   seta para cima   ler a conta em palavras (Fn+;)
 *   seta para baixo  soletrar a conta (Fn+.)
 *   Ctrl+F           lista das funções (seno, raiz, logaritmo...)
 *   Ctrl+H           histórico (Enter põe esse resultado na conta)
 *   Ctrl+G           graus ou radianos
 *   Ctrl+Backspace   apagar a conta toda
 *   Ctrl+T           bloco numérico: à direita, à esquerda ou desligado
 *   ` (acento grave) sair
 *
 * Bloco numérico (por omissão, à direita, alinhado como num teclado
 * numérico, com as operações ao lado): ver "bloco numérico" mais abaixo.
 * Com o bloco ligado, as outras letras são funções numa tecla (r raiz,
 * c cosseno...), e Shift+letra escreve a letra.
 * As outras teclas são as do editor (setas, Backspace, Ctrl+R...).
 */
#include "apps.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "calc.h"
#include "editor.h"
#include "nvs.h"
#include "settings.h"
#include "textbuf.h"
#include "tts.h"
#include "ui.h"

#define HIST 20

enum { PAD_OFF, PAD_RIGHT, PAD_LEFT };

typedef struct {
	calc_t c;
	int pad;
	char hist[HIST][96];
	double hval[HIST];
	int nhist;
	char prompt[112];
} calcapp_t;

static calcapp_t *s;

static void save_mode(void)
{
	nvs_handle_t h;
	if (nvs_open("calc", NVS_READWRITE, &h) == ESP_OK) {
		nvs_set_u8(h, "teclado", (uint8_t)s->pad);
		nvs_set_u8(h, "graus", s->c.degrees);
		nvs_commit(h);
		nvs_close(h);
	}
}

static void load_mode(void)
{
	nvs_handle_t h;
	uint8_t g = 1, p = PAD_RIGHT;
	if (nvs_open("calc", NVS_READONLY, &h) == ESP_OK) {
		nvs_get_u8(h, "graus", &g);
		nvs_get_u8(h, "teclado", &p);
		nvs_close(h);
	}
	s->c.degrees = g != 0;
	s->pad = p <= PAD_LEFT ? p : PAD_RIGHT;
}

/* ---------------- listas ---------------- */

static const struct {
	const char *name, *text;
} FUNCS[] = {
	{ "Raiz quadrada", "raiz(" }, { "Potência, elevado a", "^" }, { "Ao quadrado", "^2" },
	{ "Seno", "sen(" }, { "Cosseno", "cos(" }, { "Tangente", "tg(" },
	{ "Arco seno", "asen(" }, { "Arco cosseno", "acos(" }, { "Arco tangente", "atg(" },
	{ "Logaritmo de base 10", "log(" }, { "Logaritmo natural", "ln(" }, { "Exponencial", "exp(" },
	{ "Factorial", "!" }, { "Percentagem", "%" }, { "Raiz cúbica", "cbrt(" },
	{ "Valor absoluto", "abs(" }, { "Pi", "pi" }, { "Número é", "e" }, { "Resultado anterior", "ans" },
	{ "Abre parêntese", "(" }, { "Fecha parêntese", ")" },
};
#define N_FUNCS ((int)(sizeof(FUNCS) / sizeof(FUNCS[0])))

static void func_label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	snprintf(b, cap, "%s", FUNCS[i].name);
}

static void hist_label(const ui_list_t *l, int i, char *b, size_t cap)
{
	(void)l;
	snprintf(b, cap, "%s", s->hist[i]);
}

/* ---------------- bloco numérico ----------------
 *
 * O teclado do Cardputer é uma grelha: as colunas estão alinhadas. O bloco
 * à direita usa as colunas do 7, 8 e 9 (como num teclado numérico), e as
 * operações ficam na coluna ao lado, sem Shift:
 *
 *      7 8 9 0 -        7 8 9 0 menos
 *      u i o p [        4 5 6 vezes abre
 *      h j k l ;        1 2 3 mais dividir
 *      b n m , .        0 0 vírgula
 *
 * O bloco à esquerda é o espelho, nas colunas do e, r, t:
 *
 *      q w e r t        dividir vezes 7 8 9
 *      a s d f g        mais 4 5 6 menos
 *      z x c v b        1 2 3 0 vírgula
 *
 * Nos dois: igual calcula, apóstrofo é elevado a, [ e ] parênteses. As
 * letras que sobram são funções; Shift com uma letra escreve a letra.
 */

typedef struct {
	char key;
	const char *text; /* "=" calcula */
	const char *name; /* NULL: algarismo (diz-se o próprio) */
} padkey_t;

#define PAD_COMMON \
	{ '=', "=", "igual" }, { '\'', "^", "elevado a" }, { '[', "(", "abre parêntese" }, \
	{ ']', ")", "fecha parêntese" }

static const padkey_t PAD_R[] = {
	{ 'u', "4", NULL }, { 'i', "5", NULL }, { 'o', "6", NULL },
	{ 'h', "1", NULL }, { 'j', "2", NULL }, { 'k', "3", NULL },
	{ 'b', "0", NULL }, { 'n', "0", NULL }, { 'm', ",", "vírgula" },
	{ 'p', "*", "vezes" }, { 'l', "+", "mais" }, { ';', "/", "a dividir por" },
	PAD_COMMON,
	{ 'r', "raiz(", "raiz quadrada de" }, { 's', "sen(", "seno de" }, { 'c', "cos(", "cosseno de" },
	{ 't', "tg(", "tangente de" }, { 'g', "log(", "logaritmo de" }, { 'd', "ln(", "logaritmo natural de" },
	{ 'q', "pi", "pi" }, { 'a', "ans", "resultado anterior" }, { 'f', "!", "factorial" },
	{ 'e', "e", "número é" }, { 'w', "^2", "ao quadrado" }, { 'x', "%", "por cento" },
	{ 0, NULL, NULL }
};

static const padkey_t PAD_L[] = {
	{ 'e', "7", NULL }, { 'r', "8", NULL }, { 't', "9", NULL },
	{ 's', "4", NULL }, { 'd', "5", NULL }, { 'f', "6", NULL },
	{ 'z', "1", NULL }, { 'x', "2", NULL }, { 'c', "3", NULL },
	{ 'v', "0", NULL }, { 'b', ",", "vírgula" },
	{ 'q', "/", "a dividir por" }, { 'w', "*", "vezes" }, { 'a', "+", "mais" }, { 'g', "-", "menos" },
	PAD_COMMON,
	{ 'o', "raiz(", "raiz quadrada de" }, { 'i', "sen(", "seno de" }, { 'k', "cos(", "cosseno de" },
	{ 'j', "tg(", "tangente de" }, { 'l', "log(", "logaritmo de" }, { 'n', "ln(", "logaritmo natural de" },
	{ 'p', "pi", "pi" }, { 'm', "ans", "resultado anterior" }, { 'h', "^2", "ao quadrado" },
	{ 'u', "e", "número é" }, { 'y', "%", "por cento" },
	{ 0, NULL, NULL }
};

static const padkey_t *pad_find(int pad, int key)
{
	const padkey_t *t = pad == PAD_RIGHT ? PAD_R : pad == PAD_LEFT ? PAD_L : NULL;
	for (; t && t->key; t++)
		if (t->key == key)
			return t;
	return NULL;
}

static void say_pad(void)
{
	if (s->pad == PAD_OFF) {
		tts_say("Bloco numérico desligado: as letras escrevem letras.", true);
		return;
	}
	char b[900];
	size_t n = (size_t)snprintf(b, sizeof(b), "%s",
		s->pad == PAD_RIGHT
			? "Bloco numérico à direita, alinhado com o 7, 8 e 9 da fila dos números. "
			  "u, i, o: 4, 5, 6. h, j, k: 1, 2, 3. b e n: zero. m: vírgula. "
			  "Ao lado: p, vezes; l, mais; ponto e vírgula, dividir; a tecla menos, menos."
			: "Bloco numérico à esquerda. e, r, t: 7, 8, 9. s, d, f: 4, 5, 6. z, x, c: 1, 2, 3. v: zero. "
			  "b: vírgula. Q, dividir; w, vezes; a, mais; g, menos.");
	n += (size_t)snprintf(b + n, sizeof(b) - n,
		" Igual: calcular. Apóstrofo: elevado a. Parênteses rectos: parênteses. Funções:");
	const padkey_t *t = s->pad == PAD_RIGHT ? PAD_R : PAD_L;
	for (; t->key && n < sizeof(b) - 40; t++)
		if (t->name && t->key >= 'a' && t->key <= 'z' && !strchr("+-*/,", t->text[0]))
			n += (size_t)snprintf(b + n, sizeof(b) - n, " %c, %s;", t->key, t->name);
	snprintf(b + n, sizeof(b) - n, " Shift e uma letra escreve a letra.");
	tts_say(b, true);
}

/* ---------------- teclas ---------------- */

/* Operações na barra de espaços: cada toque troca a operação acabada de pôr
 * pela seguinte (como os acentos com Alt). A barra de espaços é a tecla mais
 * fácil de encontrar no teclado. */
static const struct {
	const char *text, *name;
} CYCLE[] = {
	{ "+", "mais" }, { "-", "menos" }, { "*", "vezes" }, { "/", "a dividir por" },
	{ "^", "elevado a" }, { "(", "abre parêntese" }, { ")", "fecha parêntese" },
};
#define N_CYCLE ((int)(sizeof(CYCLE) / sizeof(CYCLE[0])))
static int s_cyc = -1; /* a última operação posta pelo espaço, se a tecla anterior foi espaço */

static int on_key(textbuf_t *t, const key_event_t *k, void *ctx)
{
	(void)ctx;
	bool ctrl = k->mods & MOD_CTRL, alt = k->mods & MOD_ALT;
	if (k->base == ' ' && !(k->mods & (MOD_CTRL | MOD_ALT | MOD_OPT | MOD_FN))) {
		bool back = k->mods & MOD_SHIFT;
		if (s_cyc >= 0) {
			char o[8];
			tb_backspace(t, o);
			s_cyc = (s_cyc + (back ? N_CYCLE - 1 : 1)) % N_CYCLE;
		} else {
			s_cyc = back ? N_CYCLE - 1 : 0;
		}
		tb_insert(t, CYCLE[s_cyc].text, 1);
		tts_say(CYCLE[s_cyc].name, true);
		return 1;
	}
	if (k->code != KEY_MODS)
		s_cyc = -1; /* outra tecla: o próximo espaço começa no mais */
	char b[400];
	if (ctrl && k->base == 'f') {
		ui_list_t l = { .title = "Funções", .count = N_FUNCS, .label = func_label, .say_title = true,
		                .help = "Setas para cima e para baixo: escolher. Enter: pôr na conta. Acento grave: voltar." };
		int sel = ui_list_run(&l, 0);
		ui_set_title("Calculadora");
		ui_clear();
		if (sel >= 0) {
			tb_insert(t, FUNCS[sel].text, strlen(FUNCS[sel].text));
			tts_sayf(true, "%s.", FUNCS[sel].name);
		} else {
			tts_say("Conta.", true);
		}
		return 1;
	}
	if (ctrl && k->base == 'h') {
		if (s->nhist == 0) {
			tts_say("O histórico está vazio.", true);
			return 1;
		}
		ui_list_t l = { .title = "Histórico", .count = s->nhist, .label = hist_label, .say_title = true,
		                .help = "Setas: contas anteriores, a mais recente primeiro. Enter: pôr esse resultado na conta." };
		int sel = ui_list_run(&l, 0);
		ui_set_title("Calculadora");
		ui_clear();
		if (sel >= 0) {
			char v[48];
			calc_format(s->hval[sel], v, sizeof(v));
			if (!strchr(v, 'E')) {
				tb_insert(t, v, strlen(v));
				calc_speak_number(s->hval[sel], b, sizeof(b));
				tts_sayf(true, "%s.", b);
			} else {
				tb_insert(t, "ans", 3);
				tts_say("Os números muito grandes entram como resultado anterior.", true);
				s->c.ans = s->hval[sel];
			}
		}
		return 1;
	}
	if (ctrl && k->base == 'g') {
		s->c.degrees = !s->c.degrees;
		save_mode();
		tts_say(s->c.degrees ? "Graus." : "Radianos.", true);
		return 1;
	}
	if (ctrl && k->code == KEY_BACKSPACE) {
		tb_set(t, "", 0);
		tts_say("Conta apagada.", true);
		return 1;
	}
	if (ctrl && k->base == 't') {
		s->pad = (s->pad + 1) % 3;
		save_mode();
		say_pad();
		return 1;
	}
	if (ctrl || alt)
		return 0;
	if (s->pad != PAD_OFF && !(k->mods & MOD_FN)) {
		bool letter = k->base >= 'a' && k->base <= 'z';
		if (letter && (k->mods & MOD_SHIFT)) {
			/* Shift+letra: a própria letra (para escrever nomes de funções) */
			char ch = (char)k->base;
			tb_insert(t, &ch, 1);
			if (settings_echo() & 1) {
				char one[2] = { ch, 0 };
				tts_say(one, true);
			}
			return 1;
		}
		const padkey_t *pk = (k->mods & MOD_SHIFT) ? NULL : pad_find(s->pad, k->base);
		if (pk) {
			if (!strcmp(pk->text, "="))
				return 2; /* calcular, como o Enter */
			if (!tb_insert(t, pk->text, strlen(pk->text))) {
				ui_bump();
				return 1;
			}
			if (!pk->name) {
				if (settings_echo() & 1)
					tts_say(pk->text, true);
			} else if (strlen(pk->text) > 1) {
				tts_sayf(true, "%s.", pk->name); /* função: diz-se sempre */
			} else if (settings_echo() & 1) {
				tts_say(pk->name, true);
			}
			return 1;
		}
		if (letter) {
			ui_bump();
			tts_say("Tecla sem função. Shift e a letra escreve a letra.", true);
			return 1;
		}
	}
	if (k->code == KEY_UP) {
		if (!t->len) {
			tts_say("Conta vazia.", true);
		} else {
			calc_speak_expr(t->s, b, sizeof(b));
			tts_say(b, true);
		}
		return 1;
	}
	/* símbolos de conta: escrever e dizer em linguagem de contas */
	const char *name = (k->mods & MOD_FN) ? NULL : calc_symbol_name((char)k->code);
	if (name && k->code < 128) {
		char ch = (char)k->code;
		if (!tb_insert(t, &ch, 1)) {
			ui_bump();
			return 1;
		}
		if (settings_echo() & 1)
			tts_say(name, true);
		return 1;
	}
	return 0;
}

/* ---------------- aplicação ---------------- */

static const char *HELP =
	"Calculadora. Escreva os números na fila de cima e carregue em Enter para o resultado. "
	"A barra de espaços escolhe a operação: cada toque passa à seguinte, mais, menos, vezes, a dividir, "
	"elevado, abre e fecha parêntese; Shift e espaço volta à anterior. "
	"Também pode usar as teclas: mais, menos, asterisco para vezes, barra para dividir, "
	"circunflexo para elevar, ponto de exclamação para factorial, por cento. Vírgula ou ponto para as décimas. "
	"Pode escrever as funções, como sen, cos, tg, raiz, log, ln, e as constantes pi e e, ou escolhê-las com "
	"Control F. Seta para cima: ler a conta. Control H: histórico. Control G: graus ou radianos. "
	"Control e apagar: apagar a conta. Control T: bloco numérico à direita, à esquerda ou desligado; "
	"com o bloco ligado, as operações ficam ao lado dos algarismos, a tecla igual calcula, as outras letras são "
	"funções numa tecla e Shift com uma letra escreve a letra. Control T diz onde está cada tecla. "
	"Uma conta que comece por mais, vezes ou dividir continua o último resultado. Acento grave: sair.";

static void push_hist(const char *expr, double v)
{
	char r[48];
	calc_format(v, r, sizeof(r));
	memmove(s->hist[1], s->hist[0], sizeof(s->hist[0]) * (HIST - 1));
	memmove(&s->hval[1], &s->hval[0], sizeof(double) * (HIST - 1));
	snprintf(s->hist[0], sizeof(s->hist[0]), "%.40s = %.40s", expr, r);
	s->hval[0] = v;
	if (s->nhist < HIST)
		s->nhist++;
}

void app_calc(void)
{
	s = calloc(1, sizeof(calcapp_t));
	textbuf_t t;
	if (!s || !tb_init(&t, 256)) {
		free(s);
		s = NULL;
		tts_say("Memória insuficiente.", true);
		return;
	}
	load_mode();
	snprintf(s->prompt, sizeof(s->prompt), "Calculadora, %s", s->c.degrees ? "graus" : "radianos");
	tts_sayf(true, "Calculadora, em %s, com o bloco numérico %s. Números na fila de cima, espaço para a operação, "
	               "Enter para o resultado. Tab: ajuda.",
	         s->c.degrees ? "graus" : "radianos",
	         s->pad == PAD_RIGHT ? "à direita" : s->pad == PAD_LEFT ? "à esquerda" : "desligado");
	editor_cfg_t cfg = {
		.title = "Calculadora", .prompt = s->prompt, .help = HELP, .multiline = false,
		.on_key = on_key, .quiet = true,
	};
	for (;;) {
		ed_result_t r = editor_run(&cfg, &t);
		if (r != ED_ACCEPT)
			break;
		double v;
		int pos = 0;
		int e = calc_eval(&s->c, t.s, &v, &pos);
		char b[300];
		if (e == CALC_OK) {
			calc_speak_number(v, b, sizeof(b));
			tts_sayf(true, "Igual a %s.", b);
			char f[48];
			calc_format(v, f, sizeof(f));
			snprintf(s->prompt, sizeof(s->prompt), "%.40s = %.48s", t.s, f);
			push_hist(t.s, v);
			s->c.ans = v;
			tb_set(&t, "", 0);
		} else {
			if (e == CALC_SYNTAX || e == CALC_UNKNOWN) {
				/* cursor no sítio do erro */
				t.cur = (size_t)pos <= t.len ? (size_t)pos : t.len;
				tts_sayf(true, "%s O cursor está no sítio do erro, depois de %d caracteres.", calc_error_text(e), pos);
			} else {
				tts_say(calc_error_text(e), true);
			}
			snprintf(s->prompt, sizeof(s->prompt), "%s", calc_error_text(e));
		}
	}
	tb_free(&t);
	free(s);
	s = NULL;
}
