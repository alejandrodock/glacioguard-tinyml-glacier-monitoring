/**
 ******************************************************************************
 * @file    lora_sx1276.h
 * @brief   Driver SX1276 (modo LoRa, RX continuo + TX ACK v2) para el Gateway.
 *
 *  Configuración alineada con el Nodo Sensor (gw_config.h):
 *   915 MHz, BW 125 kHz, SF12 (o SF9 si LORA_LINK_MAX_RANGE=0), CR 4/8 (o 4/5),
 *   preámbulo 12 (u 8), LDRO automático, header explícito, CRC habilitado,
 *   IQ normal (no invertido), sync word privado 0x12.
 *
 *  Modelo de ejecución:
 *   - EXTI0 (DIO0 = RxDone / TxDone) -> LoRa_OnDio0Irq(): SOLO marca bandera + tick.
 *   - LoRa_Task() en el lazo principal: lee FIFO vía SPI y encola el paquete.
 *   - LoRa_GetPacket(): consumidor no bloqueante de la cola.
 *   - LoRa_SendAck(): envía confirmación v2 (6 B) y restaura RX continuo.
 ******************************************************************************
 */
#ifndef LORA_SX1276_H
#define LORA_SX1276_H

#include "main.h"

#define LORA_MAX_PAYLOAD   64U   /* tramas GlacioGuard: v1 8..16 B, v2 20/36 B */

typedef enum {
    LORA_OK = 0,
    LORA_ERR_NOT_FOUND,     /* RegVersion != 0x12 (cableado/alimentación) */
    LORA_ERR_SPI_BUSY,
    LORA_ERR_PARAM,
    LORA_ERR_TIMEOUT,
} LoRa_Status_t;

typedef struct {
    uint8_t  data[LORA_MAX_PAYLOAD];
    uint8_t  len;
    int16_t  rssi_dbm;      /* potencia del paquete (dBm)                */
    int8_t   snr_x4;        /* SNR en pasos de 0.25 dB                   */
    bool     crc_ok;        /* CRC LoRa válido (y presente en el header) */
    uint32_t rx_tick;       /* HAL_GetTick() en la IRQ de DIO0           */
} LoRa_Packet_t;

typedef struct {
    uint32_t rx_ok;
    uint32_t rx_crc_err;
    uint32_t rx_no_crc;     /* paquetes enviados sin CRC (nodo mal configurado) */
    uint32_t queue_overflow;
    uint32_t radio_reinit;  /* re-inicializaciones por supervisión          */
    uint32_t tx_ack_ok;     /* ACKs v2 enviados con TxDone confirmado       */
    uint32_t tx_ack_err;    /* fallos/timeout al enviar ACK                 */
} LoRa_Stats_t;

LoRa_Status_t       LoRa_Init(void);
void                LoRa_OnDio0Irq(void);              /* llamar desde EXTI  */
void                LoRa_Task(void);                   /* lazo principal     */
void                LoRa_Supervise(uint32_t now_ms);   /* salud del radio    */
bool                LoRa_GetPacket(LoRa_Packet_t *out);
LoRa_Status_t       LoRa_SendPacket(const uint8_t *payload, uint8_t len);
LoRa_Status_t       LoRa_SendAck(uint16_t node_id, uint16_t seq);
const LoRa_Stats_t *LoRa_GetStats(void);
uint8_t             LoRa_ReadVersion(void);

#endif /* LORA_SX1276_H */
