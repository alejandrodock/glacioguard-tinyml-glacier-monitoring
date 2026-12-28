/**
 ******************************************************************************
 * @file    power_manager.c
 * @brief   FSM de 4 tomas/envíos cada 24 h con 4 modelos TinyML INT8 (La Paz),
 *          Stop 2 real, protección solar térmica 0-45 °C y verificación de
 *          enlace LoRa con diagnóstico serial completo.
 ******************************************************************************
 */
#include "power_manager.h"
#include "system_clock.h"
#include "adc_monitor.h"
#include "ds18b20.h"
#include "lora_sx1276.h"
#include "tinyml_autoencoder.h"
#include <string.h>

RTC_HandleTypeDef hrtc;

static volatile bool s_rtc_fired = false;

static FSM_State_t        s_state       = FSM_STATE_BOOT;
static uint16_t           s_seq         = 0U;
static uint32_t           s_cycle       = 0U;
static uint8_t            s_slot        = 0U;   /* 0..3: 00h, 06h, 12h, 18h */
static bool               s_lora_ok     = false;
static bool               s_last_link   = false;
static bool               s_sample_ok   = false;
static bool               s_solar_cut   = false;
static int16_t            s_temp_cal_cC = 0;
static ADC_Measurements_t s_adc;
static TinyML_Result_t    s_ml;
static LoRa_LinkDiag_t    s_lora_diag;

/* ========================================================================== */
/*  RTC                                                                        */
/* ========================================================================== */
void Power_RTC_Init(void)
{
    RCC_PeriphCLKInitTypeDef pclk = {0};
    const bool lse = Clock_IsLSEActive();

    pclk.PeriphClockSelection = RCC_PERIPHCLK_RTC;
    pclk.RTCClockSelection    = lse ? RCC_RTCCLKSOURCE_LSE : RCC_RTCCLKSOURCE_LSI;
    if (HAL_RCCEx_PeriphCLKConfig(&pclk) != HAL_OK) {
        Error_Handler();
    }
    __HAL_RCC_RTC_ENABLE();
#ifdef __HAL_RCC_RTCAPB_CLK_ENABLE
    __HAL_RCC_RTCAPB_CLK_ENABLE();
#endif

    hrtc.Instance            = RTC;
    hrtc.Init.HourFormat     = RTC_HOURFORMAT_24;
    hrtc.Init.AsynchPrediv   = 127U;
    hrtc.Init.SynchPrediv    = lse ? 255U : 249U;
    hrtc.Init.OutPut         = RTC_OUTPUT_DISABLE;
    hrtc.Init.OutPutRemap    = RTC_OUTPUT_REMAP_NONE;
    hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    hrtc.Init.OutPutType     = RTC_OUTPUT_TYPE_OPENDRAIN;
    if (HAL_RTC_Init(&hrtc) != HAL_OK) {
        Error_Handler();
    }

    HAL_NVIC_SetPriority(RTC_WKUP_IRQn, GG_IRQ_PRIO_RTC_WKUP, 0U);
    HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);
}

void Power_RTC_ArmWakeup(uint32_t counter, uint32_t wakeup_clock)
{
    (void)HAL_RTCEx_DeactivateWakeUpTimer(&hrtc);
    __HAL_RTC_WAKEUPTIMER_CLEAR_FLAG(&hrtc, RTC_FLAG_WUTF);
    __HAL_RTC_WAKEUPTIMER_EXTI_CLEAR_FLAG();
    s_rtc_fired = false;

    if (HAL_RTCEx_SetWakeUpTimer_IT(&hrtc, counter & 0xFFFFU, wakeup_clock) != HAL_OK) {
        Error_Handler();
    }
}

void Power_RTC_DisarmWakeup(void)
{
    (void)HAL_RTCEx_DeactivateWakeUpTimer(&hrtc);
    s_rtc_fired = false;
}

bool Power_RTC_WakeupFired(void)
{
    return s_rtc_fired;
}

void HAL_RTCEx_WakeUpTimerEventCallback(RTC_HandleTypeDef *h)
{
    GG_UNUSED(h);
    s_rtc_fired = true;
}

/* ========================================================================== */
/*  VDD_SENS (PA3) y SOLAR_OFF (PA10)                                          */
/* ========================================================================== */
static void solar_off_write(bool cut)
{
    if (cut) {
        GG_PIN_SET(SOLAR_OFF_PORT, SOLAR_OFF_PIN);
    } else {
        GG_PIN_CLR(SOLAR_OFF_PORT, SOLAR_OFF_PIN);
    }
    s_solar_cut = cut;
}

