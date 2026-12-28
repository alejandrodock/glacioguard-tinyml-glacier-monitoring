/**
 ******************************************************************************
 * @file    main.c
 * @brief   GlacioGuard-Bolivia — Gateway Concentrador (NUCLEO-G431KB).
 *
 *  Arquitectura: super-loop cooperativo dirigido por eventos (sin RTOS).
 *
 *    ISR (EXTI0 DIO0) ──► bandera ──► LoRa_Task() ──► cola de paquetes
 *                                                        │
 *    process_packet():  Telemetry_Decode ► Autoencoder ► SD buffer ► OLED/UART
 *                                                        │
 *    SD_Logger_Task()  (vaciado diferido a FatFS, bus SPI arbitrado)
 *    OLED_Task()       (refresco I2C por IT, página a página)
 *    UART TX           (buffer circular + HAL_UART_Transmit_IT)
 *    IWDG              (refresco una vez por vuelta del lazo)
 *
 *  Relojes: HSI16 -> PLL (M=4, N=85, R=2) -> SYSCLK 170 MHz (Range1 Boost)
 *           AHB 170 MHz, APB1 85 MHz, APB2 85 MHz, I2C1 <- HSI16.
 *
 *  Consola USART2 (VCP, 115200 8N1):
 *    T=<epoch_unix>   sincroniza la hora (CSV con ISO-8601 UTC)
 *    S                imprime estadísticas
 ******************************************************************************
 */
#include "main.h"
#include "spi_bus.h"
#include "lora_sx1276.h"
#include "sd_logger.h"
#include "oled_display.h"
#include "telemetry_decoder.h"
#include "autoencoder_bridge.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

/* ---- Handles ------------------------------------------------------------ */
SPI_HandleTypeDef  hspi1;
#if GW_SD_USE_DEDICATED_SPI3
SPI_HandleTypeDef  hspi3;
#endif
I2C_HandleTypeDef  hi2c1;
UART_HandleTypeDef huart2;
#if GW_USE_IWDG
IWDG_HandleTypeDef hiwdg;
#endif

/* ---- Estado de aplicación ----------------------------------------------- */
static OLED_Status_t s_ui;
static bool          s_radio_ok = false;
static uint32_t      s_last_rx_tick = 0;
static uint32_t      s_frame_errors = 0;
static uint32_t      s_last_ui_render = 0;

/* ---- Reloj de pared (sincronizado por UART) ----------------------------- */
static volatile bool     s_time_synced = false;
static volatile uint32_t s_epoch_at_sync = 0;
static volatile uint32_t s_tick_at_sync = 0;

/* ---- UART TX no bloqueante ---------------------------------------------- */
static uint8_t           s_tx_buf[GW_UART_TX_BUF_SIZE];
static volatile uint16_t s_tx_head = 0, s_tx_tail = 0;
static volatile uint16_t s_tx_inflight = 0;

/* ---- UART RX (línea de comando) ----------------------------------------- */
static uint8_t           s_rx_byte;
static char              s_rx_line[32];
static volatile uint8_t  s_rx_len = 0;
static volatile bool     s_rx_line_ready = false;

/* ---- Prototipos --------------------------------------------------------- */
static void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_SPI1_Init(void);
#if GW_SD_USE_DEDICATED_SPI3
static void MX_SPI3_Init(void);
#endif
static void MX_I2C1_Init(void);
static void MX_USART2_UART_Init(void);
#if GW_USE_IWDG
static void MX_IWDG_Init(void);
#endif
static void process_packet(const LoRa_Packet_t *pkt);
static void update_ui(uint32_t now);
static void handle_console(void);
static void uart_kick_tx(void);

