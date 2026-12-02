#pragma once
/* Códigos das teclas, sem dependências (também para os testes no PC). */
/* Códigos especiais (fora do ASCII imprimível) */
enum {
	KEY_NONE = 0,
	KEY_BACKSPACE = 0x08,
	KEY_TAB = 0x09,
	KEY_ENTER = 0x0D,
	KEY_ESC = 0x1B,
	KEY_DEL = 0x7F,
	KEY_UP = 0x80, KEY_DOWN, KEY_LEFT, KEY_RIGHT,
	KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6,
	KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12,
	KEY_G0, /* botão lateral */
	/* Mudou o estado de uma tecla presa: row = MOD_* da tecla,
	 * col = sticky_change_t (desligada, presa ou fixa). Tratado em ui.c. */
	KEY_MODS,
};
