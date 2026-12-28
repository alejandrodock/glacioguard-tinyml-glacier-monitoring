/**
 ******************************************************************************
 * @file    oled_display.c
 * @brief   Driver OLED SSD1306/SH1106 por I2C1 con transferencias IT.
 ******************************************************************************
 */
#include "oled_display.h"
#include "main.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define OLED_ADDR          (OLED_I2C_ADDR_7BIT << 1)
#define CTRL_CMD           0x00      /* Co=0, D/C#=0 */
#define CTRL_DATA          0x40      /* Co=0, D/C#=1 */
#define OLED_PAGES         (OLED_HEIGHT / 8U)

#if OLED_CONTROLLER == OLED_CONTROLLER_SH1106
#define COL_OFFSET 2U
#else
#define COL_OFFSET 0U
#endif

/* ---- Fuente 5x7 ASCII 0x20..0x7E (+0x7F = símbolo de grado) ------------- */
static const uint8_t FONT5X7[][5] = {
    {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x08,0x2A,0x1C,0x2A,0x08},{0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
    {0x00,0x01,0x02,0x04,0x00},{0x20,0x54,0x54,0x54,0x78},{0x7F,0x48,0x44,0x44,0x38},{0x38,0x44,0x44,0x44,0x20},
    {0x38,0x44,0x44,0x48,0x7F},{0x38,0x54,0x54,0x54,0x18},{0x08,0x7E,0x09,0x01,0x02},{0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78},{0x00,0x44,0x7D,0x40,0x00},{0x20,0x40,0x44,0x3D,0x00},{0x7F,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7F,0x40,0x00},{0x7C,0x04,0x18,0x04,0x78},{0x7C,0x08,0x04,0x04,0x78},{0x38,0x44,0x44,0x44,0x38},
    {0x7C,0x14,0x14,0x14,0x08},{0x08,0x14,0x14,0x18,0x7C},{0x7C,0x08,0x04,0x04,0x08},{0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20},{0x3C,0x40,0x40,0x20,0x7C},{0x1C,0x20,0x40,0x20,0x1C},{0x3C,0x40,0x30,0x40,0x3C},
    {0x44,0x28,0x10,0x28,0x44},{0x0C,0x50,0x50,0x50,0x3C},{0x44,0x64,0x54,0x4C,0x44},{0x00,0x08,0x36,0x41,0x00},
    {0x00,0x00,0x7F,0x00,0x00},{0x00,0x41,0x36,0x08,0x00},{0x10,0x08,0x08,0x10,0x08},{0x00,0x06,0x09,0x09,0x06},
};
#define DEG_CHAR "\x7F"

/* ---- Secuencias de inicialización --------------------------------------- */
#if OLED_CONTROLLER == OLED_CONTROLLER_SH1106
static const uint8_t INIT_SEQ[] = {
    0xAE,             /* display OFF                        */
    0xD5, 0x80,       /* clock divide / osc freq            */
    0xA8, 0x3F,       /* multiplex 1/64                     */
    0xD3, 0x00,       /* display offset                     */
    0x40,             /* start line 0                       */
    0xAD, 0x8B,       /* DC-DC ON (SH1106)                  */
    0xA1,             /* segment remap                      */
    0xC8,             /* COM scan descendente               */
    0xDA, 0x12,       /* COM pins alternativos              */
    0x81, 0x80,       /* contraste                          */
    0xD9, 0x22,       /* pre-charge                         */
    0xDB, 0x35,       /* VCOMH                              */
    0xA4,             /* mostrar RAM                        */
    0xA6,             /* normal (no invertido)              */
    0xAF,             /* display ON                         */
};
#else
static const uint8_t INIT_SEQ[] = {
    0xAE,             /* display OFF                        */
    0xD5, 0x80,       /* clock divide / osc freq            */
    0xA8, 0x3F,       /* multiplex 1/64                     */
    0xD3, 0x00,       /* display offset                     */
    0x40,             /* start line 0                       */
    0x8D, 0x14,       /* charge pump ON                     */
    0x20, 0x02,       /* modo de direccionamiento por página */
    0xA1,             /* segment remap                      */
    0xC8,             /* COM scan descendente               */
    0xDA, 0x12,       /* COM pins alternativos              */
    0x81, 0xCF,       /* contraste                          */
    0xD9, 0xF1,       /* pre-charge                         */
    0xDB, 0x40,       /* VCOMH                              */
    0x2E,             /* desactivar scroll                  */
    0xA4,             /* mostrar RAM                        */
    0xA6,             /* normal                             */
    0xAF,             /* display ON                         */
};
#endif

/* ---- Estado ------------------------------------------------------------- */
typedef enum { TX_IDLE = 0, TX_CMD, TX_DATA } TxState_t;

static uint8_t   s_back[OLED_PAGES][OLED_WIDTH];
static uint8_t   s_front[OLED_PAGES][OLED_WIDTH];
static uint8_t   s_page_cmd[3];
static bool      s_present = false;
static bool      s_dirty = false;
static volatile bool s_xfer_done = true;
static volatile bool s_xfer_err  = false;
static TxState_t s_state = TX_IDLE;
static uint8_t   s_page = 0;
static uint32_t  s_last_refresh = 0;
static uint32_t  s_xfer_start = 0;

/* ---- Callbacks HAL (contexto ISR) --------------------------------------- */
void HAL_I2C_MemTxCpltCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c == &hi2c1) { s_xfer_done = true; }
}

