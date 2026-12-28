/**
 ******************************************************************************
 * @file    autoencoder_bridge.c
 * @brief   Backend de inferencia local en el Gateway:
 *            - Decoder 1D-CNN INT8 bit-exacto (tramas v2, 4 franjas 24 h,
 *              v0x66DD) idéntico a node-glacioguard tinyml_autoencoder.c.
 *            - Decoder MLP legacy (tramas v1, autoencoder_weights.h).
 ******************************************************************************
 */
#include "autoencoder_bridge.h"
#include "autoencoder_weights.h"
#include "autoencoder_v2_decoder.h"
#include "gw_config.h"
#include <math.h>
#include <stddef.h>

_Static_assert(AE_V2_LATENT_SIZE == TLM_V2_LATENT_LEN, "latente v2 debe medir 16 B");
_Static_assert(AE_V2_MAX_ACT >= 128U, "buffer decoder v2 insuficiente para L2 (16x8)");

static bool s_v1_model_loaded = false;
static bool s_v2_model_loaded = false;

/* ---- Motor Conv1D INT8 bit-exacto (espejo de tinyml_autoencoder.c) ------- */
static inline int8_t sat_s8(int32_t v)
{
    if (v > 127)  { return 127; }
    if (v < -128) { return -128; }
    return (int8_t)v;
}

static inline int32_t requant(int32_t acc, int32_t mult, int32_t shift)
{
    if (shift <= 0) { return acc; }
    if (shift > 62) { shift = 62; }
    int64_t p = (int64_t)acc * (int64_t)mult;
    p = (p + ((int64_t)1 << (shift - 1))) >> shift;
    if (p > INT32_MAX) { p = INT32_MAX; }
    if (p < INT32_MIN) { p = INT32_MIN; }
    return (int32_t)p;
}

static uint16_t conv1d_s8_dec(const ae_v2_layer_t *L, const int8_t *in, int8_t *out)
{
    if ((L == NULL) || (in == NULL) || (out == NULL) ||
        (L->w == NULL) || (L->bias == NULL) || (L->mult == NULL) || (L->shift == NULL) ||
        (L->stride == 0U) || (L->upsample == 0U)) {
        return 0U;
    }

    const int32_t l_up    = (int32_t)L->in_len * (int32_t)L->upsample;
    const int32_t stride  = (int32_t)L->stride;
    const int32_t k       = (int32_t)L->kernel;
    const int32_t in_ch   = (int32_t)L->in_ch;
    const int32_t out_ch  = (int32_t)L->out_ch;
    const int32_t l_out   = (l_up + stride - 1) / stride;
    int32_t       pad_tot = (l_out - 1) * stride + k - l_up;
    int32_t       pad_l;

    if ((l_out <= 0) || ((uint32_t)(l_out * out_ch) > AE_V2_MAX_ACT)) {
        return 0U;
    }
    if (pad_tot < 0) { pad_tot = 0; }
    pad_l = pad_tot / 2;

    for (int32_t t = 0; t < l_out; t++) {
        for (int32_t c = 0; c < out_ch; c++) {
            int32_t acc = L->bias[c];

            for (int32_t kk = 0; kk < k; kk++) {
                const int32_t pos = (t * stride) + kk - pad_l;
                if ((pos < 0) || (pos >= l_up)) {
                    continue;
                }
                const int8_t *x = &in[(pos / (int32_t)L->upsample) * in_ch];
                const int8_t *w = &L->w[((c * k) + kk) * in_ch];
                for (int32_t ci = 0; ci < in_ch; ci++) {
                    acc += (int32_t)x[ci] * (int32_t)w[ci];
                }
            }

            int8_t y = sat_s8(requant(acc, L->mult[c], (int32_t)L->shift[c]));
            if ((L->relu != 0U) && (y < 0)) {
                y = 0;
            }
            out[(t * out_ch) + c] = y;
        }
    }
    return (uint16_t)l_out;
}

/* ---- Ciclo de vida ------------------------------------------------------- */
void Autoencoder_Init(void)
{
    s_v1_model_loaded = (AE_WEIGHTS_VALID != 0);
    s_v2_model_loaded = (AE_V2_WEIGHTS_VALID != 0U);
}

bool Autoencoder_IsModelLoaded(void)
{
    return s_v2_model_loaded || s_v1_model_loaded;
}

bool Autoencoder_IsV2ModelLoaded(void)
{
    return s_v2_model_loaded;
}

uint16_t Autoencoder_V2ModelVersion(void)
{
    return AE_V2_MODEL_VERSION;
}

const char *Autoencoder_V2SlotName(uint8_t slot)
{
    return ae_v2_decoders[slot % AE_V2_NUM_MODELS].name;
}

float Autoencoder_V2ThresholdC(uint8_t slot)
{
    return ae_v2_decoders[slot % AE_V2_NUM_MODELS].anomaly_rmse_c;
}

