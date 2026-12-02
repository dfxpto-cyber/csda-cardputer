/* Campo de uma linha: usa o editor falado comum (editor.c). */
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include "editor.h"

bool ui_edit_line(const char *prompt, char *buf, size_t cap, const char *help)
{
	textbuf_t t;
	if (!tb_init(&t, cap < 16 ? 16 : cap)) {
		ui_message("Memória insuficiente.", true);
		return false;
	}
	tb_set(&t, buf, strnlen(buf, cap - 1));
	char title[48];
	snprintf(title, sizeof(title), "%.47s", ui_get_title());
	editor_cfg_t c = { .title = title, .prompt = prompt, .help = help, .multiline = false };
	ed_result_t r = editor_run(&c, &t);
	if (r == ED_ACCEPT)
		snprintf(buf, cap, "%s", t.s);
	tb_free(&t);
	return r == ED_ACCEPT;
}
