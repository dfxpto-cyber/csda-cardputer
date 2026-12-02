/* Calculadora científica (calc.h): análise descendente recursiva. */
#include "calc.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct {
	const char *s, *p;
	const calc_t *c;
	int err;
	const char *errp;
	int depth;
} parser_t;

static void fail(parser_t *ps, int e)
{
	if (!ps->err) {
		ps->err = e;
		ps->errp = ps->p;
	}
}

static void skip(parser_t *ps)
{
	while (*ps->p == ' ' || *ps->p == '\t')
		ps->p++;
}

/* "π" em UTF-8 */
static bool is_pi(const char *p)
{
	return (unsigned char)p[0] == 0xCF && (unsigned char)p[1] == 0x80;
}
/* "×" e "÷" */
static bool is_times(const char *p) { return (unsigned char)p[0] == 0xC3 && (unsigned char)p[1] == 0x97; }
static bool is_div(const char *p) { return (unsigned char)p[0] == 0xC3 && (unsigned char)p[1] == 0xB7; }
static bool is_sq(const char *p) { return (unsigned char)p[0] == 0xC2 && (unsigned char)p[1] == 0xB2; }

static double expr(parser_t *ps);
static double power(parser_t *ps);

/* começa um primário? (para a multiplicação implícita) */
static bool starts_primary(parser_t *ps)
{
	skip(ps);
	char ch = *ps->p;
	return isdigit((unsigned char)ch) || ch == '(' || isalpha((unsigned char)ch) || is_pi(ps->p) ||
	       ((ch == '.' || ch == ',') && isdigit((unsigned char)ps->p[1]));
}

static double number(parser_t *ps)
{
	char buf[64];
	int n = 0;
	bool dot = false;
	while (n < 60) {
		char ch = *ps->p;
		if (isdigit((unsigned char)ch)) {
			buf[n++] = ch;
		} else if ((ch == '.' || ch == ',') && !dot && isdigit((unsigned char)ps->p[1])) {
			buf[n++] = '.';
			dot = true;
		} else if ((ch == '.' || ch == ',') && !dot && n > 0) {
			buf[n++] = '.'; /* "3." */
			dot = true;
		} else {
			break;
		}
		ps->p++;
	}
	buf[n] = 0;
	return strtod(buf, NULL);
}

static double to_rad(parser_t *ps, double x)
{
	return ps->c->degrees ? x * M_PI / 180.0 : x;
}

static double from_rad(parser_t *ps, double x)
{
	return ps->c->degrees ? x * 180.0 / M_PI : x;
}

/* senos de ângulos certos em graus dão 0 exacto, não 1e-16 */
static double clean(double x)
{
	return fabs(x) < 1e-12 ? 0.0 : x;
}

typedef enum {
	F_SIN, F_COS, F_TAN, F_ASIN, F_ACOS, F_ATAN, F_SQRT, F_CBRT, F_LN, F_LOG, F_LOG2, F_EXP, F_ABS,
	F_INT, F_ROUND, F_SINH, F_COSH, F_TANH,
} func_t;

static const struct {
	const char *name;
	func_t f;
} FUNCS[] = {
	{ "sen", F_SIN }, { "sin", F_SIN }, { "cos", F_COS }, { "tg", F_TAN }, { "tan", F_TAN },
	{ "asen", F_ASIN }, { "arcsen", F_ASIN }, { "asin", F_ASIN }, { "arcsin", F_ASIN },
	{ "acos", F_ACOS }, { "arccos", F_ACOS }, { "atg", F_ATAN }, { "arctg", F_ATAN },
	{ "atan", F_ATAN }, { "arctan", F_ATAN }, { "raiz", F_SQRT }, { "sqrt", F_SQRT },
	{ "cbrt", F_CBRT }, { "raizc", F_CBRT }, { "ln", F_LN }, { "log", F_LOG }, { "log2", F_LOG2 },
	{ "exp", F_EXP }, { "abs", F_ABS }, { "int", F_INT }, { "arred", F_ROUND },
	{ "senh", F_SINH }, { "sinh", F_SINH }, { "cosh", F_COSH }, { "tgh", F_TANH }, { "tanh", F_TANH },
};

