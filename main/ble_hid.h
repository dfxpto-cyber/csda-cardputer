#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* Liga o Bluetooth como comando/teclado, com o endereço do aparelho slot
 * (0 box, 1 Apple TV, 2 smartphone) e o nome que aparece no outro
 * aparelho. Fica à espera de emparelhar ou de ligar. */
esp_err_t ble_hid_start(int slot, const char *name);
/* Desliga e liberta a memória do Bluetooth. */
void ble_hid_stop(void);
bool ble_hid_active(void);
bool ble_hid_connected(void);
/* Uma tecla de teclado (página 0x07), carregada e largada. mod: bit 1 Shift. */
bool ble_hid_key(uint8_t key, uint8_t mod);
/* Uma tecla multimédia (página 0x0C), carregada e largada. */
bool ble_hid_consumer(uint16_t usage);
/* Esquece todos os aparelhos emparelhados. */
void ble_hid_forget(void);
