/**
 ******************************************************************************
 * @file    autoencoder_model.h
 * @brief   4 modelos INT8 del Autoencoder 1D-CNN para ciclo 24 h (La Paz).
 *          AUTO-GENERADO por ml_pipeline/tflite_to_c_array.py (2026-11-29 20:46).
 *          NO EDITAR A MANO.
 ******************************************************************************
 */
#ifndef GG_AUTOENCODER_MODEL_H
#define GG_AUTOENCODER_MODEL_H

#include <stdint.h>

#define AE_MODEL_IS_PLACEHOLDER   0
#define AE_MODEL_VERSION          0x66DDU
#define AE_NUM_MODELS             4U

#define AE_INPUT_LEN              32U
#define AE_NUM_LAYERS             4U
#define AE_LATENT_LAYER           1U
#define AE_LATENT_SIZE            16U
#define AE_MAX_ACT                128U

#define AE_NORM_MEAN_C            (-3.3958175f)
#define AE_NORM_STD_C             (2.1054409f)
#define AE_IO_SCALE               (0.031944541f)
#define AE_ANOMALY_RMSE_C         (0.91878742f)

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
} ae_layer_t;

typedef struct {
    uint8_t           slot;
    uint8_t           hour_bot;
    const char       *name;
    float             norm_mean_c;
    float             norm_std_c;
    float             io_scale;
    float             anomaly_rmse_c;
    const ae_layer_t *layers;
} ae_model_t;

/* ==========================================================================
 *  Modelo 0: madrugada_00h (00:00 BOT) | mean=-3.396 C, std=2.105 C, thr=0.9188 C
 * ========================================================================== */
static const int8_t  ae_m0_l0_w[24] = {
    -120, -127, -120,   84,  127,  106,  -85, -127,  -59,   80,  127,   42,
     127,  -52,    7, -127,  118,  -13,  -65, -127,  -80,  -63, -127,  -83
};
static const int32_t ae_m0_l0_b[8] = {
            209,        -964,         815,       -1107,          62,       -1023,
           1145,         823
};
static const int32_t ae_m0_l0_mult[8] = {
     1794891136,  1639062144,  1222952704,  2099869696,  1487226880,  1264757376,
     1358181504,  1091554432
};
static const int8_t  ae_m0_l0_shift[8] = {
     40,  38,  38,  39,  39,  39,  38,  39
};
static const int8_t  ae_m0_l1_w[48] = {
      57, -127,   57,  -43,   15,   11,   95,   56,   11,  -12,   36,  -31,
      46,  -33,  -18,   26,  -55,   23,    8,  -16,   37,  -34,   11,  -35,
       0,   80,  -84,   98,    1,  -32,  -64,  -89,  -30,   86,  -95,  127,
     -50,    8,  -81,    1,    8,  -57,   58,  -32,  -49,   65,   23,   38
};
static const int32_t ae_m0_l1_b[2] = {
            452,         125
};
static const int32_t ae_m0_l1_mult[2] = {
     1210881920,  2079046016
};
static const int8_t  ae_m0_l1_shift[2] = {
     38,  39
};
static const int8_t  ae_m0_l2_w[48] = {
    -105, -101,  127, -100,   89,   28,  -35,  -24, -127, -113,   99,   83,
    -124,  107,  102, -127,  -18,  -16,   66,   67, -127,   38,  -37,    0,
    -107,  122,  127, -105,   18,   17,    2,  -29,   87,  127,   28,    9,
    -125,   90,  127,  -89, -122, -111,  -26,  -24,  116,  100, -127, -111
};
static const int32_t ae_m0_l2_b[8] = {
           -405,        -590,        -416,         374,        -822,        -424,
            469,         469
};
static const int32_t ae_m0_l2_mult[8] = {
     1153163648,  1718417664,  1310352384,  1989074816,  2054502144,  1485426560,
     1898828928,  1829036032
};
static const int8_t  ae_m0_l2_shift[8] = {
     39,  39,  38,  40,  39,  39,  39,  39
};
static const int8_t  ae_m0_l3_w[24] = {
      -3,  -32,   18,    1,   -5,   15,  -22,   43,  -17,  -30,  127,   31,
    -114,  -32,  -56,   57,   -5,   27,  -97,    6,   85,   25,   45,  -46
};
static const int32_t ae_m0_l3_b[1] = {
             16
};
static const int32_t ae_m0_l3_mult[1] = {
     1804790272
};
static const int8_t  ae_m0_l3_shift[1] = {
     35
};
static const ae_layer_t ae_m0_layers[AE_NUM_LAYERS] = {
    { 32U, 1U, 8U, 3U, 2U, 1U, 1U, ae_m0_l0_w, ae_m0_l0_b, ae_m0_l0_mult, ae_m0_l0_shift },
    { 16U, 8U, 2U, 3U, 2U, 1U, 0U, ae_m0_l1_w, ae_m0_l1_b, ae_m0_l1_mult, ae_m0_l1_shift },
    { 8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_m0_l2_w, ae_m0_l2_b, ae_m0_l2_mult, ae_m0_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_m0_l3_w, ae_m0_l3_b, ae_m0_l3_mult, ae_m0_l3_shift },
};