void HAL_I2C_ErrorCallback(I2C_HandleTypeDef *hi2c)
{
    if (hi2c == &hi2c1) { s_xfer_err = true; s_xfer_done = true; }
}

/* ---- Init --------------------------------------------------------------- */
bool OLED_Init(void)
{
    s_present = (HAL_I2C_IsDeviceReady(&hi2c1, OLED_ADDR, 3, 10) == HAL_OK);
    if (!s_present) { return false; }

    /* Arranque: transferencia bloqueante única (~1 ms a 400 kHz). */
    if (HAL_I2C_Mem_Write(&hi2c1, OLED_ADDR, CTRL_CMD, I2C_MEMADD_SIZE_8BIT,
                          (uint8_t *)INIT_SEQ, sizeof(INIT_SEQ), 50) != HAL_OK) {
        s_present = false;
        return false;
    }
    OLED_Clear();
    s_dirty = true;
    return true;
}

bool OLED_IsPresent(void) { return s_present; }

/* ---- Dibujo ------------------------------------------------------------- */
void OLED_Clear(void)
{
    memset(s_back, 0, sizeof(s_back));
}

void OLED_SetPixel(uint8_t x, uint8_t y, bool on)
{
    if (x >= OLED_WIDTH || y >= OLED_HEIGHT) { return; }
    if (on) { s_back[y >> 3][x] |=  (uint8_t)(1U << (y & 7U)); }
    else    { s_back[y >> 3][x] &= (uint8_t)~(1U << (y & 7U)); }
}

void OLED_FillRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, bool on)
{
    for (uint8_t j = 0; j < h; j++) {
        for (uint8_t i = 0; i < w; i++) { OLED_SetPixel((uint8_t)(x + i), (uint8_t)(y + j), on); }
    }
}

static void draw_char(uint8_t x, uint8_t y, char c, uint8_t scale, bool invert)
{
    if ((uint8_t)c < 0x20 || (uint8_t)c > 0x7F) { c = '?'; }
    const uint8_t *g = FONT5X7[(uint8_t)c - 0x20];
    for (uint8_t col = 0; col < 6; col++) {             /* 5 columnas + 1 espacio */
        uint8_t bits = (col < 5) ? g[col] : 0x00;
        for (uint8_t row = 0; row < 8; row++) {
            bool on = ((bits >> row) & 1U) != 0;
            if (invert) { on = !on; }
            for (uint8_t sx = 0; sx < scale; sx++) {
                for (uint8_t sy = 0; sy < scale; sy++) {
                    OLED_SetPixel((uint8_t)(x + col * scale + sx), (uint8_t)(y + row * scale + sy), on);
                }
            }
        }
    }
}

void OLED_DrawString(uint8_t x, uint8_t y, const char *s, uint8_t scale, bool invert)
{
    if (scale == 0U) { scale = 1U; }
    while (*s && x <= (OLED_WIDTH - 6U * scale)) {
        draw_char(x, y, *s++, scale, invert);
        x = (uint8_t)(x + 6U * scale);
    }
}

/* ---- Pantalla de estado -------------------------------------------------
 *  y=0   [GlacioGuard GW  RX:123]   (cabecera invertida)
 *  y=10  N:0x0001 #45     -98dBm
 *  y=20  -3.25°C          (fuente x2)    AE/RAW
 *  y=38  AS:0.42  OK  |  !! ALERTA !!
 *  y=48  SD:OK 1234  SNR:7.5
 *  y=56  t:12s E:3  AI:ON
 * ------------------------------------------------------------------------ */
