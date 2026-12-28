/**
 ******************************************************************************
 * @file    lora_sx1276.c
 * @brief   Driver SX1276 / LoRa-C1 V1.0 para máximo alcance (915-928 MHz,
 *          PA_BOOST +20 dBm, SF12, BW125, CR 4/8, LDRO, LNA Boost HF) con
 *          verificación de enlace por ACK (DIO0/DIO1) y diagnóstico serial.
 ******************************************************************************
 */
#include "lora_sx1276.h"
#include <string.h>

#define LORA_SPI_TIMEOUT_MS     15U
#define LORA_RESET_LOW_MS       2U      /* >= 100 us (datasheet §7.2.2, margen) */
#define LORA_RESET_WAIT_MS      10U     /* >= 5 ms antes de SPI (margen frío)   */
#define LORA_RSSI_OFFSET_HF     (-157)  /* SX1276 banda HF (868/915 MHz)        */

static SPI_HandleTypeDef hspi_lora;
static volatile bool     s_dio0_fired = false;
static volatile bool     s_dio1_fired = false;
static int8_t            s_power_dbm  = LORA_TX_POWER_DBM;
static bool              s_gpio_low_power = false;
static uint32_t          s_tx_total   = 0U;
static uint32_t          s_ack_total  = 0U;

/* -------------------------------------------------------------------------- */
/*  Capa de bajo nivel                                                        */
/* -------------------------------------------------------------------------- */
#define NSS_LOW()   GG_PIN_CLR(LORA_NSS_PORT, LORA_NSS_PIN)
#define NSS_HIGH()  GG_PIN_SET(LORA_NSS_PORT, LORA_NSS_PIN)
#define RST_LOW()   GG_PIN_CLR(LORA_RST_PORT, LORA_RST_PIN)
#define RST_HIZ()   GG_PIN_SET(LORA_RST_PORT, LORA_RST_PIN)   /* OD liberado */

static void lora_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* NSS (PB0): push-pull, reposo en ALTO (pull-up externo R6 = 100k). */
    NSS_HIGH();
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_MEDIUM;
    gpio.Pin   = LORA_NSS_PIN;
    HAL_GPIO_Init(LORA_NSS_PORT, &gpio);

    /* RESET (PA12): open-drain liberado = alta impedancia (nunca alto PP). */
    RST_HIZ();
    gpio.Mode  = GPIO_MODE_OUTPUT_OD;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Pin   = LORA_RST_PIN;
    HAL_GPIO_Init(LORA_RST_PORT, &gpio);

    /* SPI1: SCK PA5, MOSI PA7 -> AF5. PB6/PB7 siguen analógicos (SB16/SB18). */
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = LORA_SPI_AF;
    gpio.Pin       = LORA_SCK_PIN | LORA_MOSI_PIN;
    HAL_GPIO_Init(LORA_SPI_PORT, &gpio);

    /* MISO (PA6) con pull-down en actividad para no flotar cuando NSS=1. */
    gpio.Pull = GPIO_PULLDOWN;
    gpio.Pin  = LORA_MISO_PIN;
    HAL_GPIO_Init(LORA_SPI_PORT, &gpio);

    /* DIO0 (PA8) y DIO1 (PA9): EXTI flanco de subida, SIN PULL (contrato). */
    gpio.Mode      = GPIO_MODE_IT_RISING;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = 0U;
    gpio.Pin       = LORA_DIO0_PIN;
    HAL_GPIO_Init(LORA_DIO0_PORT, &gpio);
    gpio.Pin       = LORA_DIO1_PIN;
    HAL_GPIO_Init(LORA_DIO1_PORT, &gpio);

    __HAL_GPIO_EXTI_CLEAR_IT(LORA_DIO0_PIN | LORA_DIO1_PIN);
    HAL_NVIC_SetPriority(LORA_DIO_IRQn, GG_IRQ_PRIO_LORA_DIO, 0U);
    HAL_NVIC_EnableIRQ(LORA_DIO_IRQn);
    s_gpio_low_power = false;
}

void LoRa_EnterLowPowerGPIO(void)
{
    GPIO_InitTypeDef gpio = {0};

    if (s_gpio_low_power) {
        return;
    }

    HAL_NVIC_DisableIRQ(LORA_DIO_IRQn);
    __HAL_GPIO_EXTI_CLEAR_IT(LORA_DIO0_PIN | LORA_DIO1_PIN);

    /* Mantener PB0 (NSS) en alto (R6 100k a +3V3). */
    NSS_HIGH();

    /* SPI1 (PA5/6/7), RESET (PA12) y DIO0/1 (PA8/9) a analógico en Stop 2. */
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    gpio.Pin  = LORA_SCK_PIN | LORA_MISO_PIN | LORA_MOSI_PIN |
                LORA_RST_PIN | LORA_DIO0_PIN | LORA_DIO1_PIN;
    HAL_GPIO_Init(GPIOA, &gpio);

    __HAL_SPI_DISABLE(&hspi_lora);
    __HAL_RCC_SPI1_CLK_DISABLE();
    s_gpio_low_power = true;
}

