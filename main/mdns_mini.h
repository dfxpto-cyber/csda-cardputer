#pragma once
/*
 * Responder mDNS mínimo: responde a perguntas "A" para <nome>.local com o
 * nosso endereço IP (o Mac, o iPhone e o Linux encontram assim o Cardputer
 * como csda.local). Código portátil (sockets BSD), testado no PC.
 */
#include <stdbool.h>
#include <stdint.h>

/* Opcional: avisos para o registo (perguntas respondidas, erros). */
extern void (*mdns_mini_log)(const char *line);

/* Corre até *stop ficar true. ip em ordem de rede. port: 5353 (ou outra, nos
 * testes). Devolve -1 se não conseguiu abrir o socket. */
int mdns_mini_run(const char *host, uint32_t ip, int port, volatile bool *stop);

/* Para os testes: constrói a resposta a uma pergunta. Devolve o tamanho da
 * resposta ou 0 se a pergunta não é para nós. */
int mdns_mini_answer(const char *host, uint32_t ip, const uint8_t *q, int qlen, uint8_t *out, int cap,
                     bool legacy);