void OLED_RenderStatus(const OLED_Status_t *st)
{
    char line[24];
    OLED_Clear();

    OLED_FillRect(0, 0, OLED_WIDTH, 9, true);
    (void)snprintf(line, sizeof(line), "GlacioGuard RX:%lu", (unsigned long)st->rx_count);
    OLED_DrawString(1, 1, line, 1, true);

    if (!st->radio_ok) {
        OLED_DrawString(0, 20, "RADIO", 2, false);
        OLED_DrawString(0, 38, "SX1276 NO RESPONDE", 1, false);
    } else if (!st->has_data) {
        OLED_DrawString(0, 20, "Esperando", 1, false);
        OLED_DrawString(0, 30, "tramas LoRa...", 1, false);
    } else {
        (void)snprintf(line, sizeof(line), "N:0x%04X #%u", st->node_id, st->seq);
        OLED_DrawString(0, 11, line, 1, false);
        (void)snprintf(line, sizeof(line), "%ddBm", st->rssi_dbm);
        OLED_DrawString((uint8_t)(OLED_WIDTH - 6U * strlen(line)), 11, line, 1, false);

        if (st->sensor_fault || isnan(st->temp_c)) {
            OLED_DrawString(0, 21, "T:ERR", 2, false);
        } else {
            (void)snprintf(line, sizeof(line), "%.2f" DEG_CHAR "C", (double)st->temp_c);
            OLED_DrawString(0, 21, line, 2, false);
        }
        OLED_DrawString(110, 21, st->temp_is_decoded ? "AE" : "RW", 1, false);

        if (st->alert) {
            /* Parpadeo a 1 Hz para la alerta. */
            bool blink = ((HAL_GetTick() / 500U) & 1U) != 0;
            (void)snprintf(line, sizeof(line), "AS:%.2f ALERTA", (double)st->anomaly_score);
            OLED_DrawString(0, 39, line, 1, blink);
        } else {
            (void)snprintf(line, sizeof(line), "AS:%.2f  OK", (double)st->anomaly_score);
            OLED_DrawString(0, 39, line, 1, false);
        }
    }

    const char *sd = (st->sd_state == OLED_SD_OK) ? "OK" :
                     (st->sd_state == OLED_SD_ERROR) ? "ERR" : "--";
    (void)snprintf(line, sizeof(line), "SD:%s %lu", sd, (unsigned long)st->sd_rows);
    OLED_DrawString(0, 48, line, 1, false);
    if (st->has_data) {
        (void)snprintf(line, sizeof(line), "%.1fdB", (double)st->snr_db);
        OLED_DrawString((uint8_t)(OLED_WIDTH - 6U * strlen(line)), 48, line, 1, false);
    }

    if (st->has_data) {
        (void)snprintf(line, sizeof(line), "t:%lus E:%lu AI:%s",
                       (unsigned long)st->last_rx_age_s, (unsigned long)st->err_count,
                       st->ai_model_loaded ? "ON" : "--");
    } else {
        (void)snprintf(line, sizeof(line), "E:%lu AI:%s", (unsigned long)st->err_count,
                       st->ai_model_loaded ? "ON" : "--");
    }
    OLED_DrawString(0, 56, line, 1, false);

    s_dirty = true;
}

/* ---- Máquina de estados de transmisión ---------------------------------- */
static void i2c_recover(void)
{
    (void)HAL_I2C_DeInit(&hi2c1);
    (void)HAL_I2C_Init(&hi2c1);
    s_state = TX_IDLE;
    s_xfer_done = true;
    s_xfer_err = false;
}

void OLED_Task(uint32_t now_ms)
{
    if (!s_present) { return; }

    if (s_state != TX_IDLE) {
        if (!s_xfer_done) {
            if ((now_ms - s_xfer_start) > OLED_I2C_TIMEOUT_MS) { i2c_recover(); }
            return;
        }
        if (s_xfer_err) { i2c_recover(); return; }
    }

    switch (s_state) {
    case TX_IDLE:
        if (!s_dirty || (now_ms - s_last_refresh) < OLED_REFRESH_PERIOD_MS) { return; }
        memcpy(s_front, s_back, sizeof(s_front));
        s_dirty = false;
        s_last_refresh = now_ms;
        s_page = 0;
        /* fallthrough */
    case TX_DATA:
        if (s_state == TX_DATA && ++s_page >= OLED_PAGES) { s_state = TX_IDLE; return; }
        s_page_cmd[0] = (uint8_t)(0xB0 | s_page);                       /* página    */
        s_page_cmd[1] = (uint8_t)(0x00 | (COL_OFFSET & 0x0F));          /* col. low  */
        s_page_cmd[2] = (uint8_t)(0x10 | (COL_OFFSET >> 4));            /* col. high */
        s_xfer_done = false;
        s_xfer_start = now_ms;
        if (HAL_I2C_Mem_Write_IT(&hi2c1, OLED_ADDR, CTRL_CMD, I2C_MEMADD_SIZE_8BIT,
                                 s_page_cmd, 3) != HAL_OK) { i2c_recover(); return; }
        s_state = TX_CMD;
        break;

    case TX_CMD:
        s_xfer_done = false;
        s_xfer_start = now_ms;
        if (HAL_I2C_Mem_Write_IT(&hi2c1, OLED_ADDR, CTRL_DATA, I2C_MEMADD_SIZE_8BIT,
                                 s_front[s_page], OLED_WIDTH) != HAL_OK) { i2c_recover(); return; }
        s_state = TX_DATA;
        break;
    }
}