static double apply(parser_t *ps, func_t f, double x)
{
	switch (f) {
	case F_SIN: return clean(sin(to_rad(ps, x)));
	case F_COS: return clean(cos(to_rad(ps, x)));
	case F_TAN: {
		double c = cos(to_rad(ps, x));
		if (fabs(c) < 1e-15) { fail(ps, CALC_DOMAIN); return 0; }
		return clean(tan(to_rad(ps, x)));
	}
	case F_ASIN: if (x < -1 || x > 1) { fail(ps, CALC_DOMAIN); return 0; } return from_rad(ps, asin(x));
	case F_ACOS: if (x < -1 || x > 1) { fail(ps, CALC_DOMAIN); return 0; } return from_rad(ps, acos(x));
	case F_ATAN: return from_rad(ps, atan(x));
	case F_SQRT: if (x < 0) { fail(ps, CALC_DOMAIN); return 0; } return sqrt(x);
	case F_CBRT: return cbrt(x);
	case F_LN: if (x <= 0) { fail(ps, CALC_DOMAIN); return 0; } return log(x);
	case F_LOG: if (x <= 0) { fail(ps, CALC_DOMAIN); return 0; } return log10(x);
	case F_LOG2: if (x <= 0) { fail(ps, CALC_DOMAIN); return 0; } return log2(x);
	case F_EXP: return exp(x);
	case F_ABS: return fabs(x);
	case F_INT: return trunc(x);
	case F_ROUND: return round(x);
	case F_SINH: return sinh(x);
	case F_COSH: return cosh(x);
	case F_TANH: return tanh(x);
	}
	return 0;
}

static double primary(parser_t *ps)
{
	skip(ps);
	if (++ps->depth > 60) {
		fail(ps, CALC_SYNTAX);
		return 0;
	}
	double v = 0;
	char ch = *ps->p;
	if (isdigit((unsigned char)ch) || ((ch == '.' || ch == ',') && isdigit((unsigned char)ps->p[1]))) {
		v = number(ps);
	} else if (ch == '(') {
		ps->p++;
		v = expr(ps);
		skip(ps);
		if (*ps->p == ')')
			ps->p++;
		else if (*ps->p == 0)
			fail(ps, CALC_PAREN);
		else
			fail(ps, CALC_SYNTAX);
	} else if (is_pi(ps->p)) {
		ps->p += 2;
		v = M_PI;
	} else if (isalpha((unsigned char)ch)) {
		const char *st = ps->p;
		while (isalnum((unsigned char)*ps->p))
			ps->p++;
		size_t n = (size_t)(ps->p - st);
		char name[16];
		if (n >= sizeof(name)) {
			ps->p = st;
			fail(ps, CALC_UNKNOWN);
			return 0;
		}
		for (size_t i = 0; i < n; i++)
			name[i] = (char)tolower((unsigned char)st[i]);
		name[n] = 0;
		if (!strcmp(name, "pi")) {
			v = M_PI;
		} else if (!strcmp(name, "e")) {
			v = M_E;
		} else if (!strcmp(name, "ans") || !strcmp(name, "res")) {
			v = ps->c->ans;
		} else {
			bool found = false;
			for (size_t i = 0; i < sizeof(FUNCS) / sizeof(FUNCS[0]); i++) {
				if (!strcmp(name, FUNCS[i].name)) {
					/* o argumento: o que vem a seguir, até à potência (sen 30^2 = sen(900)) */
					double x = power(ps);
					v = apply(ps, FUNCS[i].f, x);
					found = true;
					break;
				}
			}
			if (!found) {
				ps->p = st;
				fail(ps, CALC_UNKNOWN);
			}
		}
	} else {
		fail(ps, CALC_SYNTAX);
	}
	ps->depth--;
	return v;
}

static double postfix(parser_t *ps)
{
	double v = primary(ps);
	for (;;) {
		skip(ps);
		if (*ps->p == '!') {
			ps->p++;
			if (v < 0 || v != floor(v) || v > 170) {
				fail(ps, CALC_DOMAIN);
				return 0;
			}
			double f = 1;
			for (int i = 2; i <= (int)v; i++) f *= i;
			v = f;
		} else if (*ps->p == '%') {
			ps->p++;
			v /= 100.0;
		} else if (is_sq(ps->p)) {
			ps->p += 2;
			v *= v;
		} else {
			break;
		}
	}
	return v;
}

static double power(parser_t *ps)
{
	/* -2^2 = -4 (o menos fica de fora da potência) */
	skip(ps);
	if (*ps->p == '-' || *ps->p == '+') {
		bool neg = *ps->p == '-';
		ps->p++;
		double v = power(ps);
		return neg ? -v : v;
	}
	double b = postfix(ps);
	skip(ps);
	if (*ps->p == '^' || (ps->p[0] == '*' && ps->p[1] == '*')) {
		ps->p += *ps->p == '^' ? 1 : 2;
		double e = power(ps); /* à direita: 2^3^2 = 2^9 */
		if (b == 0 && e < 0) {
			fail(ps, CALC_DIV0);
			return 0;
		}
		if (b < 0 && e != floor(e)) {
			fail(ps, CALC_DOMAIN);
			return 0;
		}
		return pow(b, e);
	}
	return b;
}