/* ========================================================================= */
int main(void)
{
    HAL_Init();
    SystemClock_Config();

    MX_GPIO_Init();
    MX_USART2_UART_Init();
    MX_SPI1_Init();
#if GW_SD_USE_DEDICATED_SPI3
    MX_SPI3_Init();
#endif
    MX_I2C1_Init();

    (void)HAL_UART_Receive_IT(&huart2, &s_rx_byte, 1);

    GW_Log("\r\n=== GlacioGuard-Bolivia Gateway (NUCLEO-G431KB) ===\r\n");
    GW_Log("LoRa %lu Hz, BW%u kHz, SF%u, CR4/%u, Pre%u, sync 0x%02X, CRC=ON, IQ=NORM, ACK=%s\r\n",
           (unsigned long)LORA_FREQUENCY_HZ, LORA_BW_KHZ, LORA_SPREADING_FACTOR,
           LORA_CODING_RATE_DENOM, LORA_PREAMBLE_LEN, LORA_SYNC_WORD,
           LORA_ACK_ENABLED ? "ON" : "OFF");

    SPI_Bus_Init();

    /* Orden de arranque: SD primero. Su secuencia de init (74 clocks con
     * CS alto a baja velocidad) se hace con el SX1276 todavía en reset/sin
     * configurar, minimizando cualquier interacción en el bus compartido. */
    (void)SD_Logger_Init();

    LoRa_Status_t ls = LoRa_Init();
    s_radio_ok = (ls == LORA_OK);
    GW_Log("SX1276: %s (RegVersion=0x%02X)\r\n",
           s_radio_ok ? "OK" : "NO ENCONTRADO", LoRa_ReadVersion());

    if (OLED_Init()) {
        GW_Log("OLED: OK (%s @0x%02X)\r\n",
               (OLED_CONTROLLER == OLED_CONTROLLER_SH1106) ? "SH1106" : "SSD1306",
               OLED_I2C_ADDR_7BIT);
    } else {
        GW_Log("OLED: no detectada (se continúa sin pantalla)\r\n");
    }

    Autoencoder_Init();
    if (Autoencoder_IsV2ModelLoaded()) {
        GW_Log("Autoencoder: 1D-CNN INT8 v0x%04X (4 franjas, 16->32) cargado\r\n",
               (unsigned)Autoencoder_V2ModelVersion());
    } else {
        GW_Log("Autoencoder: %s\r\n", Autoencoder_IsModelLoaded() ? "modelo v1 cargado"
                                                                  : "sin pesos (fallback latente)");
    }

    memset(&s_ui, 0, sizeof(s_ui));
    s_ui.radio_ok = s_radio_ok;
    s_ui.ai_model_loaded = Autoencoder_IsModelLoaded();

    /* EXTI habilitado al final: limpiar flancos pendientes de arranque/reset. */
    __HAL_GPIO_EXTI_CLEAR_IT(LORA_DIO0_Pin);
    NVIC_ClearPendingIRQ(LORA_DIO0_EXTI_IRQn);
    HAL_NVIC_SetPriority(LORA_DIO0_EXTI_IRQn, 2, 0);
    HAL_NVIC_EnableIRQ(LORA_DIO0_EXTI_IRQn);

#if GW_USE_IWDG
    MX_IWDG_Init();
#endif

    /* ---------------------------- Super-loop ----------------------------- */
    for (;;) {
        uint32_t now = HAL_GetTick();

        LoRa_Task();
        LoRa_Packet_t pkt;
        while (LoRa_GetPacket(&pkt)) {
            process_packet(&pkt);
        }
        LoRa_Supervise(now);

        SD_Logger_Task(now);
        update_ui(now);
        OLED_Task(now);
        handle_console();

#if GW_USE_IWDG
        (void)HAL_IWDG_Refresh(&hiwdg);
#endif
        /* Dormir hasta la próxima IRQ (SysTick 1 ms, EXTI, I2C, UART). */
        __WFI();
    }
}

