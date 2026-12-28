/**
 ******************************************************************************
 * @file    lora_sx1276.h
 * @brief   Driver SX1276 / LoRa-C1 V1.0 optimizado para MÁXIMO ALCANCE en
 *          alta montaña (915-928 MHz, PA_BOOST +20 dBm, SF12, BW 125 kHz,
 *          CR 4/8, LDRO, LNA Boost HF) con verificación real de enlace (ACK
 *          vía DIO0 RxDone / DIO1 RxTimeout) y diagnóstico serial completo.
 ******************************************************************************
 *  Hardware PCB rev K (NUCLEO-L432KC sin modificaciones):
 *   - SPI1 modo 0: PA5 SCK, PA6 MISO, PA7 MOSI (AF5), NSS PB0 (100k pull-up)
 *   - RESET: PA12 open-drain (pulso bajo >= 1 ms, reposo Hi-Z / analógico)
 *   - DIO0:  PA8 EXTI8 subida, SIN pull (TxDone / RxDone)
 *   - DIO1:  PA9 EXTI9 subida, SIN pull (RxTimeout)
 *   - Antena: microstrip 50 Ω directa a SMA J3 + L2 ~0.1 µH ESD + 5 dBi
 ******************************************************************************
 */
#ifndef GG_LORA_SX1276_H
#define GG_LORA_SX1276_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

/* ------------------------------ Registros (modo LoRa) --------------------- */
#define SX1276_REG_FIFO                 0x00U
#define SX1276_REG_OP_MODE              0x01U
#define SX1276_REG_FRF_MSB              0x06U
#define SX1276_REG_FRF_MID              0x07U
#define SX1276_REG_FRF_LSB              0x08U
#define SX1276_REG_PA_CONFIG            0x09U
#define SX1276_REG_PA_RAMP              0x0AU
#define SX1276_REG_OCP                  0x0BU
#define SX1276_REG_LNA                  0x0CU
#define SX1276_REG_FIFO_ADDR_PTR        0x0DU
#define SX1276_REG_FIFO_TX_BASE_ADDR    0x0EU
#define SX1276_REG_FIFO_RX_BASE_ADDR    0x0FU
#define SX1276_REG_FIFO_RX_CURR_ADDR    0x10U
#define SX1276_REG_IRQ_FLAGS_MASK       0x11U
#define SX1276_REG_IRQ_FLAGS            0x12U
#define SX1276_REG_RX_NB_BYTES          0x13U
#define SX1276_REG_MODEM_STAT           0x18U
#define SX1276_REG_PKT_SNR_VALUE        0x19U
#define SX1276_REG_PKT_RSSI_VALUE       0x1AU
#define SX1276_REG_RSSI_VALUE           0x1BU
#define SX1276_REG_HOP_CHANNEL          0x1CU
#define SX1276_REG_MODEM_CONFIG_1       0x1DU
#define SX1276_REG_MODEM_CONFIG_2       0x1EU
#define SX1276_REG_SYMB_TIMEOUT_LSB     0x1FU
#define SX1276_REG_PREAMBLE_MSB         0x20U
#define SX1276_REG_PREAMBLE_LSB         0x21U
#define SX1276_REG_PAYLOAD_LENGTH       0x22U
#define SX1276_REG_MAX_PAYLOAD_LENGTH   0x23U
#define SX1276_REG_MODEM_CONFIG_3       0x26U
#define SX1276_REG_FEI_MSB              0x28U
#define SX1276_REG_FEI_MID              0x29U
#define SX1276_REG_FEI_LSB              0x2AU
#define SX1276_REG_DETECT_OPTIMIZE      0x31U
#define SX1276_REG_INVERT_IQ            0x33U
#define SX1276_REG_DETECTION_THRESHOLD  0x37U
#define SX1276_REG_SYNC_WORD            0x39U
#define SX1276_REG_INVERT_IQ2           0x3BU
#define SX1276_REG_DIO_MAPPING_1        0x40U
#define SX1276_REG_VERSION              0x42U
#define SX1276_REG_PA_DAC               0x4DU

/* RegHopChannel / RegInvertIQ */
#define SX1276_HOP_CRC_ON_PAYLOAD       0x40U
#define SX1276_INVERT_IQ_NORMAL         0x27U
#define SX1276_INVERT_IQ2_NORMAL        0x1DU