static double term(parser_t *ps)
{
	double v = power(ps);
	for (;;) {
		skip(ps);
		const char *p = ps->p;
		if ((*p == '*' && p[1] != '*') || is_times(p)) {
			ps->p += *p == '*' ? 1 : 2;
			v *= power(ps);
		} else if (*p == '/' || *p == ':' || is_div(p)) {
			ps->p += is_div(p) ? 2 : 1;
			double d = power(ps);
			if (d == 0) {
				fail(ps, CALC_DIV0);
				return 0;
			}
			v /= d;
		} else if (starts_primary(ps)) {
			v *= power(ps); /* 2pi, 3(4+1), 2 raiz 9 */
		} else {
			break;
		}
		if (ps->err)
			break;
	}
	return v;
}

static double expr(parser_t *ps)
{
	double v = term(ps);
	for (;;) {
		skip(ps);
		if (*ps->p == '+') {
			ps->p++;
			v += term(ps);
		} else if (*ps->p == '-') {
			ps->p++;
			v -= term(ps);
		} else {
			break;
		}
		if (ps->err)
			break;
	}
	return v;
}

int calc_eval(const calc_t *c, const char *s, double *out, int *pos)
{
	char buf[300];
	const char *p = s;
	while (*p == ' ') p++;
	if (!*p)
		return CALC_EMPTY;
	/* começa por uma operação: continua o resultado anterior */
	if (*p == '+' || *p == '*' || *p == '/' || *p == '^' || *p == ':' || is_times(p) || is_div(p)) {
		snprintf(buf, sizeof(buf), "ans%s", p);
		p = buf;
	}
	parser_t ps = { .s = p, .p = p, .c = c };
	double v = expr(&ps);
	skip(&ps);
	if (!ps.err && *ps.p) {
		fail(&ps, CALC_SYNTAX);
	}
	if (!ps.err && (isnan(v) || isinf(v)))
		ps.err = CALC_OVERFLOW;
	if (ps.err) {
		if (pos) {
			int k = (int)(ps.errp - ps.s);
			if (p == buf) k -= 3; /* o "ans" acrescentado */
			*pos = k < 0 ? 0 : k;
		}
		return ps.err;
	}
	*out = v == 0 ? 0 : v; /* sem "menos zero" */
	return CALC_OK;
}

const char *calc_error_text(int err)
{
	switch (err) {
	case CALC_EMPTY: return "Escreva uma conta.";
	case CALC_SYNTAX: return "Erro na conta.";
	case CALC_PAREN: return "Falta fechar um parêntese.";
	case CALC_DIV0: return "Divisão por zero.";
	case CALC_DOMAIN: return "Fora do domínio da função.";
	case CALC_OVERFLOW: return "O resultado é grande demais.";
	case CALC_UNKNOWN: return "Nome desconhecido.";
	default: return "";
	}
}

/* ---------------- resultados ---------------- */

/* %.10g com vírgula decimal e sem zeros a mais. */
void calc_format(double v, char *out, size_t cap)
{
	char b[48];
	if (v != 0 && (fabs(v) >= 1e12 || fabs(v) < 1e-9))
		snprintf(b, sizeof(b), "%.9E", v);
	else
		snprintf(b, sizeof(b), "%.10g", v);
	/* tirar zeros no fim da mantissa */
	char *e = strchr(b, 'E');
	char exp[16] = "";
	if (e) {
		snprintf(exp, sizeof(exp), "%s", e);
		*e = 0;
	}
	if (strchr(b, '.')) {
		size_t n = strlen(b);
		while (n > 0 && b[n - 1] == '0') b[--n] = 0;
		if (n > 0 && b[n - 1] == '.') b[--n] = 0;
	}
	for (char *q = b; *q; q++)
		if (*q == '.') *q = ',';
	if (exp[0]) {
		/* E+020 -> E+20 */
		int x = atoi(exp + 1);
		snprintf(out, cap, "%sE%+d", b, x);
	} else {
		snprintf(out, cap, "%s", b);
	}
}

void calc_speak_number(double v, char *out, size_t cap)
{
	char f[48];
	calc_format(v, f, sizeof(f));
	size_t n = 0;
	out[0] = 0;
	const char *p = f;
	if (*p == '-') {
		n += (size_t)snprintf(out + n, cap - n, "menos ");
		p++;
	}
	/* parte inteira como número, decimais algarismo a algarismo */
	while (*p && *p != ',' && *p != 'E' && n + 1 < cap)
		out[n++] = *p++;
	out[n] = 0;
	if (*p == ',') {
		p++;
		n += (size_t)snprintf(out + n, cap - n, " vírgula");
		while (*p && *p != 'E' && n + 3 < cap) {
			out[n++] = ' ';
			out[n++] = *p++;
		}
		out[n] = 0;
	}
	if (*p == 'E') {
		int x = atoi(p + 1);
		snprintf(out + n, cap - n, " vezes 10 elevado a %s%d", x < 0 ? "menos " : "", x < 0 ? -x : x);
	}
}

