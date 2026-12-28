/**
 ******************************************************************************
 * @file    sd_logger.h
 * @brief   Registro CSV en MicroSD (FatFS) con buffer en RAM y vaciado diferido.
 *
 *  - SD_Logger_WriteRow() NUNCA toca la SD: formatea la fila y la copia a un
 *    buffer RAM (O(us)). El acceso físico ocurre en SD_Logger_Task().
 *  - Escrituras alineadas a 512 B (un sector) para minimizar el tiempo de
 *    ocupación del bus SPI compartido con el SX1276.
 *  - Extracción en caliente / fallo: se pasa a estado ERROR y se reintenta
 *    el montaje cada SD_LOG_RETRY_PERIOD_MS sin detener el gateway.
 *
 *  CSV: timestamp,node_id,seq,temp_c,temp_decoded_c,anomaly_score,rssi_dbm,snr_db
 ******************************************************************************
 */
#ifndef SD_LOGGER_H
#define SD_LOGGER_H

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    SD_STATE_NOT_MOUNTED = 0,
    SD_STATE_READY,
    SD_STATE_ERROR,
} SD_Logger_State_t;

typedef enum {
    SD_LOG_OK = 0,          /* fila aceptada en el buffer          */
    SD_LOG_DROPPED,         /* buffer lleno o SD ausente           */
} SD_Logger_Result_t;

typedef struct {
    SD_Logger_State_t state;
    uint32_t rows_written;  /* filas confirmadas en la SD (tras f_write) */
    uint32_t rows_pending;  /* filas en el buffer RAM                    */
    uint32_t rows_dropped;
    uint32_t write_errors;
    char     filename[13];  /* 8.3                                        */
} SD_Logger_Info_t;

/** Monta la SD y abre un archivo GG_nnn.CSV nuevo. Bloquea solo en el arranque. */
bool               SD_Logger_Init(void);

/** API solicitada. seq/rssi/snr se registran como vacíos. */
SD_Logger_Result_t SD_Logger_WriteRow(char *timestamp, uint16_t node_id,
                                      float temp_decoded, float anomaly_score);

/** Variante completa usada por main.c (incluye métricas de enlace). */
SD_Logger_Result_t SD_Logger_WriteRowEx(const char *timestamp, uint16_t node_id, uint16_t seq,
                                        float temp_measured, float temp_decoded,
                                        float anomaly_score, int16_t rssi_dbm, float snr_db);

/** Máquina de estados: vaciado por tamaño/tiempo, f_sync periódico, remontaje. */
void               SD_Logger_Task(uint32_t now_ms);

/** Vaciar todo y cerrar el archivo (p.ej. antes de un reset controlado). */
void               SD_Logger_Close(void);

const SD_Logger_Info_t *SD_Logger_GetInfo(void);

#endif /* SD_LOGGER_H */
