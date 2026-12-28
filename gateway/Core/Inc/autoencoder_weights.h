/**
 ******************************************************************************
 * @file    autoencoder_weights.h
 * @brief   Pesos del DECODER del autoencoder (marcador de posición).
 *
 *  ESTE ARCHIVO SE REGENERA con:
 *      python tools_python/test_autoencoder_eval.py --export-c Core/Inc/autoencoder_weights.h
 *
 *  Arquitectura soportada por autoencoder_bridge.c:
 *      h = ReLU(W1 · z + B1)          (omitido si AE_HIDDEN_DIM == 0)
 *      y = W2 · h + B2                (salida normalizada, AE_OUT_DIM muestras)
 *      T = y * AE_OUT_STD + AE_OUT_MEAN   (°C)
 *  y[AE_OUT_DIM-1] es la muestra más reciente de la ventana reconstruida.
 *
 *  AE_WEIGHTS_VALID = 0 -> el bridge opera en modo "fallback" (sin modelo).
 ******************************************************************************
 */
#ifndef AUTOENCODER_WEIGHTS_H
#define AUTOENCODER_WEIGHTS_H

#define AE_WEIGHTS_VALID   0
#define AE_LATENT_DIM      8
#define AE_HIDDEN_DIM      0
#define AE_OUT_DIM         16

#define AE_OUT_MEAN        (0.0f)
#define AE_OUT_STD         (1.0f)
#define AE_RESID_SIGMA     (0.5f)     /* σ del residuo en validación (°C) */
#define AE_LATENT_NORM_P99 (2.83f)    /* percentil 99 de ||z||/sqrt(N)    */

#if AE_HIDDEN_DIM > 0
static const float AE_W1[AE_HIDDEN_DIM][AE_LATENT_DIM] = { { 0 } };
static const float AE_B1[AE_HIDDEN_DIM] = { 0 };
static const float AE_W2[AE_OUT_DIM][AE_HIDDEN_DIM] = { { 0 } };
#else
static const float AE_W2[AE_OUT_DIM][AE_LATENT_DIM] = { { 0 } };
#endif
static const float AE_B2[AE_OUT_DIM] = { 0 };

#endif /* AUTOENCODER_WEIGHTS_H */
