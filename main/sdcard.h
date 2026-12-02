#pragma once
#include <stdbool.h>
#include "esp_err.h"

esp_err_t sdcard_mount(void);
bool sdcard_mounted(void);

#ifndef CSDA_QEMU
#include "sdmmc_cmd.h"
/* Desmonta o sistema de ficheiros mas deixa o cartão inicializado, para o
 * dar ao computador como pen USB (usbdisk.c). Só se volta a montar
 * reiniciando. */
sdmmc_card_t *sdcard_release(void);
#endif

/* Lista de documentos (ordenada, sem distinguir maiúsculas): .txt, .md,
 * .html, .epub, .docx, .odt, .rtf e .pdf (convert.h). */
typedef struct {
	char **names;  /* caminhos relativos a SD_MOUNT, UTF-8 */
	int count;
} doc_list_t;

/* Procura na raiz e em /documentos (um nível). */
void sdcard_list_docs(doc_list_t *out);
void sdcard_free_docs(doc_list_t *l);
