/**
 ******************************************************************************
 * @file    system_clock.h
 * @brief   Conmutación dinámica de reloj: Run 80 MHz <-> LP-Run 2 MHz <-> Stop 2
 ******************************************************************************
 *  Perfiles de energía (STM32L432KC, valores típicos de datasheet DS11451):
 *
 *   Perfil      SYSCLK   Fuente            VOS      Flash WS  Regulador
 *   ---------   ------   ---------------   ------   --------  ------------
 *   RUN_80M     80 MHz   MSI 4M -> PLL     Range 1  4 WS      Main (MR)
 *   LPRUN_2M     2 MHz   MSI rango 5       Range 2  0 WS      Low-power (LPR)
 *   STOP2         -      LSE -> RTC        -        -         LP, ~1.3 uA (RTC on)
 *
 *  MSI en modo PLL con el LSE (MSIPLLEN) => error de MSI < ±0.25 %, lo que
 *  hace la temporización 1-Wire basada en DWT->CYCCNT fiable en ambos perfiles.
 ******************************************************************************
 */
#ifndef GG_SYSTEM_CLOCK_H
#define GG_SYSTEM_CLOCK_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

typedef enum {
    GG_CLK_UNKNOWN = 0,
    GG_CLK_RUN_80MHZ,
    GG_CLK_LPRUN_2MHZ
} GG_ClockProfile_t;

/**
 * @brief  Arranca el LSE (32.768 kHz) en el dominio de backup.
 *         Si el cristal no oscila (frío extremo / fallo), cae al LSI.
 * @retval true si el LSE está activo, false si se usa el LSI de respaldo.
 */
bool Clock_InitLSE(void);

/** @brief true si el RTC está cronometrado por el LSE (no LSI). */
bool Clock_IsLSEActive(void);

/** @brief Frecuencia del RTCCLK en Hz (32768 LSE o ~32000 LSI). */
uint32_t Clock_GetRTCClockHz(void);

/** @brief Run 80 MHz: MSI 4 MHz -> PLL (M=1, N=40, R=2), VOS1, 4 WS. */
HAL_StatusTypeDef SystemClock_Config_80MHz(void);

/** @brief LP-Run 2 MHz: MSI rango 5, PLL apagado, VOS2, 0 WS, LPR=1. */
HAL_StatusTypeDef SystemClock_Config_2MHz_LP(void);

/**
 * @brief  Entra en Stop 2 y despierta por el RTC Wake-Up Timer.
 * @param  seconds 1 .. 131072 s (CK_SPRE, 16/17 bits).
 * @note   Al salir, el reloj queda restaurado en LP-Run 2 MHz.
 */
void Enter_Stop2_Mode(uint32_t seconds);

/**
 * @brief  Variante de alta resolución (~0.49 ms) para esperas cortas,
 *         p.ej. la conversión de 750 ms del DS18B20. Rango 1 .. 32000 ms.
 */
void Enter_Stop2_Mode_ms(uint32_t milliseconds);

/** @brief Perfil de reloj activo. */
GG_ClockProfile_t Clock_GetProfile(void);

#ifdef __cplusplus
}
#endif

#endif /* GG_SYSTEM_CLOCK_H */