/* ========================================================================= */
/*  Pipeline de procesamiento de una trama                                    */
/* ========================================================================= */
static void process_packet(const LoRa_Packet_t *pkt)
{
    char ts[24];
    char hex[2 * LORA_MAX_PAYLOAD + 1];
    GW_GetTimestamp(ts, sizeof(ts));

    for (uint8_t i = 0; i < pkt->len; i++) {
        static const char HX[] = "0123456789ABCDEF";
        hex[2 * i]     = HX[pkt->data[i] >> 4];
        hex[2 * i + 1] = HX[pkt->data[i] & 0x0F];
    }
    hex[2 * pkt->len] = '\0';

    float snr_db = (float)pkt->snr_x4 / 4.0f;

    /* Línea cruda: la consume tools_python/decoder.py (--serial / --uart-log). */
    GW_Log("RX,%s,%lu,%d,%.2f,%u,%s\r\n", ts, (unsigned long)pkt->rx_tick,
           pkt->rssi_dbm, (double)snr_db, pkt->len, hex);

    Telemetry_Frame_t f;
    Telemetry_Result_t r = Telemetry_Decode(pkt->data, pkt->len, &f);
    if (r != TLM_OK) {
        s_frame_errors++;
        GW_Log("ERR,%s,decode=%s\r\n", ts, Telemetry_ResultStr(r));
        return;
    }

    if (f.version == TLM_PROTO_VERSION_V2 && !pkt->crc_ok) {
        s_frame_errors++;
        GW_Log("ERR,%s,decode=NO_HW_CRC\r\n", ts);
        return;
    }

    uint32_t lost = Telemetry_UpdateLinkStats(f.node_id, f.seq);
    s_last_rx_tick = pkt->rx_tick;

    float temp_meas = f.sensor_fault ? NAN : f.temp_c;
    float temp_dec  = NAN;
    float score     = 0.0f;
    bool  alert     = false;

    if (f.version == TLM_PROTO_VERSION_V2) {
#if LORA_ACK_ENABLED
        /* Enviar confirmación v2 al nodo mientras su ventana RX está abierta. */
#if GW_USE_IWDG
        (void)HAL_IWDG_Refresh(&hiwdg);
#endif
        LoRa_Status_t ack_st = LoRa_SendAck(f.node_id, f.seq16);
#if GW_USE_IWDG
        (void)HAL_IWDG_Refresh(&hiwdg);
#endif
        GW_Log("ACK,%s,node=0x%04X,seq=%u,%s\r\n",
               ts, f.node_id, f.seq16, (ack_st == LORA_OK) ? "OK" : "ERR");
#endif
        temp_dec = f.temp_ae_valid ? f.temp_ae_c : NAN;
        score    = f.rmse_c;
        alert    = f.anomaly_v2 || f.sensor_fault;

        if (f.latent_v2_len == TLM_V2_LATENT_LEN) {
            GW_Log("LAT,%s,slot=%u(%s),z=[%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]\r\n",
                   ts, (unsigned)f.model_slot, Autoencoder_V2SlotName(f.model_slot),
                   (int)f.latent_v2[0],  (int)f.latent_v2[1],  (int)f.latent_v2[2],  (int)f.latent_v2[3],
                   (int)f.latent_v2[4],  (int)f.latent_v2[5],  (int)f.latent_v2[6],  (int)f.latent_v2[7],
                   (int)f.latent_v2[8],  (int)f.latent_v2[9],  (int)f.latent_v2[10], (int)f.latent_v2[11],
                   (int)f.latent_v2[12], (int)f.latent_v2[13], (int)f.latent_v2[14], (int)f.latent_v2[15]);

            float recon_win[32];
            uint8_t n_rec = Autoencoder_DecodeV2Window(f.model_slot, f.latent_v2,
                                                       f.latent_v2_len, recon_win, 32U);
            if (n_rec == 32U) {
                float gw_dec = recon_win[31];
                float w_min  = recon_win[0];
                float w_max  = recon_win[0];
                for (uint8_t i = 1U; i < 32U; i++) {
                    if (recon_win[i] < w_min) { w_min = recon_win[i]; }
                    if (recon_win[i] > w_max) { w_max = recon_win[i]; }
                }
                float diff_c = f.temp_ae_valid ? fabsf(gw_dec - f.temp_ae_c) : NAN;
                temp_dec = gw_dec;

                GW_Log("AI_DEC,%s,slot=%u,Traw=%.2f,Tnode=%.2f,Tgw=%.2f,diff=%.3f,"
                       "win=[%.2f..%.2f],RMSE=%.3f,thr=%.3f,%s\r\n",
                       ts, (unsigned)f.model_slot, (double)temp_meas,
                       (double)(f.temp_ae_valid ? f.temp_ae_c : NAN),
                       (double)gw_dec, (double)diff_c, (double)w_min, (double)w_max,
                       (double)score, (double)Autoencoder_V2ThresholdC(f.model_slot),
                       alert ? "ALERT" : "ok");
            }
        }

        float tbat_c = (f.tbat_cC == INT16_MIN) ? NAN : ((float)f.tbat_cC / 100.0f);
        GW_Log("DEC,%s,v2,node=0x%04X,seq=%u,lost=%lu,T=%.2f,Tdec=%.2f,RMSE=%.3f,"
               "Vbat=%u,Vsol=%u,Tbat=%.2f,slot=%u,solOff=%u,%s\r\n",
               ts, f.node_id, f.seq16, (unsigned long)lost,
               (double)temp_meas, (double)temp_dec, (double)score,
               (unsigned)f.vbat_mV, (unsigned)f.vsol_mV, (double)tbat_c,
               (unsigned)f.model_slot,
               (unsigned)((f.pwr_status & TLM_V2_PWR_SOLAR_OFF) != 0U),
               alert ? "ALERT" : "ok");
    } else {
        /* --- Edge AI v1: reconstrucción + anomalía en el gateway --- */
        if (f.latent_len > 0U) {
            GW_Log("LAT,%s,v1,n=%u,b=%u,z0=%.2f,zN=%.2f\r\n",
                   ts, (unsigned)f.latent_len, (unsigned)f.latent_bits,
                   (double)f.latent[0], (double)f.latent[f.latent_len - 1U]);
            temp_dec = Autoencoder_DecodeVector(f.latent, f.latent_len);
            score    = Autoencoder_ComputeAnomalyScore(f.latent, f.latent_len, temp_meas, temp_dec);
        }
        alert = (score >= AE_ANOMALY_THRESHOLD) || f.sensor_fault;

        GW_Log("DEC,%s,node=0x%04X,seq=%u,lost=%lu,T=%.4f,Tdec=%.4f,AS=%.3f,%s\r\n",
               ts, f.node_id, f.seq, (unsigned long)lost, (double)temp_meas, (double)temp_dec,
               (double)score, alert ? "ALERT" : "ok");
    }

    /* Sin modelo/reconstrucción, la "temperatura decodificada" registrada es la medida. */
    float temp_log = isnan(temp_dec) ? temp_meas : temp_dec;

    (void)SD_Logger_WriteRowEx(ts, f.node_id, f.seq16, temp_meas, temp_log, score,
                               pkt->rssi_dbm, snr_db);

    s_ui.has_data        = true;
    s_ui.node_id         = f.node_id;
    s_ui.seq             = f.seq16;
    s_ui.temp_c          = temp_log;
    s_ui.temp_is_decoded = !isnan(temp_dec);
    s_ui.sensor_fault    = f.sensor_fault;
    s_ui.anomaly_score   = score;
    s_ui.alert           = alert;
    s_ui.rssi_dbm        = pkt->rssi_dbm;
    s_ui.snr_db          = snr_db;
    s_last_ui_render     = 0;          /* forzar render inmediato */
}