void LoRa_ExitLowPowerGPIO(void)
{
    if (!s_gpio_low_power) {
        return;
    }
    __HAL_RCC_SPI1_CLK_ENABLE();
    lora_gpio_init();
    LoRa_AdaptSPIClock();
}

static uint32_t lora_spi_prescaler_for(uint32_t pclk_hz)
{
    uint32_t br = 0U;
    while ((br < 7U) && ((pclk_hz >> (br + 1U)) > LORA_SPI_MAX_HZ)) {
        br++;
    }
    return br << SPI_CR1_BR_Pos;
}

static LoRa_Status_t lora_spi_init(void)
{
    __HAL_RCC_SPI1_CLK_ENABLE();

    hspi_lora.Instance               = LORA_SPI_INSTANCE;
    hspi_lora.Init.Mode              = SPI_MODE_MASTER;
    hspi_lora.Init.Direction         = SPI_DIRECTION_2LINES;
    hspi_lora.Init.DataSize          = SPI_DATASIZE_8BIT;
    hspi_lora.Init.CLKPolarity       = SPI_POLARITY_LOW;    /* SPI modo 0   */
    hspi_lora.Init.CLKPhase          = SPI_PHASE_1EDGE;
    hspi_lora.Init.NSS               = SPI_NSS_SOFT;
    hspi_lora.Init.BaudRatePrescaler = lora_spi_prescaler_for(HAL_RCC_GetPCLK2Freq());
    hspi_lora.Init.FirstBit          = SPI_FIRSTBIT_MSB;
    hspi_lora.Init.TIMode            = SPI_TIMODE_DISABLE;
    hspi_lora.Init.CRCCalculation    = SPI_CRCCALCULATION_DISABLE;
    hspi_lora.Init.CRCPolynomial     = 7U;
    hspi_lora.Init.CRCLength         = SPI_CRC_LENGTH_DATASIZE;
    hspi_lora.Init.NSSPMode          = SPI_NSS_PULSE_DISABLE;

    return (HAL_SPI_Init(&hspi_lora) == HAL_OK) ? LORA_OK : LORA_ERR_SPI;
}

void LoRa_AdaptSPIClock(void)
{
    if (hspi_lora.Instance == NULL) {
        return;
    }
    const uint32_t br = lora_spi_prescaler_for(HAL_RCC_GetPCLK2Freq());
    uint32_t guard = 50000U;

    while (((hspi_lora.Instance->SR & SPI_SR_BSY) != 0U) && (guard > 0U)) {
        guard--;
    }
    __HAL_SPI_DISABLE(&hspi_lora);
    MODIFY_REG(hspi_lora.Instance->CR1, SPI_CR1_BR, br);
    hspi_lora.Init.BaudRatePrescaler = br;
}

uint8_t LoRa_ReadReg(uint8_t addr)
{
    uint8_t tx[2] = { (uint8_t)(addr & 0x7FU), 0x00U };
    uint8_t rx[2] = { 0U, 0U };

    if (s_gpio_low_power) {
        LoRa_ExitLowPowerGPIO();
    }
    NSS_LOW();
    (void)HAL_SPI_TransmitReceive(&hspi_lora, tx, rx, 2U, LORA_SPI_TIMEOUT_MS);
    NSS_HIGH();
    return rx[1];
}

void LoRa_WriteReg(uint8_t addr, uint8_t value)
{
    uint8_t tx[2] = { (uint8_t)(addr | 0x80U), value };

    if (s_gpio_low_power) {
        LoRa_ExitLowPowerGPIO();
    }
    NSS_LOW();
    (void)HAL_SPI_Transmit(&hspi_lora, tx, 2U, LORA_SPI_TIMEOUT_MS);
    NSS_HIGH();
}

static void lora_write_burst(uint8_t addr, const uint8_t *data, uint8_t len)
{
    uint8_t a = (uint8_t)(addr | 0x80U);

    if (s_gpio_low_power) {
        LoRa_ExitLowPowerGPIO();
    }
    NSS_LOW();
    (void)HAL_SPI_Transmit(&hspi_lora, &a, 1U, LORA_SPI_TIMEOUT_MS);
    (void)HAL_SPI_Transmit(&hspi_lora, (uint8_t *)data, len, LORA_SPI_TIMEOUT_MS);
    NSS_HIGH();
}

