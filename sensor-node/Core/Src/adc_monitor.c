/**
 ******************************************************************************
 * @file    adc_monitor.c
 * @brief   ADC1 conforme al contrato rev I/K:
 *            - 640.5 ciclos en VREFINT, VBAT, VSOL, NTC y TEMPSENSOR
 *            - VBAT (5 MΩ + 100 nF): descarta 1.ª conversión y retiene 1 lectura
 *            - NTC 10k B3950 con ecuación Beta exacta
 *            - Validez individual por canal y comprobación de calibración HAL
 ******************************************************************************
 */
#include "adc_monitor.h"
#include <math.h>
#include <string.h>

static ADC_HandleTypeDef s_hadc;

static bool adc_open(void)
{
    __HAL_RCC_ADC_CLK_ENABLE();
    __HAL_RCC_ADC_CONFIG(RCC_ADCCLKSOURCE_SYSCLK);

    s_hadc.Instance                   = ADC1;
    s_hadc.Init.ClockPrescaler        = ADC_CLOCK_ASYNC_DIV1;
    s_hadc.Init.Resolution            = ADC_RESOLUTION_12B;
    s_hadc.Init.DataAlign             = ADC_DATAALIGN_RIGHT;
    s_hadc.Init.ScanConvMode          = ADC_SCAN_DISABLE;
    s_hadc.Init.EOCSelection          = ADC_EOC_SINGLE_CONV;
    s_hadc.Init.LowPowerAutoWait      = DISABLE;
    s_hadc.Init.ContinuousConvMode    = DISABLE;
    s_hadc.Init.NbrOfConversion       = 1U;
    s_hadc.Init.DiscontinuousConvMode = DISABLE;
    s_hadc.Init.ExternalTrigConv      = ADC_SOFTWARE_START;
    s_hadc.Init.ExternalTrigConvEdge  = ADC_EXTERNALTRIGCONVEDGE_NONE;
    s_hadc.Init.DMAContinuousRequests = DISABLE;
    s_hadc.Init.Overrun               = ADC_OVR_DATA_OVERWRITTEN;
    s_hadc.Init.OversamplingMode      = DISABLE;

    if (HAL_ADC_Init(&s_hadc) != HAL_OK) {
        __HAL_RCC_ADC_CLK_DISABLE();
        return false;
    }
    if (HAL_ADCEx_Calibration_Start(&s_hadc, ADC_SINGLE_ENDED) != HAL_OK) {
        (void)HAL_ADC_DeInit(&s_hadc);
        __HAL_RCC_ADC_CLK_DISABLE();
        return false;
    }
    return true;
}

static void adc_close(void)
{
    (void)HAL_ADC_DeInit(&s_hadc);
    __HAL_RCC_ADC_CLK_DISABLE();
}

static bool adc_conv_once(uint16_t *out)
{
    bool ok = false;

    if ((HAL_ADC_Start(&s_hadc) == HAL_OK) &&
        (HAL_ADC_PollForConversion(&s_hadc, 10U) == HAL_OK)) {
        *out = (uint16_t)HAL_ADC_GetValue(&s_hadc);
        ok = true;
    }
    (void)HAL_ADC_Stop(&s_hadc);
    return ok;
}

static bool adc_config_channel(uint32_t channel, uint32_t sampling)
{
    ADC_ChannelConfTypeDef ch = {0};

    ch.Channel      = channel;
    ch.Rank         = ADC_REGULAR_RANK_1;
    ch.SamplingTime = sampling;
    ch.SingleDiff   = ADC_SINGLE_ENDED;
    ch.OffsetNumber = ADC_OFFSET_NONE;
    ch.Offset       = 0U;
    return (HAL_ADC_ConfigChannel(&s_hadc, &ch) == HAL_OK);
}

/** Adquisición de 1 lectura descartando la 1.ª conversión (requisito VBAT 5 MΩ). */
static bool adc_read_discard_first(uint32_t channel, uint32_t sampling, uint16_t *out)
{
    uint16_t dummy = 0U;

    if (!adc_config_channel(channel, sampling)) {
        return false;
    }
    if (!adc_conv_once(&dummy)) {
        return false;
    }
    return adc_conv_once(out);
}