static void update_ui(uint32_t now)
{
    if ((now - s_last_ui_render) < OLED_REFRESH_PERIOD_MS && s_last_ui_render != 0U) { return; }
    s_last_ui_render = now ? now : 1U;

    const LoRa_Stats_t     *ls = LoRa_GetStats();
    const SD_Logger_Info_t *si = SD_Logger_GetInfo();

    s_ui.radio_ok      = s_radio_ok || (ls->rx_ok > 0U);
    s_ui.rx_count      = ls->rx_ok;
    s_ui.err_count     = ls->rx_crc_err + s_frame_errors;
    s_ui.last_rx_age_s = s_ui.has_data ? (now - s_last_rx_tick) / 1000U : 0U;
    s_ui.sd_rows       = si->rows_written;
    s_ui.sd_state      = (si->state == SD_STATE_READY) ? OLED_SD_OK :
                         (si->state == SD_STATE_ERROR) ? OLED_SD_ERROR : OLED_SD_NOT_MOUNTED;

    /* Sin tramas durante GW_NO_RX_ALERT_MS -> alerta de enlace caído. */
    if (s_ui.has_data && (now - s_last_rx_tick) > GW_NO_RX_ALERT_MS) { s_ui.alert = true; }

    OLED_RenderStatus(&s_ui);
}

