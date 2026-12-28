/**
 ******************************************************************************
 * @file    autoencoder_v2_decoder.h
 * @brief   Pesos exactos de la mitad DECODER (capas L2 + L3) de los 4 modelos
 *          1D-CNN INT8 (v0x66DD) del Nodo Sensor GlacioGuard (La Paz 24 h).
 *
 *          Sincronizado 1:1 con node-glacioguard/GlacioGuard_SensorNode/
 *          Core/Inc/autoencoder_model.h para reconstrucción bit-exacta en °C:
 *            latent int8[16] (8x2) -> L2 (Up2 + Conv1D 8f ReLU -> 16x8)
 *                                  -> L3 (Up2 + Conv1D 1f lin  -> 32x1)
 *            T_recon[i] = y_q[i] * io_scale * norm_std_c + norm_mean_c
 ******************************************************************************
 */
#ifndef AUTOENCODER_V2_DECODER_H
#define AUTOENCODER_V2_DECODER_H

#include <stdint.h>

#define AE_V2_WEIGHTS_VALID     1U
#define AE_V2_MODEL_VERSION     0x66DDU
#define AE_V2_NUM_MODELS        4U
#define AE_V2_LATENT_SIZE       16U
#define AE_V2_OUTPUT_LEN        32U
#define AE_V2_DEC_LAYERS        2U
#define AE_V2_MAX_ACT           128U

typedef struct {
    uint16_t       in_len;
    uint8_t        in_ch;
    uint8_t        out_ch;
    uint8_t        kernel;
    uint8_t        stride;
    uint8_t        upsample;
    uint8_t        relu;
    const int8_t  *w;      /* [out_ch][kernel][in_ch] */
    const int32_t *bias;   /* [out_ch]                */
    const int32_t *mult;   /* [out_ch] Q31            */
    const int8_t  *shift;  /* [out_ch]                */
} ae_v2_layer_t;

typedef struct {
    uint8_t              slot;
    uint8_t              hour_bot;
    const char          *name;
    float                norm_mean_c;
    float                norm_std_c;
    float                io_scale;
    float                anomaly_rmse_c;
    const ae_v2_layer_t *dec_layers;   /* L2 y L3 exactas del nodo */
} ae_v2_decoder_t;

/* ==========================================================================
 *  Modelo 0: madrugada_00h (00:00 BOT) | mean=-3.396 C, std=2.105 C, thr=0.9188 C
 * ========================================================================== */
static const int8_t  ae_v2_m0_l2_w[48] = {
    -105, -101,  127, -100,   89,   28,  -35,  -24, -127, -113,   99,   83,
    -124,  107,  102, -127,  -18,  -16,   66,   67, -127,   38,  -37,    0,
    -107,  122,  127, -105,   18,   17,    2,  -29,   87,  127,   28,    9,
    -125,   90,  127,  -89, -122, -111,  -26,  -24,  116,  100, -127, -111
};
static const int32_t ae_v2_m0_l2_b[8] = {
    -405, -590, -416, 374, -822, -424, 469, 469
};
static const int32_t ae_v2_m0_l2_mult[8] = {
    1153163648, 1718417664, 1310352384, 1989074816,
    2054502144, 1485426560, 1898828928, 1829036032
};
static const int8_t  ae_v2_m0_l2_shift[8] = {
    39, 39, 38, 40, 39, 39, 39, 39
};
static const int8_t  ae_v2_m0_l3_w[24] = {
      -3,  -32,   18,    1,   -5,   15,  -22,   43,  -17,  -30,  127,   31,
    -114,  -32,  -56,   57,   -5,   27,  -97,    6,   85,   25,   45,  -46
};
static const int32_t ae_v2_m0_l3_b[1]     = { 16 };
static const int32_t ae_v2_m0_l3_mult[1]  = { 1804790272 };
static const int8_t  ae_v2_m0_l3_shift[1] = { 35 };

static const ae_v2_layer_t ae_v2_m0_dec[AE_V2_DEC_LAYERS] = {
    {  8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_v2_m0_l2_w, ae_v2_m0_l2_b, ae_v2_m0_l2_mult, ae_v2_m0_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_v2_m0_l3_w, ae_v2_m0_l3_b, ae_v2_m0_l3_mult, ae_v2_m0_l3_shift },
};

/* ==========================================================================
 *  Modelo 1: amanecer_06h (06:00 BOT) | mean=-5.361 C, std=2.268 C, thr=1.2544 C
 * ========================================================================== */
static const int8_t  ae_v2_m1_l2_w[48] = {
     127,  -17,  -12,   16,   -1,   -7,  -38,   -4,   48,  121,  -43, -127,
     -17,   11,  127,   -5,   39,  -16,    7,    4,   19,  127,  -10, -125,
      59,    5,  -32,  127,   20, -117,   22,  -12, -127,    5,  -34,   15,
    -105,  -47,  102,   32, -127,  -15,  -10,   -2,   28,  125,  -32, -127
};
static const int32_t ae_v2_m1_l2_b[8] = {
    72, -40, -350, 358, 56, 355, 3329, 264
};
static const int32_t ae_v2_m1_l2_mult[8] = {
    1240049536, 2059683200, 1088243328, 1739677568,
    1098197888, 1695959168, 1238108032, 1087929472
};
static const int8_t  ae_v2_m1_l2_shift[8] = {
    38, 39, 38, 38, 38, 39, 40, 37
};
static const int8_t  ae_v2_m1_l3_w[24] = {
       3,  -16,   36,  -30,   27,  -29,   19,   19,   -2, -123,   36, -116,
      49,  -53,  -28,  127,  -11,   78,    1,   68,  -30,    4,    8,  -76
};
static const int32_t ae_v2_m1_l3_b[1]     = { 287 };
static const int32_t ae_v2_m1_l3_mult[1]  = { 1948534400 };
static const int8_t  ae_v2_m1_l3_shift[1] = { 34 };

