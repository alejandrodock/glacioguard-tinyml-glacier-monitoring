/**
 ******************************************************************************
 * @file    telemetry_decoder.h
 * @brief   Desempaquetado de tramas GlacioGuard:
 *            - Trama v2 (nativa del Nodo Sensor rev K: 20 B o 36 B con latente)
 *            - Trama v1 (compatibilidad legacy: 8..16 B + CRC-8/SMBUS)
 *
 *  FORMATO DE TRAMA v2 (20 B base / 36 B con latente, little-endian)
 *  ---------------------------------------------------------------------------
 *  Byte   Tipo      Campo          Descripción
 *  0      uint8     ver_flags      [7:4] versión (=2) | [3:0] flags:
 *                                  bit0 ANOMALY, bit1 SENSOR_ERR,
 *                                  bit2 LSE_FAIL, bit3 LATENT
 *  1-2    uint16    node_id        ID del nodo (LE)
 *  3-4    uint16    seq            contador de secuencia 16 bits (LE)
 *  5-6    int16     temp_raw_cC    DS18B20 calibrado (0.01 °C; -32768 = sin dato)
 *  7-8    int16     temp_ae_cC     reconstrucción AE del nodo (0.01 °C)
 *  9-10   uint16    rmse_mC        RMSE reconstrucción (0.001 °C; 0xFFFF = N/A)
 *  11-12  uint16    vdda_mV        VDDA real (mV)
 *  13-14  uint16    vbat_mV        tensión batería (mV)
 *  15-16  uint16    vsol_mV        tensión panel solar (mV)
 *  17-18  int16     tbat_cC        temperatura batería (0.01 °C; -32768 = N/A)
 *  19     uint8     pwr_status     bit0 SOLAR_OFF, [2:1] tbat_src, bit3 SURVIVAL,
 *                                  bit4 ADC_ERR, [6:5] model_slot, bit7 LINK_OK
 *  20-35  int8[16]  latent         código latente INT8 (solo si flag LATENT=1)
 *
 *  FORMATO DE TRAMA v1 (8..16 bytes, little-endian, 1 trama = 1 paquete LoRa)
 *  ---------------------------------------------------------------------------
 *  Byte  Campo        Descripción
 *  0     hdr          [7:4] versión (=1) | [3:0] tipo de mensaje
 *  1-2   node_id      uint16 LE
 *  3     seq          uint8, contador de secuencia (detección de pérdidas)
 *  4-5   temp_raw     int16 LE, formato nativo DS18B20 (LSB = 1/16 °C)
 *  6     lat_desc     [7:4] bits por elemento b (0 = sin latente, 2..8)
 *                     [3:0] N = número de elementos (0..15)
 *  7..   latent       N elementos de b bits, empaquetados MSB-first,
 *                     ceil(N*b/8) bytes (relleno con ceros)
 *  last  crc8         CRC-8/SMBUS (poly 0x07, init 0x00) de bytes [0..len-2]
 ******************************************************************************
 */
#ifndef TELEMETRY_DECODER_H
#define TELEMETRY_DECODER_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "gw_config.h"

/* Flags de trama v2 (idénticos a node-glacioguard power_manager.h) */
#define TLM_V2_FLAG_ANOMALY             (1U << 0)
#define TLM_V2_FLAG_SENSOR_ERR          (1U << 1)
#define TLM_V2_FLAG_LSE_FAIL            (1U << 2)
#define TLM_V2_FLAG_LATENT              (1U << 3)

#define TLM_V2_PWR_SOLAR_OFF            (1U << 0)
#define TLM_V2_PWR_TBAT_SRC_Pos         1U
#define TLM_V2_PWR_TBAT_SRC_Msk         (3U << TLM_V2_PWR_TBAT_SRC_Pos)
#define TLM_V2_PWR_SURVIVAL             (1U << 3)
#define TLM_V2_PWR_ADC_ERR              (1U << 4)
#define TLM_V2_PWR_MODEL_SLOT_Pos       5U
#define TLM_V2_PWR_MODEL_SLOT_Msk       (3U << TLM_V2_PWR_MODEL_SLOT_Pos)
#define TLM_V2_PWR_LINK_OK              (1U << 7)

