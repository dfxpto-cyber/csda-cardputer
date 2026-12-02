/*
 * Gravação do microfone (SPM1423, PDM: relógio no G43, dados no G46) para
 * WAV IMA ADPCM mono a 16 kHz (8 KB por segundo). O G43 é também o pino de
 * palavra do altifalante: enquanto se grava, o áudio fica suspenso (sem voz
 * nem bips).
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define REC_RATE 16000

bool rec_start(const char *path);
bool rec_running(void);
uint32_t rec_ms(void);
/* Nível do som (0-100), para o ecrã. */
int rec_level(void);
/* Pára e fecha o ficheiro; devolve a duração em ms (0 se falhou). */
uint32_t rec_stop(void);