/* ========================================================================= */
/*  Consola UART                                                              */
/* ========================================================================= */
static void handle_console(void)
{
    if (!s_rx_line_ready) { return; }
    char line[sizeof(s_rx_line)];
    memcpy(line, s_rx_line, sizeof(line));
    s_rx_len = 0;
    s_rx_line_ready = false;

    if (line[0] == 'T' && line[1] == '=') {
        uint32_t epoch = (uint32_t)strtoul(&line[2], NULL, 10);
        if (epoch > 1700000000UL) {
            uint32_t primask = __get_PRIMASK();
            __disable_irq();
            s_epoch_at_sync = epoch;
            s_tick_at_sync  = HAL_GetTick();
            s_time_synced   = true;
            __set_PRIMASK(primask);
            char ts[24];
            GW_GetTimestamp(ts, sizeof(ts));
            GW_Log("TIME,OK,%s\r\n", ts);
        } else {
            GW_Log("TIME,ERR\r\n");
        }
    } else if (line[0] == 'S') {
        const LoRa_Stats_t     *ls = LoRa_GetStats();
        const SD_Logger_Info_t *si = SD_Logger_GetInfo();
        GW_Log("STAT,rx=%lu,crc=%lu,nocrc=%lu,ovf=%lu,reinit=%lu,ack_ok=%lu,ack_err=%lu,frame_err=%lu,"
               "sd=%d,file=%s,rows=%lu,pend=%lu,drop=%lu,sd_err=%lu\r\n",
               (unsigned long)ls->rx_ok, (unsigned long)ls->rx_crc_err,
               (unsigned long)ls->rx_no_crc, (unsigned long)ls->queue_overflow,
               (unsigned long)ls->radio_reinit, (unsigned long)ls->tx_ack_ok,
               (unsigned long)ls->tx_ack_err, (unsigned long)s_frame_errors,
               (int)si->state, si->filename, (unsigned long)si->rows_written,
               (unsigned long)si->rows_pending, (unsigned long)si->rows_dropped,
               (unsigned long)si->write_errors);
    }
}

/* ========================================================================= */
/*  Servicios de sistema                                                      */
/* ========================================================================= */
void GW_Log(const char *fmt, ...)
{
    char tmp[200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) { return; }
    if ((size_t)n >= sizeof(tmp)) { n = (int)sizeof(tmp) - 1; }

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    for (int i = 0; i < n; i++) {
        uint16_t next = (uint16_t)((s_tx_head + 1U) % GW_UART_TX_BUF_SIZE);
        if (next == s_tx_tail) { break; }          /* lleno: se descarta el resto */
        s_tx_buf[s_tx_head] = (uint8_t)tmp[i];
        s_tx_head = next;
    }
    __set_PRIMASK(primask);
    uart_kick_tx();
}

