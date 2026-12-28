/**
 ******************************************************************************
 * @file    sd_logger.c
 * @brief   Registro CSV sobre FatFS (ver sd_logger.h).
 *
 *  Seguridad del bus compartido: FatFS solo accede a la SD a través de
 *  user_diskio.c -> sd_spi.c -> spi_bus.c, que adquiere el bus (forzando
 *  CS_LoRa = 1) antes de bajar CS_SD y libera MISO al terminar. Además todo
 *  el acceso ocurre en el lazo principal, nunca en ISR.
 ******************************************************************************
 */
#include "sd_logger.h"
#include "main.h"
#include "ff.h"
#include "sd_spi.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define SD_VOLUME "0:"

static FATFS            s_fs;
static FIL              s_file;
static SD_Logger_Info_t s_info;

static char     s_buf[SD_LOG_BUFFER_SIZE];
static uint32_t s_buf_len     = 0;
static uint32_t s_buf_rows    = 0;
static uint32_t s_buf_t0      = 0;     /* tick de la fila más antigua del buffer */
static uint32_t s_last_sync   = 0;
static uint32_t s_last_retry  = 0;
static bool     s_file_open   = false;
static bool     s_dirty_since_sync = false;

static const char CSV_HEADER[] =
    "timestamp,node_id,seq,temp_c,temp_decoded_c,anomaly_score,rssi_dbm,snr_db\r\n";

/* ---- Utilidades --------------------------------------------------------- */
static int fmt_float(char *dst, size_t n, float v, int decimals)
{
    /* Vacío para NaN: el CSV se mantiene parseable por pandas/numpy. */
    if (isnan(v)) { return snprintf(dst, n, ","); }
    return snprintf(dst, n, ",%.*f", decimals, (double)v);
}

static void enter_error(void)
{
    if (s_file_open) { (void)f_close(&s_file); s_file_open = false; }
    (void)f_mount(NULL, SD_VOLUME, 0);
    SD_SPI_MarkNotReady();
    s_info.state = SD_STATE_ERROR;
    s_info.write_errors++;
    s_last_retry = HAL_GetTick();
    GW_Log("SD: error, reintento en %lu ms\r\n", (unsigned long)SD_LOG_RETRY_PERIOD_MS);
}

static bool open_new_file(void)
{
    FILINFO fno;
    for (uint16_t i = 0; i < 1000; i++) {
        (void)snprintf(s_info.filename, sizeof(s_info.filename), "%s%03u.CSV", SD_LOG_FILE_PREFIX, i);
        FRESULT r = f_stat(s_info.filename, &fno);
        if (r == FR_NO_FILE) {
            if (f_open(&s_file, s_info.filename, FA_CREATE_NEW | FA_WRITE) != FR_OK) { return false; }
            UINT bw;
            if (f_write(&s_file, CSV_HEADER, sizeof(CSV_HEADER) - 1U, &bw) != FR_OK ||
                bw != sizeof(CSV_HEADER) - 1U || f_sync(&s_file) != FR_OK) {
                (void)f_close(&s_file);
                return false;
            }
            s_file_open = true;
            return true;
        }
        if (r != FR_OK) { return false; }
    }
    return false;                      /* 1000 archivos: tarjeta llena de logs */
}

static bool mount_and_open(void)
{
    if (f_mount(&s_fs, SD_VOLUME, 1) != FR_OK) { return false; }
    if (!open_new_file()) {
        (void)f_mount(NULL, SD_VOLUME, 0);
        return false;
    }
    s_info.state = SD_STATE_READY;
    s_last_sync  = HAL_GetTick();
    GW_Log("SD: montada, archivo %s (%lu sectores)\r\n",
           s_info.filename, (unsigned long)SD_SPI_GetSectorCount());
    return true;
}

/** Escribe 'len' bytes del inicio del buffer y desplaza el resto. */
static bool flush_bytes(uint32_t len)
{
    if (len == 0U) { return true; }
    UINT bw = 0;
    if (f_write(&s_file, s_buf, len, &bw) != FR_OK || bw != len) {
        return false;
    }
    /* Contar filas completas confirmadas (cada fila termina en '\n'). */
    uint32_t rows = 0;
    for (uint32_t i = 0; i < len; i++) { if (s_buf[i] == '\n') { rows++; } }
    s_info.rows_written += rows;
    s_buf_rows = (s_buf_rows >= rows) ? (s_buf_rows - rows) : 0U;

    memmove(s_buf, s_buf + len, s_buf_len - len);
    s_buf_len -= len;
    s_buf_t0 = HAL_GetTick();
    s_dirty_since_sync = true;
    return true;
}

/* ---- API ---------------------------------------------------------------- */
bool SD_Logger_Init(void)
{
    memset(&s_info, 0, sizeof(s_info));
    s_buf_len = s_buf_rows = 0;
    s_info.state = SD_STATE_NOT_MOUNTED;
    if (!mount_and_open()) {
        s_info.state = SD_STATE_ERROR;
        s_last_retry = HAL_GetTick();
        GW_Log("SD: no detectada / error de montaje\r\n");
        return false;
    }
    return true;
}

