/**
 ******************************************************************************
 * @file    tinyml_autoencoder.c
 * @brief   Motor INT8 bit-exacto para los 4 Autoencoders 1D-CNN del ciclo 24 h
 *          (00:00, 06:00, 12:00 y 18:00 America/La_Paz).
 ******************************************************************************
 */
#include "tinyml_autoencoder.h"
#include "autoencoder_model.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

_Static_assert(AE_LATENT_SIZE <= TINYML_LATENT_MAX, "latente demasiado grande");
_Static_assert(AE_NUM_MODELS == TINYML_NUM_MODELS, "se esperan 4 modelos en 24h");
_Static_assert(AE_INPUT_LEN == 32U, "ventana 1D-CNN esperada de 32 muestras");
_Static_assert(AE_LATENT_SIZE == 16U, "vector latente esperado de 16 int8");
_Static_assert(AE_MAX_ACT >= 128U, "tensor arena insuficiente para L0/L2 (16x8)");

/* Ventanas deslizantes independientes por franja diaria (4 x 32 = 512 B SRAM1). */
static float    s_window[AE_NUM_MODELS][AE_INPUT_LEN];
static uint16_t s_head[AE_NUM_MODELS];
static uint16_t s_count[AE_NUM_MODELS];

/* Buffers ping-pong de activaciones INT8 (tensor arena estática: 2 x 128 B + 32 B). */
#define AE_BUF_LEN  ((AE_MAX_ACT > AE_INPUT_LEN) ? AE_MAX_ACT : AE_INPUT_LEN)
static int8_t s_act_a[AE_BUF_LEN];
static int8_t s_act_b[AE_BUF_LEN];
static int8_t s_input_q[AE_INPUT_LEN];

static void dwt_enable(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL        |= DWT_CTRL_CYCCNTENA_Msk;
}

static inline int8_t sat_s8(int32_t v)
{
    if (v > 127)  { return 127; }
    if (v < -128) { return -128; }
    return (int8_t)v;
}

static inline int32_t requant(int32_t acc, int32_t mult, int32_t shift)
{
    if (shift <= 0) {
        return acc;
    }
    if (shift > 62) {
        shift = 62;
    }
    int64_t p = (int64_t)acc * (int64_t)mult;

    p = (p + ((int64_t)1 << (shift - 1))) >> shift;
    if (p > INT32_MAX) { p = INT32_MAX; }
    if (p < INT32_MIN) { p = INT32_MIN; }
    return (int32_t)p;
}

static inline int32_t round_half_away(float x)
{
    if (!isfinite(x)) {
        return 0;
    }
    if (x > 127.0f)  { x = 127.0f; }
    if (x < -128.0f) { x = -128.0f; }
    return (int32_t)((x >= 0.0f) ? (x + 0.5f) : (x - 0.5f));
}