static const ae_v2_layer_t ae_v2_m1_dec[AE_V2_DEC_LAYERS] = {
    {  8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_v2_m1_l2_w, ae_v2_m1_l2_b, ae_v2_m1_l2_mult, ae_v2_m1_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_v2_m1_l3_w, ae_v2_m1_l3_b, ae_v2_m1_l3_mult, ae_v2_m1_l3_shift },
};

/* ==========================================================================
 *  Modelo 2: mediodia_12h (12:00 BOT) | mean=+2.557 C, std=2.041 C, thr=1.7652 C
 * ========================================================================== */
static const int8_t  ae_v2_m2_l2_w[48] = {
     -70,  119,   54, -127,   24,    1,   16,  -55,   39,  103,  127,    6,
     -57,  115,   93, -127,   -4,   -7,  -12,   53,  -39, -100, -127,   -7,
      -4,   -4,  -28,   14, -127,   10,   49, -127,  -45,  127,    3,   -3,
      38, -123,  -34,  127,   -8,    1,   81, -127,  -71,  124,   19,  -11
};
static const int32_t ae_v2_m2_l2_b[8] = {
    -175, -133, -573, 132, -802, -295, -389, 424
};
static const int32_t ae_v2_m2_l2_mult[8] = {
    1713732352, 1390798080, 1233728256, 1735603072,
    1632402816, 1656810240, 1838661376, 2135065856
};
static const int8_t  ae_v2_m2_l2_shift[8] = {
    39, 39, 39, 39, 39, 38, 38, 39
};
static const int8_t  ae_v2_m2_l3_w[24] = {
     -19,   -7,   22,    7,    5,   44,  -32,  -12,   36,  -31,  -65,   24,
       3, -127,   97,   41,  -20,  -10,   23,    8,  -10,   35,  -30,    2
};
static const int32_t ae_v2_m2_l3_b[1]     = { -46 };
static const int32_t ae_v2_m2_l3_mult[1]  = { 1127179264 };
static const int8_t  ae_v2_m2_l3_shift[1] = { 33 };

static const ae_v2_layer_t ae_v2_m2_dec[AE_V2_DEC_LAYERS] = {
    {  8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_v2_m2_l2_w, ae_v2_m2_l2_b, ae_v2_m2_l2_mult, ae_v2_m2_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_v2_m2_l3_w, ae_v2_m2_l3_b, ae_v2_m2_l3_mult, ae_v2_m2_l3_shift },
};

/* ==========================================================================
 *  Modelo 3: atardecer_18h (18:00 BOT) | mean=+0.409 C, std=1.763 C, thr=1.1592 C
 * ========================================================================== */
static const int8_t  ae_v2_m3_l2_w[48] = {
     -30,  -53,  127,   21,   19,  -21,   31,   47,  -58, -127,   15,  -21,
     -87,  -65, -127,  -26,   57,  -33,  -65,  -49,  -66, -127,  -22,   67,
      70, -127, -115,   77,  -40,  -40,   55, -127,  -90,   90,  -34,  -39,
      -3,   76,   25,  -37,  127,   93,   25,   77, -127,  -37,    8,   32
};
static const int32_t ae_v2_m3_l2_b[8] = {
    108, 2199, -2078, -995, -468, 1347, -732, 22
};
static const int32_t ae_v2_m3_l2_mult[8] = {
    1667972224, 1185537408, 1304620672, 1152592000,
    1655089920, 1913735680, 1123558272, 2078988032
};
static const int8_t  ae_v2_m3_l2_shift[8] = {
    38, 38, 38, 38, 38, 38, 38, 38
};
static const int8_t  ae_v2_m3_l3_w[24] = {
       7,  -48,    4,    0,  -41,   40,   40,  -27,  -48,  -43,  -72,  -65,
     127, -108, -104,   58,  -55,   38,   93,   52,  -87,   83,   57,   42
};
static const int32_t ae_v2_m3_l3_b[1]     = { 3961 };
static const int32_t ae_v2_m3_l3_mult[1]  = { 1802552064 };
static const int8_t  ae_v2_m3_l3_shift[1] = { 37 };

static const ae_v2_layer_t ae_v2_m3_dec[AE_V2_DEC_LAYERS] = {
    {  8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_v2_m3_l2_w, ae_v2_m3_l2_b, ae_v2_m3_l2_mult, ae_v2_m3_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_v2_m3_l3_w, ae_v2_m3_l3_b, ae_v2_m3_l3_mult, ae_v2_m3_l3_shift },
};

static const ae_v2_decoder_t ae_v2_decoders[AE_V2_NUM_MODELS] = {
    { 0U,  0U, "madrugada_00h", (-3.3958175f), (2.1054409f), (0.031944541f), (0.91878742f), ae_v2_m0_dec },
    { 1U,  6U, "amanecer_06h",  (-5.3613682f), (2.2676268f), (0.027652423f), (1.2543528f),  ae_v2_m1_dec },
    { 2U, 12U, "mediodia_12h",  ( 2.5571935f), (2.0409923f), (0.029350078f), (1.7651701f),  ae_v2_m2_dec },
    { 3U, 18U, "atardecer_18h", ( 0.40933871f),(1.7626973f), (0.026648765f), (1.1591564f),  ae_v2_m3_dec },
};

#endif /* AUTOENCODER_V2_DECODER_H */