static void lora_read_burst(uint8_t addr, uint8_t *data, uint8_t len)
{
    uint8_t a = (uint8_t)(addr & 0x7FU);

    if (len == 0U) {
        return;
    }
    if (s_gpio_low_power) {
        LoRa_ExitLowPowerGPIO();
    }
    memset(data, 0, len);
    NSS_LOW();
    (void)HAL_SPI_Transmit(&hspi_lora, &a, 1U, LORA_SPI_TIMEOUT_MS);
    (void)HAL_SPI_Receive(&hspi_lora, data, len, LORA_SPI_TIMEOUT_MS);
    NSS_HIGH();
}

static void lora_set_mode(uint8_t mode)
{
    LoRa_WriteReg(SX1276_REG_OP_MODE, (uint8_t)(SX1276_LONG_RANGE_MODE | mode));
}

static void lora_hw_reset(void)
{
    RST_LOW();
    HAL_Delay(LORA_RESET_LOW_MS);       /* >= 1 ms (requisito: >= 100 us)    */
    RST_HIZ();
    HAL_Delay(LORA_RESET_WAIT_MS);
}

/* -------------------------------------------------------------------------- */
/*  Configuración del módem                                                   */
/* -------------------------------------------------------------------------- */
static uint8_t lora_bw_code(uint32_t bw_hz)
{
    switch (bw_hz) {
        case 7800UL:   return 0U;
        case 10400UL:  return 1U;
        case 15600UL:  return 2U;
        case 20800UL:  return 3U;
        case 31250UL:  return 4U;
        case 41700UL:  return 5U;
        case 62500UL:  return 6U;
        case 125000UL: return 7U;
        case 250000UL: return 8U;
        case 500000UL: return 9U;
        default:       return 7U;
    }
}

static uint32_t lora_bw_from_code(uint8_t code)
{
    static const uint32_t table[10] = {
        7800UL, 10400UL, 15600UL, 20800UL, 31250UL,
        41700UL, 62500UL, 125000UL, 250000UL, 500000UL
    };
    return (code < 10U) ? table[code] : 125000UL;
}

static bool lora_needs_ldro(void)
{
    /* LowDataRateOptimize obligatorio si T_sym > 16 ms. SF12/125k: 32.77 ms. */
    const uint32_t tsym_us = ((1UL << LORA_SPREADING_FACTOR) * 1000000UL) / LORA_BANDWIDTH_HZ;
    return tsym_us > 16000UL;
}

LoRa_Status_t LoRa_SetFrequency(uint32_t freq_hz)
{
    uint64_t frf;

    if ((freq_hz < LORA_FREQ_MIN_HZ) || (freq_hz > LORA_FREQ_MAX_HZ)) {
        return LORA_ERR_PARAM;
    }
    frf = ((uint64_t)freq_hz << 19) / SX1276_FXOSC_HZ;

    LoRa_WriteReg(SX1276_REG_FRF_MSB, (uint8_t)(frf >> 16));
    LoRa_WriteReg(SX1276_REG_FRF_MID, (uint8_t)(frf >> 8));
    LoRa_WriteReg(SX1276_REG_FRF_LSB, (uint8_t)(frf >> 0));
    return LORA_OK;
}

LoRa_Status_t LoRa_SetPower(int8_t dbm)
{
    /* PA_BOOST: +2..+17 dBm (PA_DAC=0x84), +18..+20 dBm (PA_DAC=0x87).
     * Semtech SX1276 §5.4.4: para +20 dBm usar PA_DAC=0x87 y OCP >= 140 mA
     * (0x1B = 240 mA evita recortes en picos de transmisión). */
    if ((dbm < 2) || (dbm > 20)) {
        return LORA_ERR_PARAM;
    }

    if (dbm > 17) {
        LoRa_WriteReg(SX1276_REG_PA_DAC, 0x87U);
        LoRa_WriteReg(SX1276_REG_OCP, 0x20U | 0x1BU);         /* OCP 240 mA */
        LoRa_WriteReg(SX1276_REG_PA_CONFIG,
                      (uint8_t)(SX1276_PA_BOOST | 0x70U | (uint8_t)(dbm - 5)));
    } else {
        LoRa_WriteReg(SX1276_REG_PA_DAC, 0x84U);
        LoRa_WriteReg(SX1276_REG_OCP, 0x20U | 0x0BU);         /* OCP 100 mA */
        LoRa_WriteReg(SX1276_REG_PA_CONFIG,
                      (uint8_t)(SX1276_PA_BOOST | 0x70U | (uint8_t)(dbm - 2)));
    }
    s_power_dbm = dbm;
    return LORA_OK;
}

