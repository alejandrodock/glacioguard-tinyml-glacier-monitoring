/**
 ******************************************************************************
 * @file    ds18b20.h
 * @brief   Driver 1-Wire bit-banging para DS18B20 en PA4 (open-drain, pull-up
 *          externo 4.7 kΩ a VDD_SENS = PA3). Temporización en microsegundos
 *          con DWT->CYCCNT, válida a 2 MHz (LP-Run) y a 80 MHz (Run).
 ******************************************************************************
 *  Notas de hardware
 *   - El sensor y su pull-up se alimentan desde PA3 (VDD_SENS), conmutado por
 *     power_manager: 0 V en Stop 2. Secuencia obligatoria:
 *        VDD_SENS=1 -> 5 ms -> DS18B20_Init() -> medir -> DS18B20_DeInit()
 *        -> VDD_SENS=0.
 *     DeInit deja PA4 en analógico: así el pin nunca alimenta el chip
 *     apagado a través de DQ (back-powering por el diodo ESD).
 *   - Al quedar sin alimentación, la configuración del scratchpad se pierde:
 *     DS18B20_Init() la reescribe en cada ciclo (~15 ms a 2 MHz).
 *   - Alimentación en modo NORMAL (VDD, 3 hilos). El modo parásito
 *     no está soportado: requeriría pull-up fuerte durante la conversión.
 *   - Cable largo (> 5 m) en el glaciar: considerar pull-up de 2.2 kΩ y
 *     verificar el punto de muestreo de lectura con osciloscopio.
 ******************************************************************************
 */
#ifndef GG_DS18B20_H
#define GG_DS18B20_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* Comandos ROM / función */
#define DS18B20_CMD_READ_ROM          0x33U
#define DS18B20_CMD_SKIP_ROM          0xCCU
#define DS18B20_CMD_CONVERT_T         0x44U
#define DS18B20_CMD_WRITE_SCRATCHPAD  0x4EU
#define DS18B20_CMD_READ_SCRATCHPAD   0xBEU
#define DS18B20_CMD_COPY_SCRATCHPAD   0x48U
#define DS18B20_FAMILY_CODE           0x28U

#define DS18B20_SCRATCHPAD_LEN        9U

typedef enum {
    DS18B20_RES_9BIT  = 0x1F,   /*  93.75 ms, 0.5    °C */
    DS18B20_RES_10BIT = 0x3F,   /* 187.5  ms, 0.25   °C */
    DS18B20_RES_11BIT = 0x5F,   /* 375    ms, 0.125  °C */
    DS18B20_RES_12BIT = 0x7F    /* 750    ms, 0.0625 °C */
} DS18B20_Resolution_t;

typedef enum {
    DS18B20_OK = 0,
    DS18B20_ERR_NO_PRESENCE,
    DS18B20_ERR_CRC,
    DS18B20_ERR_BUS_STUCK,      /* scratchpad todo 0x00 / 0xFF               */
    DS18B20_ERR_POWER_ON_VALUE, /* 85.00 °C sin conversión válida            */
    DS18B20_ERR_FAMILY
} DS18B20_Status_t;

/** Callback de espera de bajo consumo (p.ej. Enter_Stop2_Mode_ms). */
typedef void (*DS18B20_WaitFn_t)(uint32_t ms);

/** @brief Configura PA4, habilita DWT y fija la resolución (VDD_SENS ya en 1). */
DS18B20_Status_t DS18B20_Init(DS18B20_Resolution_t res);

/** @brief PA4 a analógico (alta impedancia) antes de cortar VDD_SENS. */
void DS18B20_DeInit(void);

/** @brief Pulso de reset y detección de presencia. */
bool DS18B20_Reset(void);

void    DS18B20_WriteByte(uint8_t byte);
uint8_t DS18B20_ReadByte(void);

/** @brief Lee la ROM de 64 bits (solo un dispositivo en el bus). */
DS18B20_Status_t DS18B20_ReadROM(uint8_t rom[8]);

/** @brief Lanza CONVERT T (SKIP ROM). */
DS18B20_Status_t DS18B20_StartConversion(void);

/** @brief Lee y valida (CRC8) los 9 bytes del scratchpad. */
DS18B20_Status_t DS18B20_ReadScratchpad(uint8_t sp[DS18B20_SCRATCHPAD_LEN]);

/** @brief Escribe TH, TL y registro de configuración. */
DS18B20_Status_t DS18B20_WriteScratchpad(uint8_t th, uint8_t tl, uint8_t cfg);

/**
 * @brief  Conversión completa: CONVERT T -> espera (wait_fn) -> lectura.
 * @param  temp_cC  temperatura en centésimas de °C (p.ej. -1250 = -12.50 °C)
 * @param  wait_fn  espera de bajo consumo; NULL => HAL_Delay.
 */
DS18B20_Status_t DS18B20_ReadTemperature(int16_t *temp_cC, DS18B20_WaitFn_t wait_fn);

/** @brief CRC-8 Dallas/Maxim (x^8 + x^5 + x^4 + 1, reflejado 0x8C). */
uint8_t DS18B20_CRC8(const uint8_t *data, uint8_t len);

/** @brief Tiempo de conversión (ms) para la resolución configurada. */
uint32_t DS18B20_ConversionTimeMs(void);

#ifdef __cplusplus
}
#endif

#endif /* GG_DS18B20_H */
