/**
 ******************************************************************************
 * @file    main.h
 * @brief   GlacioGuard-Bolivia :: Nodo Sensor de Campo (STM32L432KC - rev K)
 *          Parámetros globales del nodo y prototipos comunes.
 *          El mapa de pines está en pinout_config.h.
 ******************************************************************************
 */
#ifndef GG_MAIN_H
#define GG_MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "stm32l4xx_hal.h"
#include "pinout_config.h"
#include <stdint.h>
#include <stdbool.h>

/* ----------------------------- Identidad del nodo ------------------------- */
#ifndef GG_NODE_ID
#define GG_NODE_ID                 0x0001U
#endif
#define GG_FRAME_VERSION           0x2U     /* v2: telemetría energía + slot */

/* ----------------------------- Temporización FSM (4 tomas / 24 h) --------- */
#ifndef GG_SAMPLES_PER_24H
#define GG_SAMPLES_PER_24H         4U       /* 00h, 06h, 12h, 18h La Paz     */
#endif
#ifndef GG_SAMPLE_PERIOD_S
#define GG_SAMPLE_PERIOD_S         21600U   /* 6 h = 21600 s entre tomas RTC */
#endif
#define GG_TX_EVERY_N_SAMPLES      1U       /* 1 = transmitir las 4 tomas    */
#define GG_SENSOR_MAX_RETRIES      3U
#define GG_VDD_SENS_SETTLE_MS      5U       /* estabilización tras PA3 = 1   */

/* ----------------------------- Prioridades NVIC --------------------------- */
#define GG_IRQ_PRIO_RTC_WKUP       2U
#define GG_IRQ_PRIO_LORA_DIO       3U

/* ----------------------------- Utilidades --------------------------------- */
#define GG_UNUSED(x)               ((void)(x))
#define GG_ARRAY_LEN(a)            (sizeof(a) / sizeof((a)[0]))

void Error_Handler(void);

/* ----------------------------- Consola serial USART2 (VCP ST-LINK) -------- */
/* Activa con GG_SERIAL_LOG=1 o GG_DEBUG=1 para ver valores LoRa y enlace.    */
#if (defined(GG_SERIAL_LOG) && (GG_SERIAL_LOG == 1)) || (defined(GG_DEBUG) && (GG_DEBUG == 1))
#define GG_CONSOLE_ENABLED         1
void DebugConsole_Init(void);
void DebugConsole_Printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void DebugLED_Set(bool on);
#define GG_LOG(...)                DebugConsole_Printf(__VA_ARGS__)
#define GG_LED(on)                 DebugLED_Set(on)
#else
#define GG_CONSOLE_ENABLED         0
#define GG_LOG(...)                ((void)0)
#define GG_LED(on)                 ((void)0)
#endif

#ifdef __cplusplus
}
#endif

#endif /* GG_MAIN_H */