LoRa_Status_t LoRa_Init(void)
{
    uint8_t mc1;
    uint8_t mc2;
    uint8_t mc3;
    uint8_t ver;

    lora_gpio_init();
    if (lora_spi_init() != LORA_OK) {
        return LORA_ERR_SPI;
    }
    lora_hw_reset();

    ver = LoRa_ReadReg(SX1276_REG_VERSION);
    if (ver != SX1276_VERSION_EXPECTED) {
        return LORA_ERR_VERSION;
    }

    /* Cambiar LongRangeMode solo en Sleep (SX1276 §4.1.3). */
    LoRa_WriteReg(SX1276_REG_OP_MODE, SX1276_MODE_SLEEP);
    HAL_Delay(2U);
    lora_set_mode(SX1276_MODE_SLEEP);
    HAL_Delay(2U);
    if ((LoRa_ReadReg(SX1276_REG_OP_MODE) & SX1276_LONG_RANGE_MODE) == 0U) {
        return LORA_ERR_SPI;
    }
    lora_set_mode(SX1276_MODE_STDBY);
    HAL_Delay(1U);

    if (LoRa_SetFrequency(LORA_FREQUENCY_HZ) != LORA_OK) {
        LoRa_Sleep();
        return LORA_ERR_PARAM;
    }

    LoRa_WriteReg(SX1276_REG_FIFO_TX_BASE_ADDR, 0x00U);
    LoRa_WriteReg(SX1276_REG_FIFO_RX_BASE_ADDR, 0x00U);

    /* LNA ganancia máxima G1 (001) + LnaBoostHf 150 % (11) para recepción ACK. */
    LoRa_WriteReg(SX1276_REG_LNA, 0x23U);

    /* ModemConfig1: BW[7:4] | CR[3:1] | ImplicitHeader[0]=0 */
    mc1 = (uint8_t)((lora_bw_code(LORA_BANDWIDTH_HZ) << 4) |
                    ((LORA_CODING_RATE_DEN - 4U) << 1));
    /* ModemConfig2: SF[7:4] | TxContinuous[3]=0 | RxPayloadCrcOn[2]=1 | SymbTimeoutMsb[1:0]=0 */
    mc2 = (uint8_t)((LORA_SPREADING_FACTOR << 4) | 0x04U);
    /* ModemConfig3: LDRO[3] | AgcAutoOn[2] */
    mc3 = (uint8_t)((lora_needs_ldro() ? 0x08U : 0x00U) | 0x04U);

    LoRa_WriteReg(SX1276_REG_MODEM_CONFIG_1, mc1);
    LoRa_WriteReg(SX1276_REG_MODEM_CONFIG_2, mc2);
    LoRa_WriteReg(SX1276_REG_MODEM_CONFIG_3, mc3);

    /* Optimización oficial SX1276 para SF7..SF12 (datasheet tabla 41). */
    LoRa_WriteReg(SX1276_REG_DETECT_OPTIMIZE, 0xC3U);
    LoRa_WriteReg(SX1276_REG_DETECTION_THRESHOLD, 0x0AU);
    LoRa_WriteReg(SX1276_REG_SYMB_TIMEOUT_LSB, 0xFFU);
    LoRa_WriteReg(SX1276_REG_MAX_PAYLOAD_LENGTH, 0xFFU);

    /* IQ normal (sin inversión), garantizado explícitamente. */
    LoRa_WriteReg(SX1276_REG_INVERT_IQ, SX1276_INVERT_IQ_NORMAL);
    LoRa_WriteReg(SX1276_REG_INVERT_IQ2, SX1276_INVERT_IQ2_NORMAL);

    LoRa_WriteReg(SX1276_REG_PREAMBLE_MSB, (uint8_t)(LORA_PREAMBLE_LEN >> 8));
    LoRa_WriteReg(SX1276_REG_PREAMBLE_LSB, (uint8_t)(LORA_PREAMBLE_LEN & 0xFFU));
    LoRa_WriteReg(SX1276_REG_SYNC_WORD, LORA_SYNC_WORD);

    LoRa_WriteReg(SX1276_REG_PA_RAMP, 0x09U);         /* 40 us                */
    if (LoRa_SetPower(LORA_TX_POWER_DBM) != LORA_OK) {
        LoRa_Sleep();
        return LORA_ERR_PARAM;
    }

    LoRa_WriteReg(SX1276_REG_DIO_MAPPING_1, 0x40U);   /* DIO0=TxDone          */
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS_MASK, 0x00U);
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS, 0xFFU);

    if (LoRa_ReadReg(SX1276_REG_MODEM_CONFIG_2) != mc2) {
        LoRa_Sleep();
        return LORA_ERR_SPI;
    }

    LoRa_Sleep();
    return LORA_OK;
}