typedef enum {
    TLM_MSG_TELEMETRY_LATENT = 0x1,   /* temperatura + vector latente */
    TLM_MSG_TELEMETRY        = 0x2,   /* solo temperatura             */
    TLM_MSG_HEARTBEAT        = 0x3,   /* vida del nodo                */
} Telemetry_MsgType_t;

typedef enum {
    TLM_OK = 0,
    TLM_ERR_LENGTH,
    TLM_ERR_VERSION,
    TLM_ERR_CRC,
    TLM_ERR_LATENT_FORMAT,
    TLM_ERR_MSG_TYPE,
} Telemetry_Result_t;

typedef struct {
    uint8_t  version;
    uint8_t  msg_type;              /* v1: tipo; v2: nibble flags [3:0]     */
    uint16_t node_id;
    uint8_t  seq;                   /* 8 bits bajos (compatibilidad v1/PDR) */
    uint16_t seq16;                 /* v2: secuencia completa de 16 bits    */
    int16_t  temp_raw;              /* v1: 1/16 °C; v2: centésimas de °C    */
    float    temp_c;
    bool     sensor_fault;          /* 85.00 °C, SENSOR_ERR o fuera de rango */

    /* Campos v1 (latente empaquetado) */
    uint8_t  latent_bits;
    uint8_t  latent_len;
    uint8_t  latent_q[TLM_MAX_LATENT];   /* valores cuantizados crudos       */
    float    latent[TLM_MAX_LATENT];     /* valores decuantizados            */

    /* Campos adicionales v2 (telemetría energía + TinyML on-node) */
    uint8_t  flags_v2;
    bool     anomaly_v2;
    bool     temp_ae_valid;
    float    temp_ae_c;             /* reconstrucción AE del nodo (°C)      */
    uint16_t rmse_mC;               /* RMSE en milésimas de °C (0xFFFF=N/A) */
    float    rmse_c;                /* RMSE en °C                           */
    uint16_t vdda_mV;
    uint16_t vbat_mV;
    uint16_t vsol_mV;
    int16_t  tbat_cC;               /* centésimas de °C (-32768 = sin dato) */
    uint8_t  pwr_status;
    uint8_t  model_slot;            /* 0..3 (00h, 06h, 12h, 18h BOT)        */
    uint8_t  latent_v2_len;         /* 0 o 16                               */
    int8_t   latent_v2[TLM_V2_LATENT_LEN];
} Telemetry_Frame_t;

typedef struct {
    uint16_t node_id;
    uint8_t  last_seq;
    bool     valid;
    uint32_t received;
    uint32_t lost;
} Telemetry_LinkStats_t;

uint8_t            Telemetry_Crc8(const uint8_t *data, size_t len);
uint32_t           Telemetry_UnpackBits(const uint8_t *buf, uint32_t bit_offset, uint8_t nbits);
float              Telemetry_Dequantize(uint32_t q, uint8_t nbits);
Telemetry_Result_t Telemetry_Decode(const uint8_t *buf, uint8_t len, Telemetry_Frame_t *out);
const char        *Telemetry_ResultStr(Telemetry_Result_t r);

/** Codificador de referencia (pruebas en banco / portar al nodo). Devuelve len o 0. */
uint8_t            Telemetry_Encode(const Telemetry_Frame_t *in, uint8_t *out, uint8_t max_len);

/** Actualiza PDR por nodo. Devuelve el número de tramas perdidas detectadas. */
uint32_t           Telemetry_UpdateLinkStats(uint16_t node_id, uint8_t seq);
const Telemetry_LinkStats_t *Telemetry_GetLinkStats(uint16_t node_id);

#endif /* TELEMETRY_DECODER_H */
