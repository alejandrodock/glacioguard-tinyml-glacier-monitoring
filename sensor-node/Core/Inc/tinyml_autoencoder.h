/**
 ******************************************************************************
 * @file    tinyml_autoencoder.h
 * @brief   Motor de inferencia INT8 (C puro, sin dependencias) para 4 modelos
 *          Autoencoder 1D-CNN en intervalo de 24 horas (La Paz / Charquini)
 *          + calibración térmica del DS18B20.
 ******************************************************************************
 */
#ifndef GG_TINYML_AUTOENCODER_H
#define GG_TINYML_AUTOENCODER_H

#ifdef __cplusplus
extern "C" {
#endif

#include "main.h"

#define TINYML_LATENT_MAX    16U
#define TINYML_NUM_MODELS    4U

/* Calibración por sensor (baño de hielo 0 °C + punto de referencia). */
#ifndef GG_CAL_GAIN
#define GG_CAL_GAIN          1.0000f
#endif
#ifndef GG_CAL_OFFSET_C
#define GG_CAL_OFFSET_C      0.000f
#endif

typedef struct {
    uint8_t     model_slot;               /* 0..3 (00h, 06h, 12h, 18h BOT)       */
    const char *model_name;               /* nombre descriptivo de la franja     */
    float       denoised_c;               /* reconstrucción AE de última muestra */
    float       rmse_c;                   /* RMSE de reconstrucción (°C)         */
    float       threshold_c;              /* umbral p99.5 del modelo activo (°C) */
    bool        anomaly;                  /* rmse_c > threshold_c                */
    bool        warmup;                   /* ventana de 32 muestras aún llenando */
    int8_t      latent[TINYML_LATENT_MAX];/* código comprimido (16 B)            */
    uint8_t     latent_len;
    uint32_t    cycles;                   /* ciclos CPU de la inferencia         */
} TinyML_Result_t;

/** @brief Reinicia la ventana deslizante (se llama una vez en el arranque). */
void TinyML_Init(void);

/** @brief Aplica la calibración lineal del sensor. */
float TinyML_Calibrate(float raw_c);

/** @brief Inserta una muestra calibrada (°C) en la ventana de la franja `slot` (0..3). */
void TinyML_PushSampleSlot(uint8_t slot, float temp_c);

/** @brief Alias de compatibilidad: inserta en la franja 0. */
void TinyML_PushSample(float temp_c);

/** @brief Ejecuta el modelo especializado de la franja `slot` (0..3). */
void TinyML_InferSlot(uint8_t slot, TinyML_Result_t *out);

/** @brief Alias de compatibilidad: ejecuta el modelo 0. */
void TinyML_Infer(TinyML_Result_t *out);

#ifdef __cplusplus
}
#endif

#endif /* GG_TINYML_AUTOENCODER_H */