/* -------------------------------------------------------------------------- */
/*  Transmisión, medición de ruido y ventana RX de confirmación (ACK)         */
/* -------------------------------------------------------------------------- */
uint32_t LoRa_TimeOnAirMs(uint8_t payload_len)
{
    const int32_t  sf      = (int32_t)LORA_SPREADING_FACTOR;
    const int32_t  de      = lora_needs_ldro() ? 1 : 0;
    const int32_t  cr      = (int32_t)LORA_CODING_RATE_DEN - 4;
    const uint32_t tsym_us = ((1UL << LORA_SPREADING_FACTOR) * 1000000UL) / LORA_BANDWIDTH_HZ;
    const int32_t  num     = (8 * (int32_t)payload_len) - (4 * sf) + 28 + 16;
    const int32_t  den     = 4 * (sf - (2 * de));
    int32_t        n_pl    = 8;
    uint32_t       t_us;

    if (num > 0) {
        n_pl += ((num + den - 1) / den) * (cr + 4);
    }

    t_us  = ((LORA_PREAMBLE_LEN * 4UL + 17UL) * tsym_us) / 4UL;
    t_us += (uint32_t)n_pl * tsym_us;
    return (t_us + 999UL) / 1000UL;
}

void LoRa_OnDIO0_IRQ(void)
{
    s_dio0_fired = true;
}

void LoRa_OnDIO1_IRQ(void)
{
    s_dio1_fired = true;
}

void LoRa_Sleep(void)
{
    lora_set_mode(SX1276_MODE_SLEEP);
}

static int16_t lora_sample_noise_rssi(void)
{
    int32_t acc = 0;

    lora_set_mode(SX1276_MODE_STDBY);
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS, 0xFFU);
    lora_set_mode(SX1276_MODE_RXCONTINUOUS);
    HAL_Delay(5U);
    for (uint32_t i = 0U; i < 4U; i++) {
        acc += (int32_t)LORA_RSSI_OFFSET_HF + (int32_t)LoRa_ReadReg(SX1276_REG_RSSI_VALUE);
        HAL_Delay(1U);
    }
    lora_set_mode(SX1276_MODE_STDBY);
    return (int16_t)(acc / 4);
}

static int32_t lora_read_fei_hz(uint32_t bw_hz)
{
    uint32_t raw = ((uint32_t)(LoRa_ReadReg(SX1276_REG_FEI_MSB) & 0x0FU) << 16) |
                   ((uint32_t)LoRa_ReadReg(SX1276_REG_FEI_MID) << 8) |
                   ((uint32_t)LoRa_ReadReg(SX1276_REG_FEI_LSB));
    int32_t  sraw = (raw & 0x80000UL) ? (int32_t)(raw | 0xFFF00000UL) : (int32_t)raw;
    /* FEI_Hz = (sraw * 2^24 / 32e6) * (BW / 500000) = sraw * 0.524288 * BW / 500000 */
    int64_t  num = (int64_t)sraw * 524288LL * (int64_t)bw_hz;
    return (int32_t)(num / 500000000000LL);
}

static void lora_wait_wfi_step(void)
{
    HAL_PWR_EnterSLEEPMode(
        (READ_BIT(PWR->CR1, PWR_CR1_LPR) != 0U) ? PWR_LOWPOWERREGULATOR_ON
                                                : PWR_MAINREGULATOR_ON,
        PWR_SLEEPENTRY_WFI);
}

LoRa_Status_t LoRa_SendPacket(const uint8_t *payload, uint8_t len)
{
    uint32_t t0;
    uint32_t timeout_ms;
    uint8_t  irq;

    if ((payload == NULL) || (len == 0U)) {
        return LORA_ERR_PARAM;
    }

    if (s_gpio_low_power) {
        LoRa_ExitLowPowerGPIO();
    }
    LoRa_AdaptSPIClock();
    lora_set_mode(SX1276_MODE_STDBY);

    LoRa_WriteReg(SX1276_REG_DIO_MAPPING_1, 0x40U);   /* DIO0 = TxDone       */
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS_MASK, (uint8_t)~SX1276_IRQ_TX_DONE);
    LoRa_WriteReg(SX1276_REG_FIFO_ADDR_PTR, 0x00U);
    lora_write_burst(SX1276_REG_FIFO, payload, len);
    LoRa_WriteReg(SX1276_REG_PAYLOAD_LENGTH, len);
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS, 0xFFU);

    s_dio0_fired = false;
    s_dio1_fired = false;
    const uint32_t toa_ms = LoRa_TimeOnAirMs(len);
    timeout_ms            = ((toa_ms * 3U) / 2U) + 200U;
    __HAL_GPIO_EXTI_CLEAR_IT(LORA_DIO0_PIN | LORA_DIO1_PIN);

    lora_set_mode(SX1276_MODE_TX);
    t0 = HAL_GetTick();
    uint32_t last_poll = t0;

    while (!s_dio0_fired) {
        const uint32_t elapsed = HAL_GetTick() - t0;
        if (elapsed > timeout_ms) {
            break;
        }
        /* Respaldo por nivel de DIO0 o polling tras ToA: evita esperar el
         * timeout completo y perder la ventana de ACK si se perdiera un flanco. */
        if (GG_PIN_READ(LORA_DIO0_PORT, LORA_DIO0_PIN)) {
            if ((LoRa_ReadReg(SX1276_REG_IRQ_FLAGS) & SX1276_IRQ_TX_DONE) != 0U) {
                break;
            }
        } else if ((elapsed >= toa_ms) && ((HAL_GetTick() - last_poll) >= 20U)) {
            last_poll = HAL_GetTick();
            if ((LoRa_ReadReg(SX1276_REG_IRQ_FLAGS) & SX1276_IRQ_TX_DONE) != 0U) {
                break;
            }
        }
        lora_wait_wfi_step();
    }

    irq = LoRa_ReadReg(SX1276_REG_IRQ_FLAGS);
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS, 0xFFU);
    LoRa_Sleep();

    return ((irq & SX1276_IRQ_TX_DONE) != 0U) ? LORA_OK : LORA_ERR_TIMEOUT;
}

