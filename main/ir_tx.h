#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "remote.h"

/* Manda uma tecla pelo emissor de infravermelhos (G44).
 *   NEC: endereço até 0xFF (com o inverso) ou estendido até 0xFFFF;
 *   SAMSUNG: endereço de 8 bits repetido; SONY: SIRC de 12 bits (3 vezes);
 *   RC5: endereço até 31, código até 127, com o bit de alternância. */
bool ir_tx_send(remote_proto_t proto, uint16_t addr, uint8_t cmd);
/* Liberta o LEDC (ao sair do Comando). */
void ir_tx_end(void);
