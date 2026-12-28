/**
 ******************************************************************************
 * @file    main.h
 * @brief   GlacioGuard-Bolivia Gateway — definiciones de pines y prototipos.
 *
 *  MAPEO DE PINES (NUCLEO-G431KB, STM32G431KBU6 UFQFPN32)
 *  ---------------------------------------------------------------------------
 *  Función            Pin MCU  Arduino  Header   AF / Modo
 *  SPI1_SCK           PA5      A4       CN4-8    AF5
 *  SPI1_MISO          PA6      A5       CN4-7    AF5
 *  SPI1_MOSI          PA7      A6       CN4-6    AF5
 *  LORA_NSS           PB0      D3       CN3-6    GPIO Out PP (activo bajo)
 *  LORA_NRESET        PA1      A1       CN4-11   GPIO Out OD (SX1276 exige Hi-Z)
 *  LORA_DIO0          PA0      A0       CN4-12   EXTI0 flanco ascendente
 *  SD_CS              PA4      A3       CN4-9    GPIO Out PP (activo bajo)
 *  I2C1_SCL (OLED)    PB6      D5       CN3-8    AF4 open-drain, 4k7 a 3V3
 *  I2C1_SDA (OLED)    PB7      D4       CN3-7    AF4 open-drain, 4k7 a 3V3
 *  USART2_TX (VCP)    PA2      —        ST-LINK  AF7
 *  USART2_RX (VCP)    PA3      —        ST-LINK  AF7
 *  [Opcional] SPI3 SD PB3/PB4/PB5 (D13/D12/D11) AF6 si GW_SD_USE_DEDICATED_SPI3
 *
 *  NOTA: PB1, PB2, PB10, PB13, PB14, PB15 NO EXISTEN en el encapsulado de
 *  32 pines del STM32G431KB; por eso RESET/DIO0 se reasignaron a PA1/PA0.
 ******************************************************************************
 */
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32g4xx_hal.h"
#include <stdint.h>
#include <stdbool.h>
#include "gw_config.h"

/* ---- LoRa SX1276 -------------------------------------------------------- */
#define LORA_NSS_Pin            GPIO_PIN_0
#define LORA_NSS_GPIO_Port      GPIOB
#define LORA_RST_Pin            GPIO_PIN_1
#define LORA_RST_GPIO_Port      GPIOA
#define LORA_DIO0_Pin           GPIO_PIN_0
#define LORA_DIO0_GPIO_Port     GPIOA
#define LORA_DIO0_EXTI_IRQn     EXTI0_IRQn

/* ---- MicroSD ------------------------------------------------------------ */
#define SD_CS_Pin               GPIO_PIN_4
#define SD_CS_GPIO_Port         GPIOA

/* ---- SPI1 (LoRa [+ SD]) ------------------------------------------------- */
#define SPI1_SCK_Pin            GPIO_PIN_5
#define SPI1_MISO_Pin           GPIO_PIN_6
#define SPI1_MOSI_Pin           GPIO_PIN_7
#define SPI1_GPIO_Port          GPIOA

/* ---- SPI3 opcional (SD dedicada) ---------------------------------------- */
#define SPI3_SCK_Pin            GPIO_PIN_3
#define SPI3_MISO_Pin           GPIO_PIN_4
#define SPI3_MOSI_Pin           GPIO_PIN_5
#define SPI3_GPIO_Port          GPIOB

/* ---- I2C1 (OLED) -------------------------------------------------------- */
#define OLED_SCL_Pin            GPIO_PIN_6
#define OLED_SDA_Pin            GPIO_PIN_7
#define OLED_I2C_GPIO_Port      GPIOB

/* ---- USART2 (VCP ST-LINK) ----------------------------------------------- */
#define VCP_TX_Pin              GPIO_PIN_2
#define VCP_RX_Pin              GPIO_PIN_3
#define VCP_GPIO_Port           GPIOA

/* ---- Handles de periféricos (definidos en main.c) ----------------------- */
extern SPI_HandleTypeDef  hspi1;
#if GW_SD_USE_DEDICATED_SPI3
extern SPI_HandleTypeDef  hspi3;
#endif
extern I2C_HandleTypeDef  hi2c1;
extern UART_HandleTypeDef huart2;

/* ---- Servicios de sistema expuestos a los módulos ----------------------- */
void     Error_Handler(void);

/** printf no bloqueante por USART2 (buffer circular + TX por interrupción). */
void     GW_Log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/**
 * Marca de tiempo para CSV/OLED.
 *  - Con hora sincronizada por UART ("T=<epoch>"): "2026-11-08T14:03:22Z"
 *  - Sin sincronizar: tiempo desde arranque "UP+000123.456"
 */
void     GW_GetTimestamp(char *buf, uint32_t len);
bool     GW_IsTimeSynced(void);
uint32_t GW_GetFatTime(void);   /* para get_fattime() de FatFS */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
