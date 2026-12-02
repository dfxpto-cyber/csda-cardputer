#pragma once
/*
 * Operações de ficheiros para o gestor de ficheiros (portáveis, testadas no
 * PC): apagar e copiar pastas inteiras, contar o que uma pasta tem, limpar
 * os ficheiros escondidos que o Mac deixa no cartão.
 * Os caminhos vão na heap: a recursão quase não gasta a pilha.
 */
#include <stdbool.h>
#include <stdint.h>

/* Progresso de uma cópia: bytes copiados até agora. Devolve false para
 * cancelar. Pode ser NULL. */
typedef bool (*fs_prog_fn)(uint64_t done, void *ctx);

bool fs_rm_tree(const char *path);
/* Copia um ficheiro ou uma pasta inteira. Se falhar a meio, apaga o que
 * ficou copiado. */
bool fs_copy_tree(const char *from, const char *to, fs_prog_fn prog, void *ctx);
/* Move: rename, e se não der (outro disco), copia e apaga. */
bool fs_move(const char *from, const char *to, fs_prog_fn prog, void *ctx);

typedef struct {
	uint32_t files, dirs;
	uint64_t bytes;
} fs_count_t;
void fs_count(const char *path, fs_count_t *c);

/* Apaga ._*, .DS_Store, .fseventsd, .Spotlight-V100, .Trashes e
 * .TemporaryItems da pasta e das pastas lá dentro. Devolve quantos apagou. */
int fs_clean_mac(const char *path);
bool fs_is_mac_junk(const char *name);

/* Nome válido para um ficheiro ou pasta novos (sem / \ : * ? " < > |, não
 * começa por ponto nem por espaço, até 120 bytes). */
bool fs_name_ok(const char *name);

/* "3 KB", "1,4 MB", "120 bytes" */
void fs_size_text(uint64_t bytes, char *out, int cap);
