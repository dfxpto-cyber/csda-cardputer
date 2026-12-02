#pragma once
/*
 * Wi-Fi em modo estação, ligado só enquanto é preciso (Transferência).
 * wifi_off() devolve toda a memória.
 */
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define WIFI_SCAN_MAX 16

typedef struct {
	char ssid[33];
	int8_t rssi;
	bool open;     /* sem senha */
} wifi_net_t;

/* Liga o rádio (sem se ligar a nenhuma rede). */
esp_err_t wifi_on(void);
/* Procura redes; devolve quantas (ordenadas pelo sinal, sem repetidas). */
int wifi_scan(wifi_net_t *out, int max);
/* Liga-se a uma rede e espera pelo endereço IP (até timeout_ms). */
esp_err_t wifi_connect(const char *ssid, const char *pass, int timeout_ms);
/* Endereço IP actual ("" se não há). */
const char *wifi_ip(void);
uint32_t wifi_ip_raw(void);
/* Desliga tudo e liberta a memória. */
void wifi_off(void);

/* Redes guardadas (NVS): a última usada primeiro. */
#define WIFI_SAVED_MAX 4
int wifi_saved_list(char ssids[][33], int max);
bool wifi_saved_pass(const char *ssid, char *pass, int cap);
void wifi_saved_add(const char *ssid, const char *pass);
void wifi_saved_forget(const char *ssid);

/* Força do sinal em palavras ("forte", "médio", "fraco"). */
const char *wifi_signal_word(int rssi);