static uint16_t conv1d_s8(const ae_layer_t *L, const int8_t *in, int8_t *out)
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

    if ((l_out <= 0) || ((uint32_t)(l_out * out_ch) > AE_BUF_LEN)) {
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

void TinyML_Init(void)
{
    memset(s_act_a, 0, sizeof(s_act_a));
    memset(s_act_b, 0, sizeof(s_act_b));
    memset(s_input_q, 0, sizeof(s_input_q));
    for (uint8_t m = 0U; m < AE_NUM_MODELS; m++) {
        s_head[m]  = 0U;
        s_count[m] = 0U;
        for (uint16_t i = 0U; i < AE_INPUT_LEN; i++) {
            s_window[m][i] = ae_models[m].norm_mean_c;
        }
    }
    dwt_enable();
}

float TinyML_Calibrate(float raw_c)
{
    return (GG_CAL_GAIN * raw_c) + GG_CAL_OFFSET_C;
}

void TinyML_PushSampleSlot(uint8_t slot, float temp_c)
{
    const uint8_t m = (uint8_t)(slot % AE_NUM_MODELS);

    if (!isfinite(temp_c)) {
        temp_c = ae_models[m].norm_mean_c;
    } else if (temp_c < -55.0f) {
        temp_c = -55.0f;
    } else if (temp_c > 125.0f) {
        temp_c = 125.0f;
    }

    if (s_count[m] == 0U) {
        for (uint16_t i = 0U; i < AE_INPUT_LEN; i++) {
            s_window[m][i] = temp_c;
        }
    }
    s_window[m][s_head[m]] = temp_c;
    s_head[m] = (uint16_t)((s_head[m] + 1U) % AE_INPUT_LEN);
    if (s_count[m] < AE_INPUT_LEN) {
        s_count[m]++;
    }
}

void TinyML_PushSample(float temp_c)
{
    TinyML_PushSampleSlot(0U, temp_c);
}

void TinyML_InferSlot(uint8_t slot, TinyML_Result_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));

    const uint8_t     idx_m = (uint8_t)(slot % AE_NUM_MODELS);
    const ae_model_t *M     = &ae_models[idx_m];
    if ((M->layers == NULL) || (M->io_scale <= 0.0f) || (M->norm_std_c <= 0.0f)) {
        return;
    }

    const float inv_scale = 1.0f / M->io_scale;
    const float inv_std   = 1.0f / M->norm_std_c;
    int8_t     *src       = s_act_a;
    int8_t     *dst       = s_act_b;
    uint32_t    t0;
    int32_t     sq_err    = 0;

    dwt_enable();
    t0 = DWT->CYCCNT;

    /* Preprocesamiento: normalización z-score y cuantización simétrica INT8 (zp=0). */
    for (uint16_t i = 0U; i < AE_INPUT_LEN; i++) {
        const uint16_t idx = (uint16_t)((s_head[idx_m] + i) % AE_INPUT_LEN);
        const float    xn  = (s_window[idx_m][idx] - M->norm_mean_c) * inv_std;
        s_input_q[i] = sat_s8(round_half_away(xn * inv_scale));
        src[i]       = s_input_q[i];
    }

    for (uint32_t l = 0U; l < AE_NUM_LAYERS; l++) {
        if (conv1d_s8(&M->layers[l], src, dst) == 0U) {
            out->cycles = DWT->CYCCNT - t0;
            return;
        }
        if (l == AE_LATENT_LAYER) {
            for (uint32_t j = 0U; j < AE_LATENT_SIZE; j++) {
                out->latent[j] = dst[j];
            }
            out->latent_len = (uint8_t)AE_LATENT_SIZE;
        }
        int8_t *tmp = src;
        src = dst;
        dst = tmp;
    }

    for (uint16_t i = 0U; i < AE_INPUT_LEN; i++) {
        const int32_t d = (int32_t)s_input_q[i] - (int32_t)src[i];
        sq_err += d * d;
    }

    {
        const float mse_q  = (float)sq_err / (float)AE_INPUT_LEN;
        float       rmse_c = __builtin_sqrtf(mse_q) * M->io_scale * M->norm_std_c;
        float       den_c  = ((float)src[AE_INPUT_LEN - 1U] * M->io_scale * M->norm_std_c)
                             + M->norm_mean_c;
        if (!isfinite(rmse_c)) { rmse_c = 0.0f; }
        if (!isfinite(den_c))  { den_c  = M->norm_mean_c; }

        out->model_slot  = M->slot;
        out->model_name  = M->name;
        out->threshold_c = M->anomaly_rmse_c;
        out->rmse_c      = rmse_c;
        out->denoised_c  = den_c;
    }

    out->warmup  = (s_count[idx_m] < AE_INPUT_LEN);
#if AE_MODEL_IS_PLACEHOLDER
    out->anomaly = false;
#else
    out->anomaly = (!out->warmup) && (out->rmse_c > M->anomaly_rmse_c);
#endif
    out->cycles  = DWT->CYCCNT - t0;
}

void TinyML_Infer(TinyML_Result_t *out)
{
    TinyML_InferSlot(0U, out);
}