/* ==========================================================================
 *  Modelo 1: amanecer_06h (06:00 BOT) | mean=-5.361 C, std=2.268 C, thr=1.2544 C
 * ========================================================================== */
static const int8_t  ae_m1_l0_w[24] = {
      84, -127,  -85,  -57, -127,  -24,  -59, -127,  -32, -127,   82,   42,
      27,  127,  -62,   84,  127,   43, -110, -127,  -39, -109, -127,   16
};
static const int32_t ae_m1_l0_b[8] = {
          12741,        1188,        1577,        9204,       -1267,        -434,
            132,        7620
};
static const int32_t ae_m1_l0_mult[8] = {
     1643430016,  1230061440,  1316446848,  1892183680,  1157493248,  1382513536,
     1328533248,  1814921344
};
static const int8_t  ae_m1_l0_shift[8] = {
     40,  39,  39,  41,  39,  38,  38,  40
};
static const int8_t  ae_m1_l1_w[48] = {
     -56, -116,   69,  -95,  -31,   60,  -29,    1,  -22,   16, -127,  -70,
      89,  106,  -72,  -94,   99,   -8,    7,  -82,   17,  -70,   65,   19,
      50,   62,   30,    9,  -62, -111,   99,  105,  -47,  -49,  -57,   12,
      77,  111,  -80,  -86,  127,   31,   50,  -96,    2,  -82,   48,  -24
};
static const int32_t ae_m1_l1_b[2] = {
           -736,          29
};
static const int32_t ae_m1_l1_mult[2] = {
     1523293312,  1454029696
};
static const int8_t  ae_m1_l1_shift[2] = {
     40,  38
};
static const int8_t  ae_m1_l2_w[48] = {
     127,  -17,  -12,   16,   -1,   -7,  -38,   -4,   48,  121,  -43, -127,
     -17,   11,  127,   -5,   39,  -16,    7,    4,   19,  127,  -10, -125,
      59,    5,  -32,  127,   20, -117,   22,  -12, -127,    5,  -34,   15,
    -105,  -47,  102,   32, -127,  -15,  -10,   -2,   28,  125,  -32, -127
};
static const int32_t ae_m1_l2_b[8] = {
             72,         -40,        -350,         358,          56,         355,
           3329,         264
};
static const int32_t ae_m1_l2_mult[8] = {
     1240049536,  2059683200,  1088243328,  1739677568,  1098197888,  1695959168,
     1238108032,  1087929472
};
static const int8_t  ae_m1_l2_shift[8] = {
     38,  39,  38,  38,  38,  39,  40,  37
};
static const int8_t  ae_m1_l3_w[24] = {
       3,  -16,   36,  -30,   27,  -29,   19,   19,   -2, -123,   36, -116,
      49,  -53,  -28,  127,  -11,   78,    1,   68,  -30,    4,    8,  -76
};
static const int32_t ae_m1_l3_b[1] = {
            287
};
static const int32_t ae_m1_l3_mult[1] = {
     1948534400
};
static const int8_t  ae_m1_l3_shift[1] = {
     34
};
static const ae_layer_t ae_m1_layers[AE_NUM_LAYERS] = {
    { 32U, 1U, 8U, 3U, 2U, 1U, 1U, ae_m1_l0_w, ae_m1_l0_b, ae_m1_l0_mult, ae_m1_l0_shift },
    { 16U, 8U, 2U, 3U, 2U, 1U, 0U, ae_m1_l1_w, ae_m1_l1_b, ae_m1_l1_mult, ae_m1_l1_shift },
    { 8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_m1_l2_w, ae_m1_l2_b, ae_m1_l2_mult, ae_m1_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_m1_l3_w, ae_m1_l3_b, ae_m1_l3_mult, ae_m1_l3_shift },
};