/** Promedio comprobado descartando la 1.ª conversión (evita sesgo de mux). */
static bool adc_read_avg_checked(uint32_t channel, uint32_t sampling, uint16_t *out)
{
    uint32_t acc   = 0U;
    uint16_t sample = 0U;

    if (!adc_config_channel(channel, sampling)) {
        return false;
    }
    if (!adc_conv_once(&sample)) {
        return false;
    }
    for (uint32_t i = 0U; i < ADC_OVERSAMPLE_N; i++) {
        if (!adc_conv_once(&sample)) {
            return false;
        }
        acc += sample;
    }
    *out = (uint16_t)((acc + (ADC_OVERSAMPLE_N / 2U)) / ADC_OVERSAMPLE_N);
    return true;
}

static uint16_t raw_to_mV(uint16_t raw, uint16_t vdda_mV)
{
    return (uint16_t)(((uint32_t)raw * vdda_mV + (ADC_FULL_SCALE / 2U)) / ADC_FULL_SCALE);
}

static int16_t c_to_cC(float c)
{
    float v = c * 100.0f;
    if (v > 32767.0f)  { v = 32767.0f; }
    if (v < -32767.0f) { v = -32767.0f; }
    return (int16_t)((v >= 0.0f) ? (v + 0.5f) : (v - 0.5f));
}

float ADC_Monitor_NtcBeta3950(float r_ohm)
{
    const float inv_t = (1.0f / NTC_T0_K) + (logf(r_ohm / NTC_R0_OHM) / NTC_BETA_K);
    return (1.0f / inv_t) - 273.15f;
}

float ADC_Monitor_SteinhartHart(float r_ohm)
{
    const float lnr = logf(r_ohm);
    const float inv_t = NTC_SH_A + (NTC_SH_B * lnr) + (NTC_SH_C * lnr * lnr * lnr);
    return (1.0f / inv_t) - 273.15f;
}

static int16_t ntc_raw_to_cC(uint16_t raw)
{
    float r_ntc;

    if ((raw < NTC_RAW_MIN) || (raw > NTC_RAW_MAX)) {
        return ADC_INVALID_cC;
    }
#if NTC_ON_LOW_SIDE
    r_ntc = NTC_R_FIXED_OHM * (float)raw / (float)(ADC_FULL_SCALE - raw);
#else
    r_ntc = NTC_R_FIXED_OHM * (float)(ADC_FULL_SCALE - raw) / (float)raw;
#endif
    return c_to_cC(ADC_Monitor_NtcBeta3950(r_ntc));
}

static int16_t mcu_temp_cC(uint16_t raw, uint16_t vdda_mV)
{
    const float cal1 = (float)(*TEMPSENSOR_CAL1_ADDR);
    const float cal2 = (float)(*TEMPSENSOR_CAL2_ADDR);
    const float ts   = (float)raw * (float)vdda_mV / (float)TEMPSENSOR_CAL_VREFANALOG;
    const float t    = ((float)(TEMPSENSOR_CAL2_TEMP - TEMPSENSOR_CAL1_TEMP) / (cal2 - cal1)) *
                       (ts - cal1) + (float)TEMPSENSOR_CAL1_TEMP;
    return c_to_cC(t);
}

static uint16_t vdda_from_vrefint(uint16_t raw)
{
    if (raw == 0U) {
        return 0U;
    }
    return (uint16_t)(((uint32_t)VREFINT_CAL_VREF * (uint32_t)(*VREFINT_CAL_ADDR)) / raw);
}

uint16_t ADC_Monitor_ReadVDDA_mV(void)
{
    uint16_t raw = 0U;
    bool     ok;

    if (!adc_open()) {
        return 0U;
    }
    ok = adc_read_avg_checked(ADC_CHANNEL_VREFINT, ADC_SAMPLETIME_640CYCLES_5, &raw);
    adc_close();
    return ok ? vdda_from_vrefint(raw) : 0U;
}