/* RegOpMode */
#define SX1276_LONG_RANGE_MODE          0x80U
#define SX1276_MODE_SLEEP               0x00U
#define SX1276_MODE_STDBY               0x01U
#define SX1276_MODE_TX                  0x03U
#define SX1276_MODE_RXCONTINUOUS        0x05U
#define SX1276_MODE_RXSINGLE            0x06U

/* RegIrqFlags */
#define SX1276_IRQ_RX_TIMEOUT           0x80U
#define SX1276_IRQ_RX_DONE              0x40U
#define SX1276_IRQ_PAYLOAD_CRC_ERR      0x20U
#define SX1276_IRQ_TX_DONE              0x08U

/* RegPaConfig */
#define SX1276_PA_BOOST                 0x80U

#define SX1276_VERSION_EXPECTED         0x12U
#define SX1276_FXOSC_HZ                 32000000UL
#define SX1276_FIFO_SIZE                256U
#define SX1276_MAX_PAYLOAD              255U

/* ------------------------------ Parámetros del enlace (MÁXIMO ALCANCE) ---- */
/* Banda ISM Bolivia / AU915: 915-928 MHz estrictos (contrato rev I/K). */
#ifndef LORA_FREQUENCY_HZ
#define LORA_FREQUENCY_HZ               915000000UL
#endif
#define LORA_FREQ_MIN_HZ                915000000UL
#define LORA_FREQ_MAX_HZ                928000000UL
_Static_assert((LORA_FREQUENCY_HZ >= LORA_FREQ_MIN_HZ) && (LORA_FREQUENCY_HZ <= LORA_FREQ_MAX_HZ),
               "LORA_FREQUENCY_HZ fuera de la banda ISM 915-928 MHz");

/* Perfil de enlace: 1 = MAX_RANGE (SF12/BW125/CR4-8/+20dBm -> -137 dBm sens,
 * ~157 dB MCL), 0 = BALANCED (SF9/BW125/CR4-5/+17dBm). Con 4 envíos/24h el
 * perfil MAX_RANGE gasta < 0.3 mAh/día y maximiza penetración en montaña. */
#ifndef LORA_LINK_MAX_RANGE
#define LORA_LINK_MAX_RANGE             1
#endif

#if LORA_LINK_MAX_RANGE
#define LORA_SPREADING_FACTOR           12U         /* -137 dBm sensibilidad */
#define LORA_BANDWIDTH_HZ               125000UL
#define LORA_CODING_RATE_DEN            8U          /* CR 4/8 máxima FEC     */
#define LORA_PREAMBLE_LEN               12U         /* enganche robusto      */
#define LORA_TX_POWER_DBM               20          /* +20 dBm PA_BOOST+DAC  */
#else
#define LORA_SPREADING_FACTOR           9U
#define LORA_BANDWIDTH_HZ               125000UL
#define LORA_CODING_RATE_DEN            5U          /* CR 4/5                */
#define LORA_PREAMBLE_LEN               8U
#define LORA_TX_POWER_DBM               17
#endif

#define LORA_SYNC_WORD                  0x12U       /* red privada           */
#define LORA_SPI_MAX_HZ                 8000000UL   /* SX1276: máx. 10 MHz   */

/* Confirmación de enlace (ACK del gateway tras cada envío) */
#define LORA_ACK_MAGIC                  0xACU
#define LORA_ACK_FRAME_LEN              6U          /* [0xAC, ver, idL, idH, seqL, seqH] */
#define LORA_TX_MAX_RETRIES             3U          /* hasta 3 intentos/toma */
#define LORA_ACK_WINDOW_MS              2800U       /* ventana RX para SF12  */
#define LORA_ACK_RETRY_GAP_MS           250U

typedef enum {
    LORA_OK = 0,
    LORA_ERR_SPI,
    LORA_ERR_VERSION,
    LORA_ERR_PARAM,
    LORA_ERR_TIMEOUT,
    LORA_ERR_NO_ACK
} LoRa_Status_t;

