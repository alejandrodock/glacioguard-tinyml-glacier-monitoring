/**
 ******************************************************************************
 * @file    gw_config.h
 * @brief   GlacioGuard-Bolivia Gateway — parámetros de configuración central.
 *
 *          Todos los valores ajustables del sistema viven aquí para que el
 *          resto de módulos no contenga "números mágicos". Cualquier cambio de
 *          protocolo debe replicarse en el firmware del Nodo Sensor
 *          (STM32L432KC) y en tools_python/decoder.py.
 *
 * Proyecto: GlacioGuard-Bolivia (IEEE HART 2026)
 * Placa:    NUCLEO-G431KB (STM32G431KBU6, UFQFPN32)
 ******************************************************************************
 */
#ifndef GW_CONFIG_H
#define GW_CONFIG_H

/* ------------------------------------------------------------------------- */
/*  Topología del bus SPI de la MicroSD                                       */
/* ------------------------------------------------------------------------- */
/**
 * 0 = MicroSD comparte SPI1 con el SX1276 (PA5/PA6/PA7), CS independiente PA4.
 * 1 = MicroSD en SPI3 dedicado (PB3=SCK D13, PB4=MISO D12, PB5=MOSI D11, AF6),
 *     CS sigue en PA4.
 *
 * Usar 1 si el módulo MicroSD tiene buffer 74LVC125 con MISO sin tri-state
 * (módulos "Catalex" de 6 pines muy comunes): esos módulos NUNCA liberan MISO
 * y corrompen las lecturas del SX1276 en un bus compartido.
 * SPI2 NO es viable en el encapsulado de 32 pines (PB13..PB15 no existen).
 */
#define GW_SD_USE_DEDICATED_SPI3        0

/* ------------------------------------------------------------------------- */
/*  Radio LoRa SX1276 (alineado 1:1 con node-glacioguard)                     */
/* ------------------------------------------------------------------------- */
#define LORA_FREQUENCY_HZ               915000000UL  /* Banda ISM 915-928 MHz  */
#define LORA_BW_KHZ                     125          /* 125 kHz                */

/* Perfil de enlace: 1 = MAX_RANGE (SF12/BW125/CR4-8/Pre12, idéntico al nodo
 * rev K por defecto), 0 = BALANCED (SF9/BW125/CR4-5/Pre8). */
#ifndef LORA_LINK_MAX_RANGE
#define LORA_LINK_MAX_RANGE             1
#endif

#if LORA_LINK_MAX_RANGE
#define LORA_SPREADING_FACTOR           12           /* SF12 (-137 dBm sens.)  */
#define LORA_CODING_RATE_DENOM          8            /* CR 4/8                 */
#define LORA_PREAMBLE_LEN               12           /* 12 símbolos            */
#else
#define LORA_SPREADING_FACTOR           9            /* SF9                    */
#define LORA_CODING_RATE_DENOM          5            /* CR 4/5                 */
#define LORA_PREAMBLE_LEN               8            /* 8 símbolos             */
#endif

#define LORA_SYNC_WORD                  0x12         /* red privada (≠ 0x34 LoRaWAN) */
#define LORA_TX_POWER_DBM               17           /* PA_BOOST +17 dBm (ACK) */
#define LORA_ACK_ENABLED                1            /* enviar ACK v2 al nodo  */
#define LORA_ACK_MAGIC                  0xACU
#define LORA_ACK_VERSION                0x02U
#define LORA_ACK_FRAME_LEN              6U           /* [0xAC,0x02,idL,idH,seqL,seqH] */
#define LORA_ACK_DELAY_MS               60UL         /* margen TX->RX del nodo */
#define LORA_RX_QUEUE_DEPTH             4            /* paquetes en cola SW    */
#define LORA_SUPERVISION_PERIOD_MS      10000UL      /* chequeo de salud radio */

/* ------------------------------------------------------------------------- */
/*  Protocolo de telemetría (v2 nativo del nodo rev K + compatibilidad v1)    */
/* ------------------------------------------------------------------------- */
#define TLM_PROTO_VERSION               1
#define TLM_PROTO_VERSION_V2            2
#define TLM_FRAME_MIN_LEN               8
#define TLM_FRAME_MAX_LEN               16
#define TLM_V2_HEADER_LEN               20
#define TLM_V2_LATENT_LEN               16
#define TLM_V2_MAX_LEN                  (TLM_V2_HEADER_LEN + TLM_V2_LATENT_LEN)
#define TLM_MAX_LATENT                  15           /* nibble v1 => 0..15     */
#define TLM_LATENT_MIN                  (-4.0f)      /* rango de cuantización  */
#define TLM_LATENT_MAX                  (4.0f)       /* (igual en el nodo)     */
#define TLM_MAX_TRACKED_NODES           8            /* estadística de PDR     */

/* ------------------------------------------------------------------------- */
/*  Autoencoder / Edge AI                                                     */
/* ------------------------------------------------------------------------- */
/* El score con modelo es |T - T̂| / σ_residuo: 3.0 = regla de 3σ.
 * (1.0 daba ~27 % de falsas alarmas en la evaluación sintética.)
 * Recalibrar con test_autoencoder_eval.py usando datos reales del glaciar. */
#define AE_ANOMALY_THRESHOLD            3.0f         /* score >= umbral => ALERTA */

/* ------------------------------------------------------------------------- */
/*  MicroSD / FatFS                                                           */
/* ------------------------------------------------------------------------- */
#define SD_LOG_FILE_PREFIX              "GG_"        /* GG_000.CSV .. GG_999.CSV */
#define SD_LOG_BUFFER_SIZE              1024         /* buffer RAM de filas    */
#define SD_LOG_FLUSH_PERIOD_MS          5000UL       /* vaciado por antigüedad */
#define SD_LOG_SYNC_PERIOD_MS           15000UL      /* f_sync (metadatos FAT) */
#define SD_LOG_RETRY_PERIOD_MS          5000UL       /* reintento de montaje   */

/* ------------------------------------------------------------------------- */
/*  OLED                                                                      */
/* ------------------------------------------------------------------------- */
#define OLED_CONTROLLER_SSD1306         0
#define OLED_CONTROLLER_SH1106          1
#define OLED_CONTROLLER                 OLED_CONTROLLER_SSD1306  /* 0.96" típica */
#define OLED_I2C_ADDR_7BIT              0x3C         /* 0x3D si SA0 = 1        */
#define OLED_REFRESH_PERIOD_MS          250UL
#define OLED_I2C_TIMEOUT_MS             100UL

/* ------------------------------------------------------------------------- */
/*  Sistema                                                                   */
/* ------------------------------------------------------------------------- */
#define GW_USE_IWDG                     1            /* watchdog independiente */
#define GW_IWDG_RELOAD                  2000         /* LSI/64 => ~4 s         */
#define GW_UART_BAUD                    115200
#define GW_UART_TX_BUF_SIZE             1024
#define GW_NO_RX_ALERT_MS               (15UL * 60UL * 1000UL) /* 15 min sin RX */

#endif /* GW_CONFIG_H */