SD_Logger_Result_t SD_Logger_WriteRowEx(const char *timestamp, uint16_t node_id, uint16_t seq,
                                        float temp_measured, float temp_decoded,
                                        float anomaly_score, int16_t rssi_dbm, float snr_db)
{
    char row[128];
    int n = snprintf(row, sizeof(row), "%s,%u,%u", timestamp, (unsigned)node_id, (unsigned)seq);
    n += fmt_float(row + n, sizeof(row) - (size_t)n, temp_measured, 4);
    n += fmt_float(row + n, sizeof(row) - (size_t)n, temp_decoded,  4);
    n += fmt_float(row + n, sizeof(row) - (size_t)n, anomaly_score, 4);
    n += snprintf(row + n, sizeof(row) - (size_t)n, ",%d", (int)rssi_dbm);
    n += fmt_float(row + n, sizeof(row) - (size_t)n, snr_db, 2);
    n += snprintf(row + n, sizeof(row) - (size_t)n, "\r\n");

    if (n <= 0 || (size_t)n >= sizeof(row) || (s_buf_len + (uint32_t)n) > SD_LOG_BUFFER_SIZE) {
        s_info.rows_dropped++;
        return SD_LOG_DROPPED;
    }
    if (s_buf_len == 0U) { s_buf_t0 = HAL_GetTick(); }
    memcpy(s_buf + s_buf_len, row, (size_t)n);
    s_buf_len += (uint32_t)n;
    s_buf_rows++;
    s_info.rows_pending = s_buf_rows;
    return SD_LOG_OK;
}

SD_Logger_Result_t SD_Logger_WriteRow(char *timestamp, uint16_t node_id,
                                      float temp_decoded, float anomaly_score)
{
    char row[96];
    int n = snprintf(row, sizeof(row), "%s,%u,", timestamp, (unsigned)node_id);
    n += snprintf(row + n, sizeof(row) - (size_t)n, ",");                 /* temp_c vacío */
    n += fmt_float(row + n, sizeof(row) - (size_t)n, temp_decoded,  4);
    n += fmt_float(row + n, sizeof(row) - (size_t)n, anomaly_score, 4);
    n += snprintf(row + n, sizeof(row) - (size_t)n, ",,\r\n");            /* rssi, snr vacíos */

    if (n <= 0 || (size_t)n >= sizeof(row) || (s_buf_len + (uint32_t)n) > SD_LOG_BUFFER_SIZE) {
        s_info.rows_dropped++;
        return SD_LOG_DROPPED;
    }
    if (s_buf_len == 0U) { s_buf_t0 = HAL_GetTick(); }
    memcpy(s_buf + s_buf_len, row, (size_t)n);
    s_buf_len += (uint32_t)n;
    s_buf_rows++;
    s_info.rows_pending = s_buf_rows;
    return SD_LOG_OK;
}

void SD_Logger_Task(uint32_t now_ms)
{
    switch (s_info.state) {
    case SD_STATE_READY: {
        /* 1) Vaciado por tamaño: solo múltiplos de sector (512 B). */
        if (s_buf_len >= 512U) {
            if (!flush_bytes(s_buf_len & ~511UL)) { enter_error(); break; }
        }
        /* 2) Vaciado por antigüedad: nada queda >5 s solo en RAM. */
        else if (s_buf_len > 0U && (now_ms - s_buf_t0) >= SD_LOG_FLUSH_PERIOD_MS) {
            if (!flush_bytes(s_buf_len)) { enter_error(); break; }
        }
        /* 3) f_sync periódico: actualiza FAT + entrada de directorio, de modo
         *    que un corte de energía pierde como máximo ~15 s de datos. */
        if (s_dirty_since_sync && (now_ms - s_last_sync) >= SD_LOG_SYNC_PERIOD_MS) {
            if (f_sync(&s_file) != FR_OK) { enter_error(); break; }
            s_dirty_since_sync = false;
            s_last_sync = now_ms;
        }
        s_info.rows_pending = s_buf_rows;
        break;
    }
    case SD_STATE_ERROR:
    case SD_STATE_NOT_MOUNTED:
        if ((now_ms - s_last_retry) >= SD_LOG_RETRY_PERIOD_MS) {
            s_last_retry = now_ms;
            if (!mount_and_open()) {
                s_info.state = SD_STATE_ERROR;
            }
        }
        break;
    default:
        break;
    }
}

void SD_Logger_Close(void)
{
    if (s_info.state == SD_STATE_READY && s_file_open) {
        (void)flush_bytes(s_buf_len);
        (void)f_close(&s_file);
        s_file_open = false;
    }
    (void)f_mount(NULL, SD_VOLUME, 0);
    s_info.state = SD_STATE_NOT_MOUNTED;
}

const SD_Logger_Info_t *SD_Logger_GetInfo(void)
{
    return &s_info;
}