void PowerManager_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();

    GG_PIN_CLR(VDD_SENS_PORT, VDD_SENS_PIN);
    solar_off_write(s_solar_cut);

    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Pin   = VDD_SENS_PIN;
    HAL_GPIO_Init(VDD_SENS_PORT, &gpio);
    gpio.Pin   = SOLAR_OFF_PIN;
    HAL_GPIO_Init(SOLAR_OFF_PORT, &gpio);
}

void PowerManager_SensorRail(bool on)
{
    if (on) {
        GG_PIN_SET(VDD_SENS_PORT, VDD_SENS_PIN);
        HAL_Delay(GG_VDD_SENS_SETTLE_MS);
    } else {
        DS18B20_DeInit();                         /* PA4 -> analógico       */
        GG_PIN_CLR(VDD_SENS_PORT, VDD_SENS_PIN);
    }
}

bool PowerManager_IsSolarCut(void)
{
    return s_solar_cut;
}

bool PowerManager_CheckSolarProtection(const ADC_Measurements_t *m)
{
    bool cut = s_solar_cut;

    /* Política segura ante fallo: sin NTC válida o sin lectura VBAT/ADC,
     * inhibir carga (PA10 = 1) para nunca cargar una celda fría o caliente. */
    if ((m == NULL) || !m->valid || !m->ntc_ok || !m->vbat_ok) {
        solar_off_write(true);
        return true;
    }

    {
        const int16_t t          = m->tntc_cC;
        const bool    too_cold   = (t < SOLAR_TBAT_COLD_CUT_cC);
        const bool    too_hot    = (t > SOLAR_TBAT_HOT_CUT_cC);
        const bool    overcharge = (m->vbat_mV >= SOLAR_VBAT_FULL_mV);
        const bool    temp_safe  = (t >= SOLAR_TBAT_COLD_REL_cC) &&
                                   (t <= SOLAR_TBAT_HOT_REL_cC);
        const bool    vbat_safe  = (m->vbat_mV <= SOLAR_VBAT_REL_mV);

        /* La protección térmica tiene prioridad absoluta sobre VSOLAR. */
        if (too_cold || too_hot || overcharge) {
            cut = true;
        } else if (temp_safe && vbat_safe) {
            cut = false;
        }
        /* Banda de histéresis (0..+2 °C, +42..+45 °C, 4.15..4.20 V): conservar. */
    }

    solar_off_write(cut);
    return cut;
}

/* ========================================================================== */
/*  Construcción de trama LoRa v2                                             */
/* ========================================================================== */
static int16_t float_to_cC(float c)
{
    float v = c * 100.0f;
    if (v > 32767.0f)  { v = 32767.0f; }
    if (v < -32767.0f) { v = -32767.0f; }
    return (int16_t)((v >= 0.0f) ? (v + 0.5f) : (v - 0.5f));
}

static bool vbat_critical(void)
{
    return s_adc.valid && s_adc.vbat_ok && (s_adc.vbat_mV < GG_VBAT_CRITICAL_mV);
}

static uint8_t build_frame(uint8_t *buf, uint8_t buf_len)
{
    GG_FrameHeader_t h;
    uint8_t          flags = 0U;
    uint8_t          pwr   = 0U;
    uint8_t          len;

    if (!Clock_IsLSEActive()) { flags |= GG_FLAG_LSE_FAIL; }

    h.node_id = (uint16_t)GG_NODE_ID;
    h.seq     = s_seq;

    if (s_sample_ok) {
        float rmse_m = s_ml.rmse_c * 1000.0f;
        if (rmse_m > 65534.0f) { rmse_m = 65534.0f; }

        h.temp_raw_cC = s_temp_cal_cC;
        h.temp_ae_cC  = float_to_cC(s_ml.denoised_c);
        h.rmse_mC     = (uint16_t)(rmse_m + 0.5f);
        if (s_ml.anomaly) { flags |= GG_FLAG_ANOMALY; }
    } else {
        flags        |= GG_FLAG_SENSOR_ERR;
        h.temp_raw_cC = INT16_MIN;
        h.temp_ae_cC  = INT16_MIN;
        h.rmse_mC     = 0xFFFFU;
    }

    h.vdda_mV = s_adc.vdda_mV;
    h.vbat_mV = s_adc.vbat_mV;
    h.vsol_mV = s_adc.vsol_mV;
    h.tbat_cC = s_adc.tbat_cC;

    if (s_solar_cut)                  { pwr |= GG_PWR_SOLAR_OFF; }
    if (vbat_critical())              { pwr |= GG_PWR_SURVIVAL; }
    if (!s_adc.valid || !s_adc.ntc_ok){ pwr |= GG_PWR_ADC_ERR; }
    if (s_last_link)                  { pwr |= GG_PWR_LINK_OK; }
    pwr |= (uint8_t)(((uint8_t)s_adc.tbat_src << GG_PWR_TBAT_SRC_Pos) & GG_PWR_TBAT_SRC_Msk);
    pwr |= (uint8_t)(((uint8_t)s_slot << GG_PWR_MODEL_SLOT_Pos) & GG_PWR_MODEL_SLOT_Msk);
    h.pwr_status = pwr;

    const bool want_latent   = (GG_ALWAYS_SEND_LATENT != 0U) || s_ml.anomaly;
    const bool attach_latent = s_sample_ok && want_latent &&
                               (s_ml.latent_len == TINYML_LATENT_MAX) &&
                               (buf_len >= (sizeof(h) + s_ml.latent_len));
    if (attach_latent) { flags |= GG_FLAG_LATENT; }

    h.ver_flags = (uint8_t)((GG_FRAME_VERSION << 4) | (flags & 0x0FU));
    memcpy(buf, &h, sizeof(h));
    len = (uint8_t)sizeof(h);

    if (attach_latent) {
        memcpy(&buf[len], s_ml.latent, s_ml.latent_len);
        len = (uint8_t)(len + s_ml.latent_len);
    }
    return len;
}