static bool lora_wait_ack(uint16_t node_id, uint16_t seq, uint32_t window_ms,
                          LoRa_LinkDiag_t *diag)
{
    uint8_t  rxbuf[16];
    uint32_t t0;
    uint8_t  irq;
    bool     got_ack = false;

    lora_set_mode(SX1276_MODE_STDBY);
    HAL_Delay(1U);
    /* DIO0 = RxDone ([7:6]=00), DIO1 = RxTimeout ([5:4]=00). */
    LoRa_WriteReg(SX1276_REG_DIO_MAPPING_1, 0x00U);
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS_MASK,
                  (uint8_t)~(SX1276_IRQ_RX_DONE | SX1276_IRQ_RX_TIMEOUT | SX1276_IRQ_PAYLOAD_CRC_ERR));
    LoRa_WriteReg(SX1276_REG_FIFO_RX_BASE_ADDR, 0x00U);
    LoRa_WriteReg(SX1276_REG_FIFO_ADDR_PTR, 0x00U);
    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS, 0xFFU);

    s_dio0_fired = false;
    s_dio1_fired = false;
    __HAL_GPIO_EXTI_CLEAR_IT(LORA_DIO0_PIN | LORA_DIO1_PIN);

    lora_set_mode(SX1276_MODE_RXCONTINUOUS);
    t0 = HAL_GetTick();

    while ((HAL_GetTick() - t0) < window_ms) {
        if (s_dio0_fired || GG_PIN_READ(LORA_DIO0_PORT, LORA_DIO0_PIN)) {
            irq = LoRa_ReadReg(SX1276_REG_IRQ_FLAGS);
            LoRa_WriteReg(SX1276_REG_IRQ_FLAGS, 0xFFU);
            s_dio0_fired = false;

            if (((irq & SX1276_IRQ_RX_DONE) != 0U) &&
                ((irq & SX1276_IRQ_PAYLOAD_CRC_ERR) == 0U) &&
                ((LoRa_ReadReg(SX1276_REG_HOP_CHANNEL) & SX1276_HOP_CRC_ON_PAYLOAD) != 0U)) {
                const uint8_t nb   = LoRa_ReadReg(SX1276_REG_RX_NB_BYTES);
                const uint8_t curr = LoRa_ReadReg(SX1276_REG_FIFO_RX_CURR_ADDR);
                const uint8_t rd   = (nb < (uint8_t)sizeof(rxbuf)) ? nb : (uint8_t)sizeof(rxbuf);

                LoRa_WriteReg(SX1276_REG_FIFO_ADDR_PTR, curr);
                lora_read_burst(SX1276_REG_FIFO, rxbuf, rd);

                if ((nb >= LORA_ACK_FRAME_LEN) &&
                    (rxbuf[0] == LORA_ACK_MAGIC) &&
                    (rxbuf[1] == GG_FRAME_VERSION)) {
                    const uint16_t rx_id  = (uint16_t)rxbuf[2] | ((uint16_t)rxbuf[3] << 8);
                    const uint16_t rx_seq = (uint16_t)rxbuf[4] | ((uint16_t)rxbuf[5] << 8);
                    if ((rx_id == node_id) && (rx_seq == seq)) {
                        const int8_t  snr_raw  = (int8_t)LoRa_ReadReg(SX1276_REG_PKT_SNR_VALUE);
                        const uint8_t rssi_raw = LoRa_ReadReg(SX1276_REG_PKT_RSSI_VALUE);
                        int16_t       rssi_dbm;

                        if (snr_raw >= 0) {
                            rssi_dbm = (int16_t)(LORA_RSSI_OFFSET_HF + (((int32_t)rssi_raw * 16) / 15));
                        } else {
                            rssi_dbm = (int16_t)(LORA_RSSI_OFFSET_HF + (int32_t)rssi_raw + ((int32_t)snr_raw / 4));
                        }

                        if (diag != NULL) {
                            diag->link_ok       = true;
                            diag->ack_rssi_dbm  = rssi_dbm;
                            diag->ack_snr_db_x4 = (int16_t)snr_raw;
                            diag->ack_fei_hz    = lora_read_fei_hz(LORA_BANDWIDTH_HZ);
                        }
                        got_ack = true;
                        break;
                    }
                }
            }
        }
        if (s_dio1_fired) {
            /* Confirmar RxTimeout real en el registro (evita falsos disparos EMI en PA9 sin pull). */
            s_dio1_fired = false;
            if ((LoRa_ReadReg(SX1276_REG_IRQ_FLAGS) & SX1276_IRQ_RX_TIMEOUT) != 0U) {
                break;
            }
        }
        lora_wait_wfi_step();
    }

    LoRa_WriteReg(SX1276_REG_IRQ_FLAGS, 0xFFU);
    LoRa_Sleep();
    return got_ack;
}

