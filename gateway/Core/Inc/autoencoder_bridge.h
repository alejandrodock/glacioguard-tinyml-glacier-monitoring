/**
 ******************************************************************************
 * @file    autoencoder_bridge.h
 * @brief   Interfaz Edge AI: reconstrucción desde el vector latente enviado por
 *          el nodo y cálculo del Anomaly Score.
 *
 *  El backend actual es un decoder MLP en C puro (autoencoder_weights.h).
 *  Para migrar a TensorFlow Lite Micro basta con reimplementar
 *  Autoencoder_Reconstruct() manteniendo esta API (el resto del firmware no
 *  cambia). Nota: TFLM requiere compilar en C++ (.cc) y ~20-40 KB de flash.
 ******************************************************************************
 */
#ifndef AUTOENCODER_BRIDGE_H
#define AUTOENCODER_BRIDGE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void     Autoencoder_Init(void);
bool     Autoencoder_IsModelLoaded(void);
bool     Autoencoder_IsV2ModelLoaded(void);
uint16_t Autoencoder_V2ModelVersion(void);

/**
 * Decoder 1D-CNN INT8 bit-exacto para tramas v2 (nodo rev K):
 * toma el vector latente int8[16] (8x2) de la franja `slot` (0..3) y reconstruye
 * las 32 muestras térmicas en °C en `out_window_c`.
 * @return 32 si tuvo éxito, 0 si parámetros inválidos.
 */
uint8_t Autoencoder_DecodeV2Window(uint8_t slot, const int8_t *latent_i8, uint8_t len,
                                   float *out_window_c, uint8_t out_len);

/** Devuelve la muestra más reciente reconstruida (°C) o NAN en caso de error. */
float Autoencoder_DecodeV2(uint8_t slot, const int8_t *latent_i8, uint8_t len);

/** Metadatos de la franja diaria v2 (0..3). */
const char *Autoencoder_V2SlotName(uint8_t slot);
float       Autoencoder_V2ThresholdC(uint8_t slot);

/**
 * Reconstruye la ventana térmica completa (protocolo v1 / MLP legacy).
 * @return número de muestras escritas en out (0 si no hay modelo o error).
 */
uint8_t Autoencoder_Reconstruct(const float *latent_vector, uint8_t vector_len,
                                float *out, uint8_t out_len);

/**
 * Stub de integración solicitado: decodifica el vector latente y devuelve la
 * temperatura reconstruida más reciente (°C). Devuelve NAN si no hay modelo.
 */
float Autoencoder_DecodeVector(float *latent_vector, uint8_t vector_len);

/**
 * Anomaly Score adimensional (>= AE_ANOMALY_THRESHOLD => alerta).
 *  - Con modelo:  |T_medida - T_reconstruida| / AE_RESID_SIGMA
 *  - Sin modelo:  (||z|| / sqrt(N)) / AE_LATENT_NORM_P99  (distancia al
 *                 origen del espacio latente; heurística provisional)
 *  Devuelve 0 si no hay información suficiente.
 */
float Autoencoder_ComputeAnomalyScore(const float *latent_vector, uint8_t vector_len,
                                      float measured_temp_c, float reconstructed_temp_c);

#ifdef __cplusplus
}
#endif

#endif /* AUTOENCODER_BRIDGE_H */