/* ========================================================================== */
/*  Estados FSM                                                               */
/* ========================================================================== */
static FSM_State_t state_sense(void)
{
    DS18B20_Status_t st     = DS18B20_ERR_NO_PRESENCE;
    int16_t          raw_cC = 0;

    (void)SystemClock_Config_2MHz_LP();

    /* Franja diaria actual (0..3 -> 4 tomas en 24 h: 00h, 06h, 12h, 18h). */
    s_slot = (uint8_t)(s_cycle % GG_SAMPLES_PER_24H);

    PowerManager_SensorRail(true);
    (void)ADC_Monitor_ReadAll(&s_adc);
    (void)PowerManager_CheckSolarProtection(&s_adc);

    for (uint32_t i = 0U; i < GG_SENSOR_MAX_RETRIES; i++) {
        st = DS18B20_Init(DS18B20_RES_12BIT);
        if (st == DS18B20_OK) {
            st = DS18B20_ReadTemperature(&raw_cC, Enter_Stop2_Mode_ms);
        }
        if (st == DS18B20_OK) {
            break;
        }
    }

    PowerManager_SensorRail(false);

    s_sample_ok = (st == DS18B20_OK);
    if (s_sample_ok) {
        const float t_cal = TinyML_Calibrate((float)raw_cC / 100.0f);
        s_temp_cal_cC = float_to_cC(t_cal);
        TinyML_PushSampleSlot(s_slot, t_cal);
    }

    GG_LOG("\r\n[TOMA %u/4 (24h) | ciclo=%lu] T_hielo=%d cC (st=%d) | "
           "VDDA=%u VBAT=%u VSOL=%u mV | Tbat=%d cC (src=%d ntc_ok=%d) | SOLAR_OFF=%d\r\n",
           (unsigned)(s_slot + 1U), (unsigned long)(s_cycle + 1U),
           (int)s_temp_cal_cC, (int)st,
           (unsigned)s_adc.vdda_mV, (unsigned)s_adc.vbat_mV, (unsigned)s_adc.vsol_mV,
           (int)s_adc.tbat_cC, (int)s_adc.tbat_src, (int)s_adc.ntc_ok, (int)s_solar_cut);

    return s_sample_ok ? FSM_STATE_INFER_RUN : FSM_STATE_TX_LORA;
}

static FSM_State_t state_infer(void)
{
    (void)SystemClock_Config_80MHz();
    TinyML_InferSlot(s_slot, &s_ml);
    (void)SystemClock_Config_2MHz_LP();

    GG_LOG("[TINYML] Modelo %u/3 (%s) | AE=%d cC | RMSE=%d mC (umbral=%d mC) | anomalia=%d | warmup=%d | ciclos=%lu\r\n",
           (unsigned)s_ml.model_slot,
           (s_ml.model_name != NULL) ? s_ml.model_name : "?",
           (int)float_to_cC(s_ml.denoised_c),
           (int)(s_ml.rmse_c * 1000.0f),
           (int)(s_ml.threshold_c * 1000.0f),
           (int)s_ml.anomaly, (int)s_ml.warmup, (unsigned long)s_ml.cycles);
    if (s_ml.latent_len == TINYML_LATENT_MAX) {
        GG_LOG("[TINYML] Latente(16xINT8, slot=%u): [%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d]\r\n",
               (unsigned)s_ml.model_slot,
               (int)s_ml.latent[0],  (int)s_ml.latent[1],  (int)s_ml.latent[2],  (int)s_ml.latent[3],
               (int)s_ml.latent[4],  (int)s_ml.latent[5],  (int)s_ml.latent[6],  (int)s_ml.latent[7],
               (int)s_ml.latent[8],  (int)s_ml.latent[9],  (int)s_ml.latent[10], (int)s_ml.latent[11],
               (int)s_ml.latent[12], (int)s_ml.latent[13], (int)s_ml.latent[14], (int)s_ml.latent[15]);
    }
    return FSM_STATE_TX_LORA;
}