static void uart_kick_tx(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_tx_inflight == 0U && s_tx_head != s_tx_tail) {
        /* Tramo contiguo hasta el head o hasta el final del buffer. */
        uint16_t len = (s_tx_head > s_tx_tail) ? (uint16_t)(s_tx_head - s_tx_tail)
                                               : (uint16_t)(GW_UART_TX_BUF_SIZE - s_tx_tail);
        s_tx_inflight = len;
        if (HAL_UART_Transmit_IT(&huart2, &s_tx_buf[s_tx_tail], len) != HAL_OK) {
            s_tx_inflight = 0;
        }
    }
    __set_PRIMASK(primask);
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart != &huart2) { return; }
    s_tx_tail = (uint16_t)((s_tx_tail + s_tx_inflight) % GW_UART_TX_BUF_SIZE);
    s_tx_inflight = 0;
    uart_kick_tx();
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart != &huart2) { return; }
    char c = (char)s_rx_byte;
    if (!s_rx_line_ready) {
        if (c == '\r' || c == '\n') {
            if (s_rx_len > 0U) { s_rx_line[s_rx_len] = '\0'; s_rx_line_ready = true; }
        } else if (s_rx_len < sizeof(s_rx_line) - 1U) {
            s_rx_line[s_rx_len++] = c;
        }
    }
    (void)HAL_UART_Receive_IT(&huart2, &s_rx_byte, 1);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart != &huart2) { return; }
    /* Overrun/ruido en RX: HAL aborta solo la recepción; la TX en curso
     * continúa y completará con HAL_UART_TxCpltCallback. Solo rearmar RX. */
    (void)HAL_UART_Receive_IT(&huart2, &s_rx_byte, 1);
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == LORA_DIO0_Pin) {
        LoRa_OnDio0Irq();
    }
}

bool GW_IsTimeSynced(void) { return s_time_synced; }

/* Conversión epoch -> fecha civil (algoritmo de H. Hinnant, días desde 1970). */
static void epoch_to_civil(uint32_t epoch, int *y, unsigned *mo, unsigned *d,
                           unsigned *h, unsigned *mi, unsigned *s)
{
    uint32_t days = epoch / 86400U, rem = epoch % 86400U;
    *h = rem / 3600U; *mi = (rem % 3600U) / 60U; *s = rem % 60U;

    int32_t z = (int32_t)days + 719468;
    int32_t era = z / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097);
    uint32_t yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int32_t yy = (int32_t)yoe + era * 400;
    uint32_t doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    uint32_t mp = (5U * doy + 2U) / 153U;
    *d  = doy - (153U * mp + 2U) / 5U + 1U;
    *mo = (mp < 10U) ? mp + 3U : mp - 9U;
    *y  = (int)(yy + ((*mo <= 2U) ? 1 : 0));
}

void GW_GetTimestamp(char *buf, uint32_t len)
{
    uint32_t now = HAL_GetTick();
    if (s_time_synced) {
        uint32_t epoch = s_epoch_at_sync + (now - s_tick_at_sync) / 1000U;
        int y; unsigned mo, d, h, mi, s;
        epoch_to_civil(epoch, &y, &mo, &d, &h, &mi, &s);
        (void)snprintf(buf, len, "%04d-%02u-%02uT%02u:%02u:%02uZ", y, mo, d, h, mi, s);
    } else {
        (void)snprintf(buf, len, "UP+%06lu.%03lu",
                       (unsigned long)(now / 1000U), (unsigned long)(now % 1000U));
    }
}

uint32_t GW_GetFatTime(void)
{
    if (!s_time_synced) {
        return ((uint32_t)(2026 - 1980) << 25) | (1U << 21) | (1U << 16);  /* 2026-01-01 */
    }
    uint32_t epoch = s_epoch_at_sync + (HAL_GetTick() - s_tick_at_sync) / 1000U;
    int y; unsigned mo, d, h, mi, s;
    epoch_to_civil(epoch, &y, &mo, &d, &h, &mi, &s);
    return ((uint32_t)(y - 1980) << 25) | ((uint32_t)mo << 21) | ((uint32_t)d << 16) |
           ((uint32_t)h << 11) | ((uint32_t)mi << 5) | ((uint32_t)s / 2U);
}

