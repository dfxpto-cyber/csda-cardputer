#include "editor.h"
#include "braille.h"
#include <stdio.h>
#include <string.h>
#include "display.h"
#include "settings.h"
#include "tts.h"
#include "ui.h"

/* ---------------- nomes falados ---------------- */

const char *editor_char_name(const char *ch, char *buf, size_t cap)
{
	static const struct { const char *c, *n; } N[] = {
		{ " ", "espaço" }, { ".", "ponto" }, { ",", "vírgula" }, { ";", "ponto e vírgula" },
		{ ":", "dois pontos" }, { "/", "barra" }, { "\\", "barra invertida" }, { "-", "hífen" },
		{ "_", "sublinhado" }, { "=", "igual" }, { "+", "mais" }, { "*", "asterisco" },
		{ "#", "cardinal" }, { "@", "arroba" }, { "&", "e comercial" }, { "%", "por cento" },
		{ "?", "ponto de interrogação" }, { "!", "ponto de exclamação" }, { "'", "apóstrofo" },
		{ "\"", "aspas" }, { "(", "abre parêntese" }, { ")", "fecha parêntese" },
		{ "[", "abre parêntese recto" }, { "]", "fecha parêntese recto" },
		{ "{", "abre chaveta" }, { "}", "fecha chaveta" }, { "<", "menor" }, { ">", "maior" },
		{ "~", "til" }, { "^", "circunflexo" }, { "$", "cifrão" }, { "|", "barra vertical" },
		{ "`", "acento grave" }, { "\n", "fim da linha" }, { "\t", "tabulação" },
		/* o eSpeak lê "á" e "ó" como "a" e "o": dizer sempre o acento */
		{ "á", "a agudo" }, { "é", "e agudo" }, { "í", "i agudo" }, { "ó", "o agudo" }, { "ú", "u agudo" },
		{ "à", "a grave" }, { "è", "e grave" }, { "ì", "i grave" }, { "ò", "o grave" }, { "ù", "u grave" },
		{ "â", "a circunflexo" }, { "ê", "e circunflexo" }, { "î", "i circunflexo" }, { "ô", "o circunflexo" },
		{ "ã", "a til" }, { "õ", "o til" }, { "ç", "cê cedilhado" }, { "ü", "u trema" }, { "ñ", "ene til" },
		{ "Á", "A agudo maiúsculo" }, { "É", "E agudo maiúsculo" }, { "Í", "I agudo maiúsculo" },
		{ "Ó", "O agudo maiúsculo" }, { "Ú", "U agudo maiúsculo" }, { "À", "A grave maiúsculo" },
		{ "Â", "A circunflexo maiúsculo" }, { "Ê", "E circunflexo maiúsculo" },
		{ "Ô", "O circunflexo maiúsculo" }, { "Ã", "A til maiúsculo" }, { "Õ", "O til maiúsculo" },
		{ "Ç", "Cê cedilhado maiúsculo" }, { "Ü", "U trema maiúsculo" },
	};
	if (!ch[0])
		return "fim";
	for (size_t i = 0; i < sizeof(N) / sizeof(N[0]); i++)
		if (!strcmp(N[i].c, ch))
			return N[i].n;
	if (ch[0] >= 'A' && ch[0] <= 'Z' && !ch[1])
		snprintf(buf, cap, "%c maiúsculo", ch[0]);
	else
		snprintf(buf, cap, "%s", ch);
	return buf;
}

static void say_char(const char *ch, bool interrupt)
{
	char b[32];
	tts_say(editor_char_name(ch, b, sizeof(b)), interrupt);
}

static void say_line(const textbuf_t *t)
{
	size_t a, b;
	tb_line_at(t, t->cur, &a, &b);
	if (a == b) {
		tts_say(t->len ? "linha vazia" : "texto vazio", true);
		return;
	}
	char line[400];
	size_t n = b - a < sizeof(line) - 1 ? b - a : sizeof(line) - 1;
	memcpy(line, t->s + a, n);
	line[n] = 0;
	tts_say(line, true);
}