typedef struct {
    bool     chip_ok;          /* RegVersion == 0x12 y SPI verificado        */
    uint8_t  reg_version;      /* valor leído de RegVersion (0x42)           */
    uint8_t  reg_opmode;       /* RegOpMode leído                            */
    uint8_t  reg_pa_config;    /* RegPaConfig leído                          */
    uint8_t  reg_pa_dac;       /* RegPaDac leído (0x87 = +20 dBm)            */
    uint8_t  reg_ocp;          /* RegOcp leído                               */
    uint8_t  reg_lna;          /* RegLna leído                               */
    uint8_t  reg_mc1;          /* ModemConfig1                               */
    uint8_t  reg_mc2;          /* ModemConfig2                               */
    uint8_t  reg_mc3;          /* ModemConfig3 (LDRO + AGC)                  */
    uint8_t  sync_word;        /* RegSyncWord                                */
    uint32_t freq_hz;          /* frecuencia real programada en Frf (Hz)     */
    uint8_t  sf;               /* Spreading Factor                           */
    uint32_t bw_hz;            /* Bandwidth (Hz)                             */
    uint8_t  cr_den;           /* Coding Rate 4/cr_den                       */
    uint16_t preamble_len;
    int8_t   tx_power_dbm;
    bool     ldro_on;
    uint32_t toa_ms;           /* Time-on-Air último paquete (ms)            */
    int16_t  noise_rssi_dbm;   /* piso de ruido del canal a 915 MHz (dBm)    */
    bool     tx_done_ok;       /* TxDone confirmado por hardware             */
    bool     link_ok;          /* true = ACK válido recibido (HAY ENLACE)    */
    int16_t  ack_rssi_dbm;     /* RSSI del paquete ACK (dBm)                 */
    int16_t  ack_snr_db_x4;    /* SNR del paquete ACK en cuartos de dB       */
    int32_t  ack_fei_hz;       /* error de frecuencia del enlace (Hz)        */
    uint8_t  attempts;         /* intentos realizados en esta transmisión    */
    uint32_t tx_total;         /* paquetes transmitidos desde arranque       */
    uint32_t ack_total;        /* ACKs confirmados desde arranque            */
} LoRa_LinkDiag_t;

/** @brief GPIO + SPI1 + reset + config máximo alcance. Deja el chip en Sleep. */
LoRa_Status_t LoRa_Init(void);

/** @brief Potencia en PA_BOOST: +2..+17 dBm (+18..+20 dBm con PA_DAC 0x87). */
LoRa_Status_t LoRa_SetPower(int8_t dbm);

/** @brief Programa la portadora (Hz). Rechaza valores fuera de 915-928 MHz. */
LoRa_Status_t LoRa_SetFrequency(uint32_t freq_hz);

/** @brief Transmisión única esperando TxDone por DIO0. Deja el radio en Sleep. */
LoRa_Status_t LoRa_SendPacket(const uint8_t *payload, uint8_t len);

/**
 * @brief  Envío robusto con medición de ruido, reintentos y espera de ACK por
 *         DIO0 (RxDone) / DIO1 (RxTimeout) para confirmar si hay o no enlace.
 * @retval LORA_OK si TX+ACK OK; LORA_ERR_NO_ACK si TX salió pero sin respuesta.
 */
LoRa_Status_t LoRa_SendWithAck(const uint8_t *payload, uint8_t len,
                               uint16_t node_id, uint16_t seq,
                               uint8_t max_retries, LoRa_LinkDiag_t *diag);

/** @brief Lee los registros característicos actuales del SX1276 + ruido canal. */
void LoRa_ReadCharacteristics(LoRa_LinkDiag_t *diag, uint8_t sample_payload_len);

/** @brief Imprime por Serial los valores característicos y estado del enlace. */
void LoRa_PrintCharacteristics(const LoRa_LinkDiag_t *diag);

/** @brief Radio a Sleep (~0.2 uA). */
void LoRa_Sleep(void);

/** @brief Pasa pines SPI1/RST/DIO a analógico antes de Stop 2 largo (NSS=1). */
void LoRa_EnterLowPowerGPIO(void);

/** @brief Restaura pines SPI1/RST/DIO al despertar de Stop 2. */
void LoRa_ExitLowPowerGPIO(void);

/** @brief Time-on-Air (ms) según AN1200.13. */
uint32_t LoRa_TimeOnAirMs(uint8_t payload_len);

/** @brief Re-calcula prescaler SPI tras cambio de SYSCLK. */
void LoRa_AdaptSPIClock(void);

/** @brief Llamado desde HAL_GPIO_EXTI_Callback (PA8 / DIO0: TxDone, RxDone). */
void LoRa_OnDIO0_IRQ(void);

/** @brief Llamado desde HAL_GPIO_EXTI_Callback (PA9 / DIO1: RxTimeout). */
void LoRa_OnDIO1_IRQ(void);

uint8_t LoRa_ReadReg(uint8_t addr);
void    LoRa_WriteReg(uint8_t addr, uint8_t value);

#ifdef __cplusplus
}
#endif

#endif /* GG_LORA_SX1276_H */