/* ==========================================================================
 *  Modelo 2: mediodia_12h (12:00 BOT) | mean=+2.557 C, std=2.041 C, thr=1.7652 C
 * ========================================================================== */
static const int8_t  ae_m2_l0_w[24] = {
      18,  127,   20,   40,   88,  127,  127,   99,  -65,  127,   89,   54,
    -127,  -31,   65, -127,  -85,  -45,    9,   88, -127,  -28, -127,  -21
};
static const int32_t ae_m2_l0_b[8] = {
           -298,       -4318,         530,        1430,         356,       -1355,
          -2420,         471
};
static const int32_t ae_m2_l0_mult[8] = {
     1458971648,  1950381824,  1163022336,  1312121088,  1599976704,  1220856320,
     1170629376,  1900377088
};
static const int8_t  ae_m2_l0_shift[8] = {
     38,  40,  38,  38,  38,  38,  38,  38
};
static const int8_t  ae_m2_l1_w[48] = {
      -2,   30,  -87, -107,   88,  127,  -77,    9,   74,   28,   16,   46,
     -39,  -28,    0,  -58,  -26,  -27,  -35,  -23,   22,  -13,  -29,   55,
     -56,  -68,   80,   21,  -85,  -38,  104,   53, -127,  -26,  -28,  -97,
      56,   85,    5,   97,   41,   40,   59,   62,  -63,  -17,   54,  -81
};
static const int32_t ae_m2_l1_b[2] = {
            429,         608
};
static const int32_t ae_m2_l1_mult[2] = {
     1963364480,  1258914688
};
static const int8_t  ae_m2_l1_shift[2] = {
     40,  38
};
static const int8_t  ae_m2_l2_w[48] = {
     -70,  119,   54, -127,   24,    1,   16,  -55,   39,  103,  127,    6,
     -57,  115,   93, -127,   -4,   -7,  -12,   53,  -39, -100, -127,   -7,
      -4,   -4,  -28,   14, -127,   10,   49, -127,  -45,  127,    3,   -3,
      38, -123,  -34,  127,   -8,    1,   81, -127,  -71,  124,   19,  -11
};
static const int32_t ae_m2_l2_b[8] = {
           -175,        -133,        -573,         132,        -802,        -295,
           -389,         424
};
static const int32_t ae_m2_l2_mult[8] = {
     1713732352,  1390798080,  1233728256,  1735603072,  1632402816,  1656810240,
     1838661376,  2135065856
};
static const int8_t  ae_m2_l2_shift[8] = {
     39,  39,  39,  39,  39,  38,  38,  39
};
static const int8_t  ae_m2_l3_w[24] = {
     -19,   -7,   22,    7,    5,   44,  -32,  -12,   36,  -31,  -65,   24,
       3, -127,   97,   41,  -20,  -10,   23,    8,  -10,   35,  -30,    2
};
static const int32_t ae_m2_l3_b[1] = {
            -46
};
static const int32_t ae_m2_l3_mult[1] = {
     1127179264
};
static const int8_t  ae_m2_l3_shift[1] = {
     33
};
static const ae_layer_t ae_m2_layers[AE_NUM_LAYERS] = {
    { 32U, 1U, 8U, 3U, 2U, 1U, 1U, ae_m2_l0_w, ae_m2_l0_b, ae_m2_l0_mult, ae_m2_l0_shift },
    { 16U, 8U, 2U, 3U, 2U, 1U, 0U, ae_m2_l1_w, ae_m2_l1_b, ae_m2_l1_mult, ae_m2_l1_shift },
    { 8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_m2_l2_w, ae_m2_l2_b, ae_m2_l2_mult, ae_m2_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_m2_l3_w, ae_m2_l3_b, ae_m2_l3_mult, ae_m2_l3_shift },
};

/* ==========================================================================
 *  Modelo 3: atardecer_18h (18:00 BOT) | mean=+0.409 C, std=1.763 C, thr=1.1592 C
 * ========================================================================== */