bool ADC_Monitor_ReadAll(ADC_Measurements_t *m)
{
    uint16_t raw_vref = 0U;
    uint16_t raw_vbat = 0U;
    uint16_t raw_vsol = 0U;
    uint16_t raw_ntc  = 0U;
    uint16_t raw_ts   = 0U;
    bool     vref_ok;

    if (m == NULL) {
        return false;
    }

    memset(m, 0, sizeof(*m));
    m->tntc_cC  = ADC_INVALID_cC;
    m->tmcu_cC  = ADC_INVALID_cC;
    m->tbat_cC  = ADC_INVALID_cC;
    m->tbat_src = TBAT_SRC_NONE;

    if (!adc_open()) {
        return false;
    }

    /* Todos los canales con muestreo máximo 640.5 ciclos (contrato rev I/K). */
    vref_ok    = adc_read_avg_checked(ADC_CHANNEL_VREFINT,    ADC_SAMPLETIME_640CYCLES_5, &raw_vref);
    m->vbat_ok = adc_read_discard_first(VBAT_SENSE_ADC_CH,    ADC_SAMPLETIME_640CYCLES_5, &raw_vbat);
    m->vsol_ok = adc_read_avg_checked(VSOL_SENSE_ADC_CH,      ADC_SAMPLETIME_640CYCLES_5, &raw_vsol);
    m->ntc_ok  = adc_read_avg_checked(NTC_SENSE_ADC_CH,       ADC_SAMPLETIME_640CYCLES_5, &raw_ntc);
    m->tmcu_ok = adc_read_avg_checked(ADC_CHANNEL_TEMPSENSOR, ADC_SAMPLETIME_640CYCLES_5, &raw_ts);

    adc_close();

    m->vdda_mV = vref_ok ? vdda_from_vrefint(raw_vref) : 0U;
    if (m->vdda_mV == 0U) {
        m->vbat_ok = false;
        m->vsol_ok = false;
        m->ntc_ok  = false;
        m->tmcu_ok = false;
        return false;
    }

    {
        const float k_bat = ((ADC_VBAT_R_TOP_OHM + ADC_VBAT_R_BOT_OHM) / ADC_VBAT_R_BOT_OHM) * ADC_VBAT_CAL_GAIN;
        const float k_sol = ((ADC_VSOL_R_TOP_OHM + ADC_VSOL_R_BOT_OHM) / ADC_VSOL_R_BOT_OHM) * ADC_VSOL_CAL_GAIN;

        if (m->vbat_ok) {
            const uint32_t vpin_bat = raw_to_mV(raw_vbat, m->vdda_mV);
            m->vbat_mV = (uint16_t)(((float)vpin_bat * k_bat) + 0.5f);
        }
        if (m->vsol_ok) {
            const uint32_t vpin_sol = raw_to_mV(raw_vsol, m->vdda_mV);
            m->vsol_mV = (uint16_t)(((float)vpin_sol * k_sol) + 0.5f);
        }
    }

    if (m->ntc_ok) {
        m->tntc_cC = ntc_raw_to_cC(raw_ntc);
        if (m->tntc_cC == ADC_INVALID_cC) {
            m->ntc_ok = false;
        }
    }
    if (m->tmcu_ok && (raw_ts != 0U)) {
        m->tmcu_cC = mcu_temp_cC(raw_ts, m->vdda_mV);
    } else {
        m->tmcu_ok = false;
    }

    /* Separación estricta: la protección solar solo confía en m->ntc_ok.
     * En telemetría se reporta NTC si es válida, o MCU como respaldo informativo. */
    if (m->ntc_ok) {
        m->tbat_cC  = m->tntc_cC;
        m->tbat_src = TBAT_SRC_NTC;
    } else if (m->tmcu_ok) {
        m->tbat_cC  = m->tmcu_cC;
        m->tbat_src = TBAT_SRC_MCU;
    }

    m->valid = (m->vdda_mV != 0U) && m->vbat_ok && m->vsol_ok;
    return m->valid;
}