static FSM_State_t state_tx(void)
{
    uint8_t       frame[sizeof(GG_FrameHeader_t) + TINYML_LATENT_MAX];
    uint8_t       len;
    bool          must_tx;
    LoRa_Status_t tx_st;

    s_cycle++;
    must_tx = ((s_cycle % GG_TX_EVERY_N_SAMPLES) == 0U) ||
              !s_sample_ok || (s_sample_ok && s_ml.anomaly);

    if (vbat_critical() && !(s_sample_ok && s_ml.anomaly)) {
        must_tx = ((s_cycle % GG_SURVIVAL_TX_DIV) == 0U);
    }

    LoRa_ExitLowPowerGPIO();

    if (must_tx) {
        if (!s_lora_ok) {
            s_lora_ok = (LoRa_Init() == LORA_OK);
        }
        if (s_lora_ok) {
            len = build_frame(frame, (uint8_t)sizeof(frame));
            GG_LED(true);
            tx_st = LoRa_SendWithAck(frame, len, (uint16_t)GG_NODE_ID, s_seq,
                                     LORA_TX_MAX_RETRIES, &s_lora_diag);
            GG_LED(false);

            if (tx_st == LORA_OK) {
                s_last_link = true;
            } else if (tx_st == LORA_ERR_NO_ACK) {
                s_last_link = false;
            } else {
                s_last_link = false;
                s_lora_ok   = false;
            }

            GG_LOG("[TX] seq=%u len=%u B (latent=%u B) | modelo=%u | st=%d\r\n",
                   (unsigned)s_seq, (unsigned)len,
                   (unsigned)((len > sizeof(GG_FrameHeader_t)) ? (len - sizeof(GG_FrameHeader_t)) : 0U),
                   (unsigned)s_slot, (int)tx_st);
            LoRa_PrintCharacteristics(&s_lora_diag);
            s_seq++;
        } else {
            s_last_link = false;
            memset(&s_lora_diag, 0, sizeof(s_lora_diag));
            s_lora_diag.reg_version = LoRa_ReadReg(SX1276_REG_VERSION);
            LoRa_PrintCharacteristics(&s_lora_diag);
        }
    }

    if (s_lora_ok) {
        LoRa_Sleep();
    }
    LoRa_EnterLowPowerGPIO();
    return FSM_STATE_STOP2;
}

void FSM_Init(void)
{
    PowerManager_Init();
    Power_RTC_Init();
    TinyML_Init();
    memset(&s_ml, 0, sizeof(s_ml));
    memset(&s_adc, 0, sizeof(s_adc));
    memset(&s_lora_diag, 0, sizeof(s_lora_diag));

    s_lora_ok = (LoRa_Init() == LORA_OK);
    LoRa_ReadCharacteristics(&s_lora_diag, (uint8_t)sizeof(GG_FrameHeader_t));

    GG_LOG("[BOOT] nodo=0x%04X | LSE=%d | SX1276=%d | periodo=%lu s (%u tomas/24h)\r\n",
           (unsigned)GG_NODE_ID, (int)Clock_IsLSEActive(), (int)s_lora_ok,
           (unsigned long)GG_SAMPLE_PERIOD_S, (unsigned)GG_SAMPLES_PER_24H);
    LoRa_PrintCharacteristics(&s_lora_diag);

    s_state = FSM_STATE_SENSE_LPRUN;
}

FSM_State_t FSM_GetState(void)
{
    return s_state;
}

void FSM_Run(void)
{
    for (;;) {
        switch (s_state) {
            case FSM_STATE_STOP2:
                Enter_Stop2_Mode(GG_SAMPLE_PERIOD_S);
                s_state = FSM_STATE_SENSE_LPRUN;
                break;

            case FSM_STATE_SENSE_LPRUN:
                s_state = state_sense();
                break;

            case FSM_STATE_INFER_RUN:
                s_state = state_infer();
                break;

            case FSM_STATE_TX_LORA:
                s_state = state_tx();
                break;

            case FSM_STATE_BOOT:
            default:
                FSM_Init();
                break;
        }
    }
}
