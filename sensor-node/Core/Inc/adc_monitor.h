/**
 ******************************************************************************
 * @file    adc_monitor.h
 * @brief   Telemetría analógica (ADC1, 12 bits, 640.5 ciclos en todos los
 *          canales): VDDA vía VREFINT, VBAT (descarte 1.ª lectura en divisor
 *          10M/10M), VSOLAR (1M/470k), NTC 10k B3950 y sensor interno MCU.
 ******************************************************************************
 */
#ifndef GG_ADC_MONITOR_H
#define GG_ADC_MONITOR_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* ------------------------------ Divisores (PCB rev K) --------------------- */
#define ADC_VBAT_R_TOP_OHM          10000000.0f
#define ADC_VBAT_R_BOT_OHM          10000000.0f
#define ADC_VSOL_R_TOP_OHM          1000000.0f
#define ADC_VSOL_R_BOT_OHM          470000.0f

/* Calibración por unidad (ajustar contra multímetro en banco) */
#ifndef ADC_VBAT_CAL_GAIN
#define ADC_VBAT_CAL_GAIN           1.0000f
#endif
#ifndef ADC_VSOL_CAL_GAIN
#define ADC_VSOL_CAL_GAIN           1.0000f
#endif

/* ------------------------------ NTC de la batería (J8, 10k B3950) --------- */
/* Topología: VDD_SENS (PA3) -- R19 (10k) -- PB1 -- NTC (J8) -- GND           */
#ifndef NTC_R_FIXED_OHM
#define NTC_R_FIXED_OHM             10000.0f
#endif
#ifndef NTC_R0_OHM
#define NTC_R0_OHM                  10000.0f
#endif
#ifndef NTC_BETA_K
#define NTC_BETA_K                  3950.0f
#endif
#ifndef NTC_T0_K
#define NTC_T0_K                    298.15f
#endif
#ifndef NTC_ON_LOW_SIDE
#define NTC_ON_LOW_SIDE             1
#endif
/* Coeficientes Steinhart-Hart opcionales (si se calibran 3 puntos) */
#ifndef NTC_SH_A
#define NTC_SH_A                    1.129148e-3f
#endif
#ifndef NTC_SH_B
#define NTC_SH_B                    2.34125e-4f
#endif
#ifndef NTC_SH_C
#define NTC_SH_C                    8.76741e-8f
#endif

#define NTC_RAW_MIN                 20U
#define NTC_RAW_MAX                 4075U

/* ------------------------------ Adquisición ------------------------------- */
#define ADC_OVERSAMPLE_N            4U
#define ADC_FULL_SCALE              4095U
#define ADC_INVALID_cC              INT16_MIN

typedef enum {
    TBAT_SRC_NTC = 0,       /* NTC 10k B3950 en contacto con la batería       */
    TBAT_SRC_MCU,           /* sensor interno del STM32 (solo telemetría)     */
    TBAT_SRC_NONE
} ADC_TbatSource_t;

typedef struct {
    uint16_t         vdda_mV;    /* VDDA real (regulador Nucleo ~3300 mV)     */
    uint16_t         vbat_mV;    /* tensión batería (1S / 2x18650 paralelo)   */
    uint16_t         vsol_mV;    /* tensión panel solar antes de Q1 IRF4905   */
    int16_t          tntc_cC;    /* NTC B3950, centésimas de °C               */
    int16_t          tmcu_cC;    /* sensor interno MCU, centésimas de °C      */
    int16_t          tbat_cC;    /* temperatura reportada                     */
    ADC_TbatSource_t tbat_src;
    bool             vbat_ok;    /* canal VBAT convertido sin error           */
    bool             vsol_ok;    /* canal VSOL convertido sin error           */
    bool             ntc_ok;     /* NTC dentro de rango válido                */
    bool             tmcu_ok;    /* sensor interno convertido sin error       */
    bool             valid;      /* true si ADC y VREFINT válidos             */
} ADC_Measurements_t;

bool     ADC_Monitor_ReadAll(ADC_Measurements_t *m);
uint16_t ADC_Monitor_ReadVDDA_mV(void);
float    ADC_Monitor_NtcBeta3950(float r_ohm);
float    ADC_Monitor_SteinhartHart(float r_ohm);

#ifdef __cplusplus
}
#endif

#endif /* GG_ADC_MONITOR_H */