void LoRa_ReadCharacteristics(LoRa_LinkDiag_t *diag, uint8_t sample_payload_len)
{
    uint32_t frf;
    uint8_t  bw_code;

    if (diag == NULL) {
        return;
    }
    if (s_gpio_low_power) {
        LoRa_ExitLowPowerGPIO();
    }
    LoRa_AdaptSPIClock();

    diag->reg_version   = LoRa_ReadReg(SX1276_REG_VERSION);
    diag->chip_ok       = (diag->reg_version == SX1276_VERSION_EXPECTED);
    diag->reg_opmode    = LoRa_ReadReg(SX1276_REG_OP_MODE);
    diag->reg_pa_config = LoRa_ReadReg(SX1276_REG_PA_CONFIG);
    diag->reg_pa_dac    = LoRa_ReadReg(SX1276_REG_PA_DAC);
    diag->reg_ocp       = LoRa_ReadReg(SX1276_REG_OCP);
    diag->reg_lna       = LoRa_ReadReg(SX1276_REG_LNA);
    diag->reg_mc1       = LoRa_ReadReg(SX1276_REG_MODEM_CONFIG_1);
    diag->reg_mc2       = LoRa_ReadReg(SX1276_REG_MODEM_CONFIG_2);
    diag->reg_mc3       = LoRa_ReadReg(SX1276_REG_MODEM_CONFIG_3);
    diag->sync_word     = LoRa_ReadReg(SX1276_REG_SYNC_WORD);

    frf = ((uint32_t)LoRa_ReadReg(SX1276_REG_FRF_MSB) << 16) |
          ((uint32_t)LoRa_ReadReg(SX1276_REG_FRF_MID) << 8) |
          ((uint32_t)LoRa_ReadReg(SX1276_REG_FRF_LSB));
    diag->freq_hz      = (uint32_t)(((uint64_t)frf * SX1276_FXOSC_HZ) >> 19);

    bw_code            = (uint8_t)((diag->reg_mc1 >> 4) & 0x0FU);
    diag->bw_hz        = lora_bw_from_code(bw_code);
    diag->cr_den       = (uint8_t)(4U + ((diag->reg_mc1 >> 1) & 0x07U));
    diag->sf           = (uint8_t)((diag->reg_mc2 >> 4) & 0x0FU);
    diag->ldro_on      = ((diag->reg_mc3 & 0x08U) != 0U);
    diag->preamble_len = (uint16_t)(((uint16_t)LoRa_ReadReg(SX1276_REG_PREAMBLE_MSB) << 8) |
                                    LoRa_ReadReg(SX1276_REG_PREAMBLE_LSB));
    diag->tx_power_dbm = s_power_dbm;
    diag->toa_ms       = LoRa_TimeOnAirMs((sample_payload_len > 0U) ? sample_payload_len : 20U);
    diag->noise_rssi_dbm = diag->chip_ok ? lora_sample_noise_rssi() : -157;
    diag->tx_total     = s_tx_total;
    diag->ack_total    = s_ack_total;

    LoRa_Sleep();
}