static void say_word(const textbuf_t *t)
{
	char w[80];
	if (tb_word_at(t, w, sizeof(w)))
		tts_say(w, true);
	else {
		char c[8];
		tb_char_at(t, c);
		say_char(c, true);
	}
}

/* ---------------- ecrã ---------------- */

typedef struct {
	int top;         /* primeira linha visual mostrada */
	int text_row0;   /* linha do ecrã onde começa o texto */
} view_t;

/* Percorre as linhas visuais (quebra ao fim de `cols` caracteres ou em '\n').
 * Devolve o número da linha visual do cursor. Se draw, desenha as linhas
 * [first, first+rows). */
static int layout(const textbuf_t *t, int cols, int first, int rows, int row0, bool draw)
{
	int sc = display_get_scale(), vr = 0, cur_row = -1;
	size_t p = 0;
	char line[64 * 4 + 1];
	for (;;) {
		size_t start = p;
		int n = 0, cur_col = -1;
		size_t bytes = 0;
		while (p < t->len && t->s[p] != '\n' && n < cols) {
			if (p == t->cur) cur_col = n;
			size_t k = utf8_len((unsigned char)t->s[p]);
			if (bytes + k < sizeof(line)) {
				memcpy(line + bytes, t->s + p, k);
				bytes += k;
			}
			p += k;
			n++;
		}
		line[bytes] = 0;
		bool ends_nl = p < t->len && t->s[p] == '\n';
		bool last = p >= t->len;
		if (cur_col < 0 && t->cur == p && (ends_nl || last || n < cols))
			cur_col = n;
		if (cur_col >= 0 && cur_row < 0)
			cur_row = vr;
		if (draw && vr >= first && vr < first + rows) {
			int y = ui_row_y(row0 + vr - first);
			display_text(0, y, 240, line, COL_FG, COL_BG, sc);
			if (cur_col >= 0 && cur_row == vr) {
				/* cursor: o carácter debaixo dele, em amarelo */
				char ch[8] = " ";
				if (t->cur < t->len && t->s[t->cur] != '\n') {
					size_t k = utf8_len((unsigned char)t->s[t->cur]);
					memcpy(ch, t->s + t->cur, k);
					ch[k] = 0;
				}
				if (cur_col < cols)
					display_text(cur_col * 8 * sc, y, 8 * sc, ch, COL_HI_FG, COL_HI_BG, sc);
			}
		}
		vr++;
		if (ends_nl) {
			p++;
			continue;
		}
		if (last)
			break;
		(void)start;
	}
	if (draw)
		for (int r = vr; r < first + rows; r++)
			if (r >= first)
				display_text(0, ui_row_y(row0 + r - first), 240, "", COL_FG, COL_BG, sc);
	return cur_row < 0 ? vr - 1 : cur_row;
}

static void draw(const editor_cfg_t *cfg, const textbuf_t *t, view_t *v)
{
	int rows = ui_rows() - v->text_row0, cols = ui_cols();
	int cr = layout(t, cols, 0, 0, 0, false);
	if (cr < v->top) v->top = cr;
	if (cr >= v->top + rows) v->top = cr - rows + 1;
	if (v->text_row0)
		ui_row(0, cfg->prompt, false);
	layout(t, cols, v->top, rows, v->text_row0, true);
}

static void update_where(const editor_cfg_t *cfg, const textbuf_t *t)
{
	int l, c, n;
	tb_position(t, &l, &c, &n);
	if (cfg->multiline)
		ui_set_where("A editar. Linha %d de %d, coluna %d.", l, n, c);
	else
		ui_set_where("A editar %s, coluna %d.", cfg->prompt, c);
}

/* ---------------- ler continuamente ---------------- */

