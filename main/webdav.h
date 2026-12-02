#pragma once
/*
 * Servidor WebDAV e página web de envio de ficheiros (código portátil:
 * sockets BSD e ficheiros POSIX, corre no ESP32 com lwIP e FATFS, e no PC
 * para os testes em tests/host/webdav).
 *
 * WebDAV: OPTIONS, PROPFIND, GET e HEAD (com Range), PUT (com
 * Content-Length ou chunked), DELETE, MKCOL, MOVE, COPY, LOCK, UNLOCK e
 * PROPPATCH. Os bloqueios são simulados (aceites sempre), o que basta ao
 * Finder do macOS para montar a pasta com escrita.
 * Página web: GET numa pasta com um browser mostra a lista de ficheiros e
 * um formulário de envio (POST multipart).
 *
 * Um só fio de execução: atende os pedidos um de cada vez, com várias
 * ligações abertas (select). Pouca memória: ~8 KB de buffers.
 */
#include <stdbool.h>
#include <stdint.h>

typedef enum {
	WD_EVT_RECEIVED,  /* ficheiro recebido (PUT ou página web): path relativo */
	WD_EVT_DELETED,   /* ficheiro ou pasta apagados */
	WD_EVT_CLIENT,    /* primeiro pedido de um cliente novo: endereço */
} webdav_evt_t;

typedef struct {
	const char *root;       /* pasta partilhada, ex.: "/sd" */
	int port;               /* normalmente 80 */
	const char *title;      /* título da página web */
	volatile bool *stop;    /* pôr a true para o servidor acabar */
	/* opcional: avisos para a interface (chamado no fio do servidor) */
	void (*event)(webdav_evt_t evt, const char *what, void *ctx);
	void *ctx;
	/* opcional: uma linha por pedido ("PROPFIND /x (Depth 1) -> 207 ...") */
	void (*log)(const char *line, void *ctx);
	/* opcional: espaço livre e total em bytes (para o Finder) */
	bool (*space)(uint64_t *free_b, uint64_t *total_b);
	/* true: só a página web (GET, HEAD, POST); os métodos WebDAV respondem
	 * 405 e o Finder recusa logo a ligação em vez de ficar lento */
	bool web_only;
} webdav_cfg_t;

/* Corre até *stop ficar true. Devolve 0, ou -1 se não conseguiu abrir a porta. */
int webdav_run(const webdav_cfg_t *cfg);
