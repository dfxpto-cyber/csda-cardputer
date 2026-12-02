/*
 * Conversão de documentos para texto simples (UTF-8), para o leitor.
 * Formatos: Markdown, HTML, EPUB, DOCX, ODT, RTF e PDF (só texto simples).
 * O resultado vai para um ficheiro de texto (parágrafos separados por uma
 * linha vazia) e as posições dos títulos para um índice (uint32 LE).
 * Código portátil (testado no PC).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
	FMT_UNKNOWN = 0,
	FMT_TXT,
	FMT_MD,
	FMT_HTML,
	FMT_EPUB,
	FMT_DOCX,
	FMT_ODT,
	FMT_RTF,
	FMT_PDF,
} doc_fmt_t;

/* Pela extensão do nome. */
doc_fmt_t conv_format(const char *name);
/* Nome do formato para dizer na lista ("" para texto simples). */
const char *conv_format_name(doc_fmt_t f);

enum {
	CONV_OK = 0,
	CONV_ERR_OPEN = -1,      /* não abre o ficheiro */
	CONV_ERR_FORMAT = -2,    /* ficheiro danificado ou não reconhecido */
	CONV_ERR_PROTECTED = -3, /* com senha / cifrado */
	CONV_ERR_NOMEM = -4,
	CONV_ERR_NOTEXT = -5,    /* sem texto (p. ex. PDF digitalizado) */
	CONV_ERR_CANCEL = -6,
	CONV_ERR_WRITE = -7,     /* cartão cheio ou protegido */
};

/* Progresso 0..100; devolve false para cancelar. */
typedef bool (*conv_progress_fn)(void *ctx, int pct);

int conv_run(doc_fmt_t fmt, const char *src, const char *dst_txt, const char *dst_idx,
             conv_progress_fn progress, void *ctx);

/* Mensagem falada para um erro. */
const char *conv_error_text(int err);