/* Lê linha a linha a partir do cursor; o cursor acompanha. Pára com uma tecla. */
static ed_result_t read_on(const editor_cfg_t *cfg, textbuf_t *t, view_t *v)
{
	tb_line_start(t);
	for (;;) {
		draw(cfg, t, v);
		update_where(cfg, t);
		say_line(t);
		while (!tts_idle()) {
			key_event_t k;
			if (ui_get_key(&k, pdMS_TO_TICKS(30))) {
				tts_stop();
				if ((k.mods & MOD_OPT) && k.base == '`')
					return ED_HOME;
				return ED_ACCEPT; /* parou: continua a editar aqui */
			}
		}
		if (!tb_down(t)) {
			tb_line_end(t);
			tts_say("Fim do texto.", false);
			return ED_ACCEPT;
		}
		tb_line_start(t);
	}
}

/* ---------------- escrita braille ---------------- */

/* Ligada com Control B; fica ligada nos outros editores até se desligar. */
static bool s_braille;
static braille_t s_br;

static const char *BRAILLE_ON =
	"Escrita braille ligada. Pontos 1, 2 e 3 nas teclas menos, parêntese recto esquerdo e ponto e vírgula; "
	"pontos 4, 5 e 6 nas teclas igual, parêntese recto direito e apóstrofo. Carregue nos pontos um de cada vez, "
	"e no espaço para aceitar a célula. Espaço sem pontos: espaço. Apagar: apaga a célula, ou o último carácter. "
	"Barra invertida: tabulação. Enter: nova linha. Control B volta ao teclado normal.";

/* Espaço na escrita braille: aceita a célula. Devolve true se o texto mudou. */
static bool braille_accept(textbuf_t *t)
{
	char out[8], w[80];
	if (!s_br.dots) {
		braille_space(&s_br);
		if (!tb_insert(t, " ", 1)) {
			ui_bump();
			tts_say("Cheio.", true);
			return false;
		}
		if ((settings_echo() & 2) && tb_word_before(t, w, sizeof(w)) > 0)
			tts_say(w, true);
		else
			tts_say("espaço", true);
		return true;
	}
	uint8_t dots = s_br.dots;
	switch (braille_commit(&s_br, out)) {
	case BR_TEXT:
		if (!tb_insert(t, out, strlen(out))) {
			ui_bump();
			tts_say("Cheio.", true);
			return false;
		}
		say_char(out, true);
		return true;
	case BR_NUMBER: tts_say("sinal de número", true); break;
	case BR_CAP: tts_say("maiúscula", true); break;
	case BR_CAPS_WORD: tts_say("palavra em maiúsculas", true); break;
	case BR_LETTERS: tts_say("sinal de letras", true); break;
	default: {
		char d[40];
		braille_dots_text(dots, d, sizeof(d));
		ui_bump();
		tts_sayf(true, "%s: célula desconhecida.", d);
		break;
	}
	}
	return false;
}

/* ---------------- ciclo ---------------- */

static const char *KEYS_HELP_MULTI =
	"Escreva o texto; Enter muda de linha. Alt e uma vogal escreve a vogal com acento; repetir troca o "
	"acento. Alt e c: cê cedilhado. Apagar: apaga para trás; Fn e apagar: apaga à frente. "
	"Fn e as setas, vírgula, barra, ponto e vírgula e ponto: carácter e linha. "
	"Alt e vírgula ou barra: palavra. Alt e ponto e vírgula ou ponto: início e fim da linha. "
	"Control e ponto e vírgula ou ponto: início e fim do texto. Control R: ler a partir daqui. "
	"Control S: guardar. Acento grave: sair, e a nota fica guardada. Opt Enter: linha e coluna. "
	"Control B: escrita braille, com os pontos nas teclas menos, parêntese recto esquerdo, ponto e vírgula, "
	"igual, parêntese recto direito e apóstrofo, um de cada vez, e o espaço a aceitar a célula.";

