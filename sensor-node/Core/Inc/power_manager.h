/**
 ******************************************************************************
 * @file    power_manager.h
 * @brief   Gestión energética del nodo (PCB rev K, 4 tomas/envíos cada 24 h):
 *          FSM Stop 2 real / LP-Run / Run, RTC Wake-Up, VDD_SENS (PA3),
 *          protección solar térmica completa frío/calor 0-45 °C (PA10) y
 *          trama LoRa v2 con índice de modelo (0..3) y estado de enlace.
 ******************************************************************************
 */
#ifndef GG_POWER_MANAGER_H
#define GG_POWER_MANAGER_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"
#include "adc_monitor.h"

/* ------------------------------ Protección solar (contrato rev I/K) ------- */
/* Prioridad térmica absoluta (independiente de VSOLAR):
 *   - Cortar (PA10=1) si NTC < 0 °C  o  NTC > +45 °C  o  VBAT >= 4.20 V
 *     o fallo de NTC/ADC (política segura: inhibir carga sin medida fiable).
 *   - Reconectar (PA10=0) si +2 °C <= NTC <= +42 °C  y  VBAT <= 4.15 V. */
#define SOLAR_TBAT_COLD_CUT_cC     0        /* <  0.00 °C -> cortar           */
#define SOLAR_TBAT_COLD_REL_cC     200      /* >= +2.00 °C -> salir de frío   */
#define SOLAR_TBAT_HOT_CUT_cC      4500     /* > +45.00 °C -> cortar          */
#define SOLAR_TBAT_HOT_REL_cC      4200     /* <= +42.00 °C -> salir de calor */
#define SOLAR_VBAT_FULL_mV         4200U    /* >= 4.20 V  -> sobrecarga       */
#define SOLAR_VBAT_REL_mV          4150U    /* <= 4.15 V  -> liberar VBAT     */

/* ------------------------------ Supervivencia (rev K: LDO Nucleo + W1) ---- */
#define GG_VBAT_CRITICAL_mV        3500U    /* margen sobre caída 1N5819+LDO  */
#define GG_SURVIVAL_TX_DIV         2U       /* crítico: 2 de las 4 tomas/24h  */

/* Adjuntar vector latente INT8 (16 B) en cada toma válida para decodificación
 * 1D-CNN en vivo en el Gateway (1 = siempre; 0 = solo cuando hay anomalía). */
#ifndef GG_ALWAYS_SEND_LATENT
#define GG_ALWAYS_SEND_LATENT      1U
#endif

/* ------------------------------ Estados FSM ------------------------------- */
typedef enum {
    FSM_STATE_BOOT = 0,
    FSM_STATE_STOP2,
    FSM_STATE_SENSE_LPRUN,
    FSM_STATE_INFER_RUN,
    FSM_STATE_TX_LORA
} FSM_State_t;

/* ------------------------------ Flags de trama ---------------------------- */
/* ver_flags[3:0] */
#define GG_FLAG_ANOMALY            (1U << 0)
#define GG_FLAG_SENSOR_ERR         (1U << 1)
#define GG_FLAG_LSE_FAIL           (1U << 2)
#define GG_FLAG_LATENT             (1U << 3)
/* pwr_status */
#define GG_PWR_SOLAR_OFF           (1U << 0)   /* panel cortado (PA10 = 1)    */
#define GG_PWR_TBAT_SRC_Pos        1U          /* [2:1] ADC_TbatSource_t      */
#define GG_PWR_TBAT_SRC_Msk        (3U << GG_PWR_TBAT_SRC_Pos)
#define GG_PWR_SURVIVAL            (1U << 3)   /* VBAT crítica                */
#define GG_PWR_ADC_ERR             (1U << 4)   /* error ADC / NTC             */
#define GG_PWR_MODEL_SLOT_Pos      5U          /* [6:5] modelo diario 0..3    */
#define GG_PWR_MODEL_SLOT_Msk      (3U << GG_PWR_MODEL_SLOT_Pos)
#define GG_PWR_LINK_OK             (1U << 7)   /* último envío con ACK OK     */

typedef struct __attribute__((packed)) {
    uint8_t  ver_flags;        /* [7:4] versión 2, [3:0] flags                */
    uint16_t node_id;
    uint16_t seq;
    int16_t  temp_raw_cC;      /* DS18B20 calibrado, centésimas de °C         */
    int16_t  temp_ae_cC;       /* reconstrucción AE (denoised), cent. de °C   */
    uint16_t rmse_mC;          /* RMSE de reconstrucción, milésimas de °C     */
    uint16_t vdda_mV;          /* VDDA real (VREFINT)                         */
    uint16_t vbat_mV;          /* batería (1S / 2x18650)                      */
    uint16_t vsol_mV;          /* panel solar (antes de Q1 IRF4905)           */
    int16_t  tbat_cC;          /* temperatura de batería                      */
    uint8_t  pwr_status;       /* GG_PWR_* (incluye slot modelo y ACK previo) */
} GG_FrameHeader_t;

_Static_assert(sizeof(GG_FrameHeader_t) == 20U, "trama v2 debe medir 20 B");

extern RTC_HandleTypeDef hrtc;

void Power_RTC_Init(void);
void Power_RTC_ArmWakeup(uint32_t counter, uint32_t wakeup_clock);
void Power_RTC_DisarmWakeup(void);
bool Power_RTC_WakeupFired(void);

void PowerManager_Init(void);
void PowerManager_SensorRail(bool on);
bool PowerManager_CheckSolarProtection(const ADC_Measurements_t *m);
bool PowerManager_IsSolarCut(void);

void        FSM_Init(void);
void        FSM_Run(void) __attribute__((noreturn));
FSM_State_t FSM_GetState(void);

#ifdef __cplusplus
}
#endif

#endif /* GG_POWER_MANAGER_H */