/* ---- Decoder 1D-CNN INT8 para Trama v2 ----------------------------------- */
uint8_t Autoencoder_DecodeV2Window(uint8_t slot, const int8_t *latent_i8, uint8_t len,
                                   float *out_window_c, uint8_t out_len)
{
    if (!s_v2_model_loaded || latent_i8 == NULL || out_window_c == NULL) {
        return 0U;
    }
    if ((len != AE_V2_LATENT_SIZE) || (out_len < AE_V2_OUTPUT_LEN)) {
        return 0U;
    }

    const ae_v2_decoder_t *M = &ae_v2_decoders[slot % AE_V2_NUM_MODELS];
    if ((M->dec_layers == NULL) || (M->io_scale <= 0.0f) || (M->norm_std_c <= 0.0f)) {
        return 0U;
    }

    int8_t act_l2[AE_V2_MAX_ACT];   /* 16 x 8 = 128 B */
    int8_t act_l3[AE_V2_MAX_ACT];   /* 32 x 1 =  32 B */

    if (conv1d_s8_dec(&M->dec_layers[0], latent_i8, act_l2) == 0U) {
        return 0U;
    }
    if (conv1d_s8_dec(&M->dec_layers[1], act_l2, act_l3) != AE_V2_OUTPUT_LEN) {
        return 0U;
    }

    const float scale_c = M->io_scale * M->norm_std_c;
    for (uint8_t i = 0U; i < AE_V2_OUTPUT_LEN; i++) {
        float tc = ((float)act_l3[i] * scale_c) + M->norm_mean_c;
        out_window_c[i] = isfinite(tc) ? tc : M->norm_mean_c;
    }
    return AE_V2_OUTPUT_LEN;
}

float Autoencoder_DecodeV2(uint8_t slot, const int8_t *latent_i8, uint8_t len)
{
    float win[AE_V2_OUTPUT_LEN];
    if (Autoencoder_DecodeV2Window(slot, latent_i8, len, win, AE_V2_OUTPUT_LEN) != AE_V2_OUTPUT_LEN) {
        return NAN;
    }
    return win[AE_V2_OUTPUT_LEN - 1U];
}

/* ---- Decoder MLP legacy para Trama v1 ------------------------------------ */
uint8_t Autoencoder_Reconstruct(const float *latent_vector, uint8_t vector_len,
                                float *out, uint8_t out_len)
{
    if (!s_v1_model_loaded || latent_vector == NULL || out == NULL) { return 0; }
    if (vector_len != AE_LATENT_DIM || out_len < AE_OUT_DIM)       { return 0; }

#if AE_HIDDEN_DIM > 0
    float h[AE_HIDDEN_DIM];
    for (uint8_t j = 0; j < AE_HIDDEN_DIM; j++) {
        float acc = AE_B1[j];
        for (uint8_t i = 0; i < AE_LATENT_DIM; i++) { acc += AE_W1[j][i] * latent_vector[i]; }
        h[j] = (acc > 0.0f) ? acc : 0.0f;                 /* ReLU */
    }
    const float *src = h;
    const uint8_t src_len = AE_HIDDEN_DIM;
#else
    const float *src = latent_vector;
    const uint8_t src_len = AE_LATENT_DIM;
#endif

    for (uint8_t k = 0; k < AE_OUT_DIM; k++) {
        float acc = AE_B2[k];
        for (uint8_t j = 0; j < src_len; j++) { acc += AE_W2[k][j] * src[j]; }
        out[k] = acc * AE_OUT_STD + AE_OUT_MEAN;          /* desnormalizar a °C */
    }
    return AE_OUT_DIM;
}

float Autoencoder_DecodeVector(float *latent_vector, uint8_t vector_len)
{
    float window[AE_OUT_DIM];
    if (Autoencoder_Reconstruct(latent_vector, vector_len, window, AE_OUT_DIM) == 0U) {
        return NAN;
    }
    return window[AE_OUT_DIM - 1];                        /* muestra más reciente */
}

float Autoencoder_ComputeAnomalyScore(const float *latent_vector, uint8_t vector_len,
                                      float measured_temp_c, float reconstructed_temp_c)
{
    if (s_v1_model_loaded && !isnan(reconstructed_temp_c) && !isnan(measured_temp_c)) {
        return fabsf(measured_temp_c - reconstructed_temp_c) / AE_RESID_SIGMA;
    }

    if (latent_vector == NULL || vector_len == 0U) { return 0.0f; }
    float ss = 0.0f;
    for (uint8_t i = 0; i < vector_len; i++) { ss += latent_vector[i] * latent_vector[i]; }
    float rms = sqrtf(ss / (float)vector_len);
    return rms / AE_LATENT_NORM_P99;
}