const char *calc_symbol_name(char ch)
{
	switch (ch) {
	case '+': return "mais";
	case '-': return "menos";
	case '*': return "vezes";
	case '/': return "a dividir por";
	case ':': return "a dividir por";
	case '^': return "elevado a";
	case '(': return "abre parêntese";
	case ')': return "fecha parêntese";
	case '!': return "factorial";
	case '%': return "por cento";
	case ',': return "vírgula";
	case '.': return "vírgula";
	default: return NULL;
	}
}

static const struct {
	const char *name, *spoken;
} SPOKEN[] = {
	{ "sen", "seno de" }, { "sin", "seno de" }, { "cos", "cosseno de" }, { "tg", "tangente de" },
	{ "tan", "tangente de" }, { "asen", "arco seno de" }, { "arcsen", "arco seno de" }, { "asin", "arco seno de" },
	{ "arcsin", "arco seno de" }, { "acos", "arco cosseno de" }, { "arccos", "arco cosseno de" },
	{ "atg", "arco tangente de" }, { "arctg", "arco tangente de" }, { "atan", "arco tangente de" },
	{ "arctan", "arco tangente de" }, { "raiz", "raiz quadrada de" }, { "sqrt", "raiz quadrada de" },
	{ "cbrt", "raiz cúbica de" }, { "raizc", "raiz cúbica de" }, { "ln", "logaritmo natural de" },
	{ "log", "logaritmo de" }, { "log2", "logaritmo de base 2 de" }, { "exp", "exponencial de" },
	{ "abs", "valor absoluto de" }, { "int", "parte inteira de" }, { "arred", "arredondamento de" },
	{ "senh", "seno hiperbólico de" }, { "sinh", "seno hiperbólico de" }, { "cosh", "cosseno hiperbólico de" },
	{ "tgh", "tangente hiperbólica de" }, { "tanh", "tangente hiperbólica de" },
	{ "pi", "pi" }, { "e", "número é" }, { "ans", "resultado anterior" }, { "res", "resultado anterior" },
};

static void add(char *out, size_t cap, size_t *n, const char *w)
{
	if (*n && *n + 1 < cap && out[*n - 1] != ' ')
		out[(*n)++] = ' ';
	size_t k = strlen(w);
	if (*n + k < cap) {
		memcpy(out + *n, w, k);
		*n += k;
	}
	out[*n] = 0;
}

void calc_speak_expr(const char *s, char *out, size_t cap)
{
	size_t n = 0;
	out[0] = 0;
	const char *p = s;
	while (*p) {
		if (*p == ' ') {
			p++;
		} else if (isdigit((unsigned char)*p) || ((*p == ',' || *p == '.') && isdigit((unsigned char)p[1]))) {
			char num[64];
			int k = 0;
			while ((isdigit((unsigned char)*p) || *p == ',' || *p == '.') && k < 60)
				num[k++] = *p++;
			num[k] = 0;
			for (int i = 0; i < k; i++)
				if (num[i] == '.') num[i] = ',';
			/* decimais algarismo a algarismo, como nos resultados */
			char *comma = strchr(num, ',');
			if (comma) {
				*comma = 0;
				add(out, cap, &n, num[0] ? num : "0");
				add(out, cap, &n, "vírgula");
				for (char *d = comma + 1; *d; d++) {
					char one[2] = { *d, 0 };
					add(out, cap, &n, one);
				}
			} else {
				add(out, cap, &n, num);
			}
		} else if (isalpha((unsigned char)*p)) {
			char name[16];
			int k = 0;
			while (isalnum((unsigned char)*p) && k < 15)
				name[k++] = (char)tolower((unsigned char)*p++);
			name[k] = 0;
			const char *w = name;
			for (size_t i = 0; i < sizeof(SPOKEN) / sizeof(SPOKEN[0]); i++)
				if (!strcmp(name, SPOKEN[i].name)) w = SPOKEN[i].spoken;
			add(out, cap, &n, w);
		} else if (is_pi(p)) {
			add(out, cap, &n, "pi");
			p += 2;
		} else if (is_times(p)) {
			add(out, cap, &n, "vezes");
			p += 2;
		} else if (is_div(p)) {
			add(out, cap, &n, "a dividir por");
			p += 2;
		} else if (is_sq(p)) {
			add(out, cap, &n, "ao quadrado");
			p += 2;
		} else {
			const char *w = calc_symbol_name(*p);
			char other[2] = { *p, 0 };
			add(out, cap, &n, w ? w : other);
			p++;
		}
	}
}