/* ========================================================================= */
/*  Inicialización de periféricos                                             */
/* ========================================================================= */
static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef       osc = {0};
    RCC_ClkInitTypeDef       clk = {0};
    RCC_PeriphCLKInitTypeDef pclk = {0};

    HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

    osc.OscillatorType      = RCC_OSCILLATORTYPE_HSI | RCC_OSCILLATORTYPE_LSI;
    osc.HSIState            = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.LSIState            = RCC_LSI_ON;            /* reloj del IWDG */
    osc.PLL.PLLState        = RCC_PLL_ON;
    osc.PLL.PLLSource       = RCC_PLLSOURCE_HSI;
    osc.PLL.PLLM            = RCC_PLLM_DIV4;         /* 16/4  = 4 MHz   */
    osc.PLL.PLLN            = 85;                    /* 4*85  = 340 MHz */
    osc.PLL.PLLP            = RCC_PLLP_DIV2;
    osc.PLL.PLLQ            = RCC_PLLQ_DIV2;
    osc.PLL.PLLR            = RCC_PLLR_DIV2;         /* 340/2 = 170 MHz */
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) { Error_Handler(); }

    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;              /* 85 MHz */
    clk.APB2CLKDivider = RCC_HCLK_DIV2;              /* 85 MHz -> SPI1 /256 = 332 kHz */
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_4) != HAL_OK) { Error_Handler(); }

    pclk.PeriphClockSelection = RCC_PERIPHCLK_USART2 | RCC_PERIPHCLK_I2C1;
    pclk.Usart2ClockSelection = RCC_USART2CLKSOURCE_PCLK1;
    pclk.I2c1ClockSelection   = RCC_I2C1CLKSOURCE_HSI;   /* timing fijo independiente de SYSCLK */
    if (HAL_RCCEx_PeriphCLKConfig(&pclk) != HAL_OK) { Error_Handler(); }
}

static void MX_GPIO_Init(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* Niveles seguros ANTES de configurar como salida (sin glitches en CS). */
    HAL_GPIO_WritePin(LORA_NSS_GPIO_Port, LORA_NSS_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(SD_CS_GPIO_Port,    SD_CS_Pin,    GPIO_PIN_SET);
    HAL_GPIO_WritePin(LORA_RST_GPIO_Port, LORA_RST_Pin, GPIO_PIN_SET);

    /* CS LoRa y CS SD: push-pull, pull-up para el intervalo de reset. */
    g.Pin   = LORA_NSS_Pin;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(LORA_NSS_GPIO_Port, &g);

    g.Pin = SD_CS_Pin;
    HAL_GPIO_Init(SD_CS_GPIO_Port, &g);

    /* NRESET SX1276: open-drain (el datasheet exige Hi-Z, no '1' forzado). */
    g.Pin   = LORA_RST_Pin;
    g.Mode  = GPIO_MODE_OUTPUT_OD;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LORA_RST_GPIO_Port, &g);

    /* DIO0: EXTI flanco ascendente (RxDone se activa en alto). */
    g.Pin  = LORA_DIO0_Pin;
    g.Mode = GPIO_MODE_IT_RISING;
    g.Pull = GPIO_PULLDOWN;
    HAL_GPIO_Init(LORA_DIO0_GPIO_Port, &g);
    /* NVIC se habilita en main() después de LoRa_Init(). */
}

