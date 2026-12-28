/**
 ******************************************************************************
 * @file    oled_display.h
 * @brief   OLED 128x64 I2C (SSD1306 0.96" / SH1106 1.3") con refresco por
 *          interrupción (máquina de estados por página, sin bloqueo).
 *
 *  Doble buffer: el lazo principal dibuja en el back-buffer; al iniciar un
 *  refresco se copia al front-buffer, que se transmite página a página con
 *  HAL_I2C_Mem_Write_IT (8 páginas x [3 B comando + 128 B datos]).
 *  Funciona igual en SSD1306 y SH1106 (este último no soporta modo de
 *  direccionamiento horizontal y tiene offset de 2 columnas).
 ******************************************************************************
 */
#ifndef OLED_DISPLAY_H
#define OLED_DISPLAY_H

#include <stdint.h>
#include <stdbool.h>

#define OLED_WIDTH   128U
#define OLED_HEIGHT  64U

typedef enum {
    OLED_SD_NOT_MOUNTED = 0,
    OLED_SD_OK,
    OLED_SD_ERROR,
} OLED_SdState_t;

/** Estado mostrado en pantalla. */
typedef struct {
    bool           has_data;        /* se ha recibido al menos una trama válida */
    uint16_t       node_id;
    uint16_t       seq;
    float          temp_c;          /* temperatura (medida o reconstruida)      */
    bool           temp_is_decoded; /* true si proviene del autoencoder         */
    bool           sensor_fault;
    float          anomaly_score;
    bool           alert;
    OLED_SdState_t sd_state;
    uint32_t       sd_rows;
    int16_t        rssi_dbm;
    float          snr_db;
    uint32_t       rx_count;
    uint32_t       err_count;       /* CRC LoRa + CRC/formato de trama          */
    uint32_t       last_rx_age_s;
    bool           radio_ok;
    bool           ai_model_loaded;
} OLED_Status_t;

bool OLED_Init(void);                       /* secuencia de init (bloqueante, solo arranque) */
bool OLED_IsPresent(void);

/* Primitivas de dibujo (sobre el back-buffer) */
void OLED_Clear(void);
void OLED_SetPixel(uint8_t x, uint8_t y, bool on);
void OLED_FillRect(uint8_t x, uint8_t y, uint8_t w, uint8_t h, bool on);
void OLED_DrawString(uint8_t x, uint8_t y, const char *s, uint8_t scale, bool invert);

/** Renderiza la pantalla de estado completa y marca el buffer para refresco. */
void OLED_RenderStatus(const OLED_Status_t *st);

/** Máquina de estados de transmisión; llamar en cada vuelta del lazo. */
void OLED_Task(uint32_t now_ms);

#endif /* OLED_DISPLAY_H */