static const int8_t  ae_m3_l0_w[24] = {
     -66,  127,  -66, -127,   47,   91,   27,  127,   68,   94, -127,  -70,
    -103, -127,   82,  -88, -127,  -56,   91,  127,   62, -115, -127,  -43
};
static const int32_t ae_m3_l0_b[8] = {
           2975,       -4698,        -367,        2754,        2168,        3684,
          -5462,        7477
};
static const int32_t ae_m3_l0_mult[8] = {
     1946934144,  1463043072,  1240393088,  1569275392,  1916699520,  2110240640,
     1247357952,  1943439488
};
static const int8_t  ae_m3_l0_shift[8] = {
     39,  39,  38,  39,  39,  39,  38,  39
};
static const int8_t  ae_m3_l1_w[48] = {
      28,  -56,  -53,   27,   63,   85, -127,  103,  -22,   18,   17,  -21,
      -7,  -25,    4,    3,   16,   -2,  -27,   22,   37,   26,   14,  -36,
      11,  -11,   -8,  -23,   32,  -24,   24,  -18,  -19,   30,   37,  -39,
     -10,  -77,  127, -105,   48,  -40,  -59,   68,   81,   11,  -41,   38
};
static const int32_t ae_m3_l1_b[2] = {
           7090,       -2653
};
static const int32_t ae_m3_l1_mult[2] = {
     1683321728,  1356146048
};
static const int8_t  ae_m3_l1_shift[2] = {
     39,  38
};
static const int8_t  ae_m3_l2_w[48] = {
     -30,  -53,  127,   21,   19,  -21,   31,   47,  -58, -127,   15,  -21,
     -87,  -65, -127,  -26,   57,  -33,  -65,  -49,  -66, -127,  -22,   67,
      70, -127, -115,   77,  -40,  -40,   55, -127,  -90,   90,  -34,  -39,
      -3,   76,   25,  -37,  127,   93,   25,   77, -127,  -37,    8,   32
};
static const int32_t ae_m3_l2_b[8] = {
            108,        2199,       -2078,        -995,        -468,        1347,
           -732,          22
};
static const int32_t ae_m3_l2_mult[8] = {
     1667972224,  1185537408,  1304620672,  1152592000,  1655089920,  1913735680,
     1123558272,  2078988032
};
static const int8_t  ae_m3_l2_shift[8] = {
     38,  38,  38,  38,  38,  38,  38,  38
};
static const int8_t  ae_m3_l3_w[24] = {
       7,  -48,    4,    0,  -41,   40,   40,  -27,  -48,  -43,  -72,  -65,
     127, -108, -104,   58,  -55,   38,   93,   52,  -87,   83,   57,   42
};
static const int32_t ae_m3_l3_b[1] = {
           3961
};
static const int32_t ae_m3_l3_mult[1] = {
     1802552064
};
static const int8_t  ae_m3_l3_shift[1] = {
     37
};
static const ae_layer_t ae_m3_layers[AE_NUM_LAYERS] = {
    { 32U, 1U, 8U, 3U, 2U, 1U, 1U, ae_m3_l0_w, ae_m3_l0_b, ae_m3_l0_mult, ae_m3_l0_shift },
    { 16U, 8U, 2U, 3U, 2U, 1U, 0U, ae_m3_l1_w, ae_m3_l1_b, ae_m3_l1_mult, ae_m3_l1_shift },
    { 8U, 2U, 8U, 3U, 1U, 2U, 1U, ae_m3_l2_w, ae_m3_l2_b, ae_m3_l2_mult, ae_m3_l2_shift },
    { 16U, 8U, 1U, 3U, 1U, 2U, 0U, ae_m3_l3_w, ae_m3_l3_b, ae_m3_l3_mult, ae_m3_l3_shift },
};

static const ae_model_t ae_models[AE_NUM_MODELS] = {
    { 0U, 0U, "madrugada_00h", (-3.3958175f), (2.1054409f), (0.031944541f), (0.91878742f), ae_m0_layers },
    { 1U, 6U, "amanecer_06h", (-5.3613682f), (2.2676268f), (0.027652423f), (1.2543528f), ae_m1_layers },
    { 2U, 12U, "mediodia_12h", (2.5571935f), (2.0409923f), (0.029350078f), (1.7651701f), ae_m2_layers },
    { 3U, 18U, "atardecer_18h", (0.40933871f), (1.7626973f), (0.026648765f), (1.1591564f), ae_m3_layers },
};

#endif /* GG_AUTOENCODER_MODEL_H */