static void MX_SPI1_Init(void)
{
    hspi1.Instance               = SPI1;
    hspi1.Init.Mode              = SPI_MODE_MASTER;
    hspi1.Init.Direction         = SPI_DIRECTION_2LINES;
    hspi1.Init.DataSize          = SPI_DATASIZE_8BIT;
    hspi1.Init.CLKPolarity       = SPI_POLARITY_LOW;     /* modo 0: SX1276 y SD */
    hspi1.Init.CLKPhase          = SPI_PHASE_1EDGE;
    hspi1.Init.NSS               = SPI_NSS_SOFT;
    hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_256;
    hspi1.Init.FirstBit          = SPI_FIRSTBIT_MSB;
    hspi1.Init.TIMode            = SPI_TIMODE_DISABLE;
    hspi1.Init.CRCCalculation    = SPI_CRCCALCULATION_DISABLE;
    hspi1.Init.CRCPolynomial     = 7;
    hspi1.Init.CRCLength         = SPI_CRC_LENGTH_DATASIZE;
    hspi1.Init.NSSPMode          = SPI_NSS_PULSE_DISABLE;
    if (HAL_SPI_Init(&hspi1) != HAL_OK) { Error_Handler(); }
}

#if GW_SD_USE_DEDICATED_SPI3
static void MX_SPI3_Init(void)
{
    hspi3 = hspi1;                   /* misma configuración */
    hspi3.Instance = SPI3;
    hspi3.State    = HAL_SPI_STATE_RESET;
    if (HAL_SPI_Init(&hspi3) != HAL_OK) { Error_Handler(); }
}
#endif

static void MX_I2C1_Init(void)
{
    hi2c1.Instance              = I2C1;
    hi2c1.Init.Timing           = 0x10320309;   /* 400 kHz @ I2CCLK = HSI16 (RM0440) */
    hi2c1.Init.OwnAddress1      = 0;
    hi2c1.Init.AddressingMode   = I2C_ADDRESSINGMODE_7BIT;
    hi2c1.Init.DualAddressMode  = I2C_DUALADDRESS_DISABLE;
    hi2c1.Init.OwnAddress2      = 0;
    hi2c1.Init.OwnAddress2Masks = I2C_OA2_NOMASK;
    hi2c1.Init.GeneralCallMode  = I2C_GENERALCALL_DISABLE;
    hi2c1.Init.NoStretchMode    = I2C_NOSTRETCH_DISABLE;
    if (HAL_I2C_Init(&hi2c1) != HAL_OK) { Error_Handler(); }
    if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK) { Error_Handler(); }
    if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK) { Error_Handler(); }
}

static void MX_USART2_UART_Init(void)
{
    huart2.Instance                    = USART2;
    huart2.Init.BaudRate               = GW_UART_BAUD;
    huart2.Init.WordLength             = UART_WORDLENGTH_8B;
    huart2.Init.StopBits               = UART_STOPBITS_1;
    huart2.Init.Parity                 = UART_PARITY_NONE;
    huart2.Init.Mode                   = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl              = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling           = UART_OVERSAMPLING_16;
    huart2.Init.OneBitSampling         = UART_ONE_BIT_SAMPLE_DISABLE;
    huart2.Init.ClockPrescaler         = UART_PRESCALER_DIV1;
    huart2.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;
    if (HAL_UART_Init(&huart2) != HAL_OK) { Error_Handler(); }
}

#if GW_USE_IWDG
static void MX_IWDG_Init(void)
{
    hiwdg.Instance       = IWDG;
    hiwdg.Init.Prescaler = IWDG_PRESCALER_64;      /* 32 kHz / 64 = 500 Hz */
    hiwdg.Init.Window    = IWDG_WINDOW_DISABLE;
    hiwdg.Init.Reload    = GW_IWDG_RELOAD;          /* 2000 / 500 Hz = 4 s  */
    if (HAL_IWDG_Init(&hiwdg) != HAL_OK) { Error_Handler(); }
}
#endif

void Error_Handler(void)
{
    __disable_irq();
    for (;;) {
        /* El IWDG (si está activo) reiniciará el sistema. */
    }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file; (void)line;
}
#endif
