/*
 * Pinos do M5Stack Cardputer v1.1 (Stamp-S3A / ESP32-S3FN8).
 * Fonte: docs.m5stack.com/en/core/Cardputer_v1.1, M5Unified e M5GFX.
 */
#pragma once
#include "driver/gpio.h"

/* Ecrã ST7789V2 1,14" 240x135 (SPI3) */
#define PIN_LCD_MOSI   GPIO_NUM_35
#define PIN_LCD_SCLK   GPIO_NUM_36
#define PIN_LCD_DC     GPIO_NUM_34
#define PIN_LCD_CS     GPIO_NUM_37
#define PIN_LCD_RST    GPIO_NUM_33
/* Retroiluminação. No v1.1 também alimenta o LED RGB. */
#define PIN_LCD_BL     GPIO_NUM_38
#define LCD_HOST       SPI3_HOST
#define LCD_W          240
#define LCD_H          135
/* Desvio da janela visível na memória do controlador (orientação paisagem).
 * Se a imagem aparecer deslocada ou espelhada, ajustar aqui. */
#define LCD_GAP_X      40
#define LCD_GAP_Y      53
#define LCD_SWAP_XY    1
#define LCD_MIRROR_X   1
#define LCD_MIRROR_Y   0

/* microSD (SPI2) */
#define PIN_SD_MOSI    GPIO_NUM_14
#define PIN_SD_MISO    GPIO_NUM_39
#define PIN_SD_SCLK    GPIO_NUM_40
#define PIN_SD_CS      GPIO_NUM_12
#define SD_HOST        SPI2_HOST
#define SD_MOUNT       "/sd"

/* Altifalante: amplificador I2S NS4168. G43 é partilhado com o CLK do
 * microfone SPM1423 — não usar os dois ao mesmo tempo. */
#define PIN_I2S_BCLK   GPIO_NUM_41
#define PIN_I2S_DOUT   GPIO_NUM_42
#define PIN_I2S_WS     GPIO_NUM_43
/* Microfone PDM SPM1423 */
#define PIN_MIC_CLK    GPIO_NUM_43
#define PIN_MIC_DATA   GPIO_NUM_46

/* Teclado 4x14: 74HC138 (A0..A2) + 7 entradas com pull-up */
#define PIN_KB_A0      GPIO_NUM_8
#define PIN_KB_A1      GPIO_NUM_9
#define PIN_KB_A2      GPIO_NUM_11
#define KB_INPUT_PINS  { GPIO_NUM_13, GPIO_NUM_15, GPIO_NUM_3, GPIO_NUM_4, \
                         GPIO_NUM_5, GPIO_NUM_6, GPIO_NUM_7 }

/* Bateria: ADC1 em G10, divisor 1:2 */
#define PIN_BAT_ADC    GPIO_NUM_10

/* Botão G0 (lateral) e emissor IR */
#define PIN_BTN_G0     GPIO_NUM_0
#define PIN_IR_TX      GPIO_NUM_44

/* Inicializa ADC da bateria. */
void board_init(void);
/* Tensão da bateria em mV (ou -1) e percentagem aproximada (0-100). */
int board_battery_mv(void);
int board_battery_percent(void);