LoRa_Status_t LoRa_SendWithAck(const uint8_t *payload, uint8_t len,
                               uint16_t node_id, uint16_t seq,
                               uint8_t max_retries, LoRa_LinkDiag_t *diag)
{
    LoRa_LinkDiag_t local;
    LoRa_LinkDiag_t *d = (diag != NULL) ? diag : &local;
    LoRa_Status_t    st = LORA_ERR_TIMEOUT;

    memset(d, 0, sizeof(*d));
    if (max_retries == 0U) {
        max_retries = 1U;
    }

    LoRa_ReadCharacteristics(d, len);
    if (!d->chip_ok) {
        return LORA_ERR_VERSION;
    }

    for (uint8_t attempt = 1U; attempt <= max_retries; attempt++) {
        d->attempts = attempt;
        st = LoRa_SendPacket(payload, len);
        if (st != LORA_OK) {
            d->tx_done_ok = false;
            HAL_Delay(LORA_ACK_RETRY_GAP_MS);
            continue;
        }
        d->tx_done_ok = true;
        s_tx_total++;
        d->tx_total = s_tx_total;

        if (lora_wait_ack(node_id, seq, LORA_ACK_WINDOW_MS, d)) {
            s_ack_total++;
            d->ack_total = s_ack_total;
            return LORA_OK;
        }

        if (attempt < max_retries) {
            HAL_Delay(LORA_ACK_RETRY_GAP_MS);
        }
    }

    d->link_ok = false;
    return d->tx_done_ok ? LORA_ERR_NO_ACK : st;
}

static uint16_t ocp_reg_to_mA(uint8_t reg_ocp)
{
    uint8_t trim = reg_ocp & 0x1FU;
    if (trim <= 15U) {
        return (uint16_t)(45U + (5U * trim));
    }
    if (trim <= 27U) {
        return (uint16_t)((10U * trim) - 30U);
    }
    return 240U;
}

void LoRa_PrintCharacteristics(const LoRa_LinkDiag_t *d)
{
    if (d == NULL) {
        return;
    }
    GG_LOG("--------------- [LORA SX1276 / LoRa-C1 V1.0] ---------------\r\n");
    GG_LOG("Chip: %s (RegVersion=0x%02X, OpMode=0x%02X) | PA: %s +%d dBm (PA_DAC=0x%02X, OCP=%u mA)\r\n",
           d->chip_ok ? "OK" : "ERROR",
           (unsigned)d->reg_version, (unsigned)d->reg_opmode,
           ((d->reg_pa_config & SX1276_PA_BOOST) != 0U) ? "PA_BOOST" : "RFO",
           (int)d->tx_power_dbm, (unsigned)d->reg_pa_dac, (unsigned)ocp_reg_to_mA(d->reg_ocp));
    GG_LOG("RF: Frec=%lu Hz | SF%u | BW=%lu Hz | CR=4/%u | LDRO=%s | Pre=%u | Sync=0x%02X | CRC=%s | IQ=NORM | LNA=0x%02X\r\n",
           (unsigned long)d->freq_hz, (unsigned)d->sf, (unsigned long)d->bw_hz,
           (unsigned)d->cr_den, d->ldro_on ? "ON" : "OFF",
           (unsigned)d->preamble_len, (unsigned)d->sync_word,
           ((d->reg_mc2 & 0x04U) != 0U) ? "ON" : "OFF", (unsigned)d->reg_lna);
    GG_LOG("Canal: Ruido=%d dBm | ToA=%lu ms | TxDone=%s | Intentos=%u\r\n",
           (int)d->noise_rssi_dbm, (unsigned long)d->toa_ms,
           d->tx_done_ok ? "OK" : "FALLO", (unsigned)d->attempts);

    if (!d->chip_ok) {
        GG_LOG("ENLACE: NO HAY ENLACE (MODULO SX1276 NO DETECTADO EN SPI1)\r\n");
    } else if (d->link_ok) {
        const int16_t snr_int = d->ack_snr_db_x4 / 4;
        const int16_t snr_rem = ((d->ack_snr_db_x4 >= 0) ? (d->ack_snr_db_x4 % 4)
                                                         : ((-d->ack_snr_db_x4) % 4)) * 25;
        GG_LOG("ENLACE: CON ENLACE (ACK OK) | RSSI=%d dBm | SNR=%s%d.%02d dB | FEI=%ld Hz | Exito=%lu/%lu\r\n",
               (int)d->ack_rssi_dbm,
               (d->ack_snr_db_x4 < 0 && snr_int == 0) ? "-" : "",
               (int)snr_int, (int)snr_rem,
               (long)d->ack_fei_hz,
               (unsigned long)d->ack_total, (unsigned long)d->tx_total);
    } else {
        GG_LOG("ENLACE: SIN ENLACE (TX %s, SIN ACK DEL GATEWAY) | Exito=%lu/%lu\r\n",
               d->tx_done_ok ? "ENVIADO" : "FALLIDO",
               (unsigned long)d->ack_total, (unsigned long)d->tx_total);
    }
    GG_LOG("------------------------------------------------------------\r\n");
}