static const char *KEYS_HELP_LINE =
	"Escreva e carregue em Enter. Alt e uma vogal escreve a vogal com acento; repetir troca o acento. "
	"Apagar: apaga. Fn vírgula e Fn barra: mover o cursor. Fn ponto e vírgula: ler tudo. "
	"Fn ponto: soletrar. Acento grave: cancelar. Control B: escrita braille.";

static void spell(const textbuf_t *t)
{
	if (!t->len) {
		tts_say("vazio", true);
		return;
	}
	char out[600] = "", b[32];
	for (size_t p = 0; p < t->len && strlen(out) < sizeof(out) - 40;) {
		char ch[8];
		size_t k = utf8_len((unsigned char)t->s[p]);
		memcpy(ch, t->s + p, k);
		ch[k] = 0;
		strcat(out, editor_char_name(ch, b, sizeof(b)));
		strcat(out, ", ");
		p += k;
	}
	tts_say(out, true);
}

ed_result_t editor_run(const editor_cfg_t *cfg, textbuf_t *t)
{
	view_t v = { .top = 0, .text_row0 = cfg->multiline ? 0 : 1 };
	char help[1400];
	snprintf(help, sizeof(help), "%s %s", cfg->help ? cfg->help : "",
	         cfg->multiline ? KEYS_HELP_MULTI : KEYS_HELP_LINE);
	ui_set_title(cfg->title);
	ui_clear();
	braille_reset(&s_br);
	draw(cfg, t, &v);
	update_where(cfg, t);
	if (!cfg->multiline && !cfg->quiet) {
		tts_sayf(true, "%s: %s. Escreva e carregue em Enter.", cfg->prompt, t->len ? t->s : "vazio");
	}

	for (;;) {
		key_event_t k;
		if (!ui_get_key(&k, portMAX_DELAY))
			continue;
		ui_result_t g = ui_key(&k, help, false);
		if (g == UI_HOME) {
			if (cfg->multiline && t->modified && cfg->save)
				cfg->save(t, cfg->ctx);
			return ED_HOME;
		}
		if (g == UI_REDRAW) {
			ui_clear();
			v.top = 0;
			draw(cfg, t, &v);
			continue;
		}
		if (g == UI_HANDLED)
			continue;
		if (cfg->on_key) {
			int h = cfg->on_key(t, &k, cfg->ctx);
			if (h == 2)
				return ED_ACCEPT;
			if (h == 1) {
				draw(cfg, t, &v);
				update_where(cfg, t);
				continue;
			}
		}

		uint16_t c = k.code, b = k.base;
		bool alt = k.mods & MOD_ALT, ctrl = k.mods & MOD_CTRL, fn = k.mods & MOD_FN;
		bool redraw = true;
		char ch[8], w[80];
		int echo = settings_echo();

		if (ctrl) {
			if (b == ';') { if (!tb_home(t)) ui_bump(); tts_say("Início do texto.", true); }
			else if (b == '.') { if (!tb_end(t)) ui_bump(); tts_say("Fim do texto.", true); }
			else if (b == 'r') {
				if (cfg->multiline) {
					if (read_on(cfg, t, &v) == ED_HOME) {
						if (t->modified && cfg->save) cfg->save(t, cfg->ctx);
						return ED_HOME;
					}
				} else {
					tts_say(t->len ? t->s : "vazio", true);
				}
			} else if (b == 'b') {
				s_braille = !s_braille;
				braille_reset(&s_br);
				tts_say(s_braille ? BRAILLE_ON : "Escrita braille desligada.", true);
				redraw = false;
			} else if (b == 's' && cfg->save) {
				tts_say(cfg->save(t, cfg->ctx) ? "Guardado." : "Não foi possível guardar.", true);
				redraw = false;
			} else {
				continue;
			}
		} else if (alt) {
			if (b == ',') { if (!tb_word_left(t)) ui_bump(); say_word(t); }
			else if (b == '/') { if (!tb_word_right(t)) ui_bump(); say_word(t); }
			else if (b == ';') { tb_line_start(t); tts_say("Início da linha.", true); }
			else if (b == '.') { tb_line_end(t); tts_say("Fim da linha.", true); }
			else if (b == '`') {
				if (tb_insert(t, "`", 1)) say_char("`", true); else { ui_bump(); tts_say("Cheio.", true); }
			} else if (b < 128 && b >= 'a' && b <= 'z') {
				if (tb_accent(t, (char)b, k.mods & MOD_SHIFT, ch)) say_char(ch, true);
				else ui_bump();
			} else {
				continue;
			}
		} else if (s_braille && !fn && !alt && !ctrl && b < 128 && braille_key_dot((char)b)) {
			int d = braille_key_dot((char)b);
			bool on = braille_toggle(&s_br, d);
			tts_sayf(true, on ? "%d" : "%d retirado", d);
			redraw = false;
		} else if (s_braille && !fn && !alt && !ctrl && b == '\\') {
			if (tb_insert(t, "\t", 1)) {
				tts_say("tabulação", true);
			} else {
				ui_bump();
				redraw = false;
			}
		} else if (s_braille && !fn && c == ' ') {
			redraw = braille_accept(t);
		} else if (s_braille && c == KEY_BACKSPACE && s_br.dots) {
			s_br.dots = 0;
			tts_say("célula apagada", true);
			redraw = false;
		} else if (c == KEY_ENTER) {
			if (!cfg->multiline)
				return ED_ACCEPT;
			if (echo & 2) {
				tb_word_before(t, w, sizeof(w));
				if (w[0]) tts_say(w, true);
			}
			if (tb_insert(t, "\n", 1)) tts_say("nova linha", !(echo & 2));
			else { ui_bump(); tts_say("Cheio.", true); }
		} else if (c == KEY_ESC || (b == '`' && !fn)) {
			if (cfg->multiline && t->modified && cfg->save) {
				bool ok = cfg->save(t, cfg->ctx);
				tts_say(ok ? "Guardado." : "Não foi possível guardar.", true);
			} else if (!cfg->multiline) {
				tts_say("Cancelado.", true);
			}
			return cfg->multiline ? ED_ACCEPT : ED_CANCEL;
		} else if (c == KEY_TAB) {
			tts_say(help, true);
			continue;
		} else if (c == KEY_BACKSPACE) {
			if (tb_backspace(t, ch)) {
				char nb[32];
				tts_sayf(true, "apagado %s", editor_char_name(ch, nb, sizeof(nb)));
			} else {
				ui_bump();
			}
		} else if (c == KEY_DEL) {
			if (tb_delete(t, ch)) {
				char nb[32];
				tts_sayf(true, "apagado %s", editor_char_name(ch, nb, sizeof(nb)));
			} else {
				ui_bump();
			}
		} else if (c == KEY_LEFT || c == KEY_RIGHT) {
			bool moved = c == KEY_LEFT ? tb_left(t) : tb_right(t);
			if (!moved) ui_bump();
			tb_char_at(t, ch);
			say_char(ch, true);
		} else if (c == KEY_UP || c == KEY_DOWN) {
			if (!cfg->multiline) {
				if (c == KEY_UP) tts_say(t->len ? t->s : "vazio", true);
				else spell(t);
				continue;
			}
			bool moved = c == KEY_UP ? tb_up(t) : tb_down(t);
			if (!moved) ui_bump();
			say_line(t);
		} else if (c >= 32 && c < 127) {
			ch[0] = (char)c;
			ch[1] = 0;
			if (!tb_insert(t, ch, 1)) {
				ui_bump();
				tts_say("Cheio.", true);
				continue;
			}
			bool sep = !(c == '_' || c == '\'' || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'));
			if (sep && (echo & 2) && tb_word_before(t, w, sizeof(w)) > 0)
				tts_say(w, true);
			else if (echo & 1)
				say_char(ch, true);
		} else {
			continue;
		}
		if (redraw)
			draw(cfg, t, &v);
		update_where(cfg, t);
	}
}
