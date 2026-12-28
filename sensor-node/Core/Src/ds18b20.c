/**
 ******************************************************************************
 * @file    ds18b20.c
 * @brief   Protocolo 1-Wire (Maxim AN126) por bit-banging con DWT->CYCCNT.
 *          Corregido para temporización segura a 2 MHz y 80 MHz y margen de
 *          conversión bajo fallback LSI (840 ms).
 ******************************************************************************
 */
#include "ds18b20.h"
#include "system_clock.h"

#define OW_T_RESET_LOW        480U
#define OW_T_PRESENCE_SAMPLE   70U
#define OW_T_RESET_TAIL       410U
#define OW_T_SLOT              60U
#define OW_T_LOW_SHORT          2U   /* >= 1 us garantizado a 2 y 80 MHz     */
#define OW_T_READ_SAMPLE        8U   /* muestra en ~10-12 us (< 15 us máx)   */
#define OW_T_RECOVERY           4U

#define OW_LOW()       GG_PIN_CLR(OW_GPIO_PORT, OW_PIN)
#define OW_RELEASE()   GG_PIN_SET(OW_GPIO_PORT, OW_PIN)
#define OW_READ()      GG_PIN_READ(OW_GPIO_PORT, OW_PIN)

static uint32_t             s_cyc_per_us = 2U;
static DS18B20_Resolution_t s_res        = DS18B20_RES_12BIT;

static void ow_dwt_enable(void)
{
    if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0U) {
        CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    }
    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U) {
        DWT->CYCCNT = 0U;
        DWT->CTRL  |= DWT_CTRL_CYCCNTENA_Msk;
    }
}

static void ow_timing_refresh(void)
{
    ow_dwt_enable();
    s_cyc_per_us = SystemCoreClock / 1000000U;
    if (s_cyc_per_us == 0U) {
        s_cyc_per_us = 1U;
    }
}

static inline __attribute__((always_inline)) void ow_delay_us(uint32_t us)
{
    const uint32_t start  = DWT->CYCCNT;
    uint32_t       target = us * s_cyc_per_us;

    /* Solo compensar overhead en retardos largos; en pulsos cortos asegurar
     * siempre el mínimo físico del datasheet (>= 1 us). */
    if ((s_cyc_per_us <= 4U) && (target > 12U)) {
        target -= 6U;
    }
    while ((DWT->CYCCNT - start) < target) {
    }
}

static void ow_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    OW_RELEASE();

    gpio.Pin   = OW_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_OD;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(OW_GPIO_PORT, &gpio);
}

void DS18B20_DeInit(void)
{
    GPIO_InitTypeDef gpio = {0};

    gpio.Pin  = OW_PIN;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(OW_GPIO_PORT, &gpio);
}

bool DS18B20_Reset(void)
{
    bool presence;

    ow_timing_refresh();

    OW_RELEASE();
    ow_delay_us(5U);
    if (!OW_READ()) {
        return false;
    }

    OW_LOW();
    ow_delay_us(OW_T_RESET_LOW);

    __disable_irq();
    OW_RELEASE();
    ow_delay_us(OW_T_PRESENCE_SAMPLE);
    presence = !OW_READ();
    __enable_irq();

    ow_delay_us(OW_T_RESET_TAIL);
    return presence;
}

static void ow_write_bit(uint8_t bit)
{
    __disable_irq();
    OW_LOW();
    if (bit != 0U) {
        ow_delay_us(OW_T_LOW_SHORT);
        OW_RELEASE();
        ow_delay_us(OW_T_SLOT);
    } else {
        ow_delay_us(OW_T_SLOT);
        OW_RELEASE();
    }
    __enable_irq();
    ow_delay_us(OW_T_RECOVERY);
}

static uint8_t ow_read_bit(void)
{
    uint8_t bit;

    __disable_irq();
    OW_LOW();
    ow_delay_us(OW_T_LOW_SHORT);
    OW_RELEASE();
    ow_delay_us(OW_T_READ_SAMPLE);
    bit = OW_READ() ? 1U : 0U;
    __enable_irq();

    ow_delay_us(OW_T_SLOT - OW_T_READ_SAMPLE + OW_T_RECOVERY);
    return bit;
}

void DS18B20_WriteByte(uint8_t byte)
{
    for (uint8_t i = 0U; i < 8U; i++) {
        ow_write_bit(byte & 0x01U);
        byte >>= 1;
    }
}

uint8_t DS18B20_ReadByte(void)
{
    uint8_t byte = 0U;

    for (uint8_t i = 0U; i < 8U; i++) {
        byte >>= 1;
        if (ow_read_bit() != 0U) {
            byte |= 0x80U;
        }
    }
    return byte;
}

uint8_t DS18B20_CRC8(const uint8_t *data, uint8_t len)
{
    uint8_t crc = 0U;

    while (len-- != 0U) {
        uint8_t in = *data++;
        for (uint8_t i = 0U; i < 8U; i++) {
            const uint8_t mix = (uint8_t)((crc ^ in) & 0x01U);
            crc >>= 1;
            if (mix != 0U) {
                crc ^= 0x8CU;
            }
            in >>= 1;
        }
    }
    return crc;
}

static bool buffer_is_uniform(const uint8_t *buf, uint8_t len, uint8_t value)
{
    for (uint8_t i = 0U; i < len; i++) {
        if (buf[i] != value) {
            return false;
        }
    }
    return true;
}

DS18B20_Status_t DS18B20_ReadROM(uint8_t rom[8])
{
    if (!DS18B20_Reset()) {
        return DS18B20_ERR_NO_PRESENCE;
    }
    DS18B20_WriteByte(DS18B20_CMD_READ_ROM);
    for (uint8_t i = 0U; i < 8U; i++) {
        rom[i] = DS18B20_ReadByte();
    }
    if (buffer_is_uniform(rom, 8U, 0x00U) || buffer_is_uniform(rom, 8U, 0xFFU)) {
        return DS18B20_ERR_BUS_STUCK;
    }
    if (DS18B20_CRC8(rom, 7U) != rom[7]) {
        return DS18B20_ERR_CRC;
    }
    if (rom[0] != DS18B20_FAMILY_CODE) {
        return DS18B20_ERR_FAMILY;
    }
    return DS18B20_OK;
}

DS18B20_Status_t DS18B20_WriteScratchpad(uint8_t th, uint8_t tl, uint8_t cfg)
{
    if (!DS18B20_Reset()) {
        return DS18B20_ERR_NO_PRESENCE;
    }
    DS18B20_WriteByte(DS18B20_CMD_SKIP_ROM);
    DS18B20_WriteByte(DS18B20_CMD_WRITE_SCRATCHPAD);
    DS18B20_WriteByte(th);
    DS18B20_WriteByte(tl);
    DS18B20_WriteByte(cfg);
    return DS18B20_OK;
}

DS18B20_Status_t DS18B20_ReadScratchpad(uint8_t sp[DS18B20_SCRATCHPAD_LEN])
{
    if (!DS18B20_Reset()) {
        return DS18B20_ERR_NO_PRESENCE;
    }
    DS18B20_WriteByte(DS18B20_CMD_SKIP_ROM);
    DS18B20_WriteByte(DS18B20_CMD_READ_SCRATCHPAD);
    for (uint8_t i = 0U; i < DS18B20_SCRATCHPAD_LEN; i++) {
        sp[i] = DS18B20_ReadByte();
    }

    if (buffer_is_uniform(sp, DS18B20_SCRATCHPAD_LEN, 0x00U) ||
        buffer_is_uniform(sp, DS18B20_SCRATCHPAD_LEN, 0xFFU)) {
        return DS18B20_ERR_BUS_STUCK;
    }
    if (DS18B20_CRC8(sp, 8U) != sp[8]) {
        return DS18B20_ERR_CRC;
    }
    return DS18B20_OK;
}

DS18B20_Status_t DS18B20_StartConversion(void)
{
    if (!DS18B20_Reset()) {
        return DS18B20_ERR_NO_PRESENCE;
    }
    DS18B20_WriteByte(DS18B20_CMD_SKIP_ROM);
    DS18B20_WriteByte(DS18B20_CMD_CONVERT_T);
    return DS18B20_OK;
}

uint32_t DS18B20_ConversionTimeMs(void)
{
    /* Con LSI sin calibrar (hasta 34 kHz en rango térmico) añadimos +8 % de
     * margen para garantizar >= 750 ms reales a 12 bits. */
    const uint32_t extra = Clock_IsLSEActive() ? 0U : 60U;

    switch (s_res) {
        case DS18B20_RES_9BIT:  return 100U + (extra / 4U);
        case DS18B20_RES_10BIT: return 200U + (extra / 2U);
        case DS18B20_RES_11BIT: return 400U + extra;
        case DS18B20_RES_12BIT:
        default:                return 780U + extra;
    }
}

DS18B20_Status_t DS18B20_Init(DS18B20_Resolution_t res)
{
    uint8_t          rom[8];
    uint8_t          sp[DS18B20_SCRATCHPAD_LEN];
    DS18B20_Status_t st;

    ow_gpio_init();
    ow_timing_refresh();
    s_res = res;

    st = DS18B20_ReadROM(rom);
    if (st != DS18B20_OK) {
        return st;
    }

    st = DS18B20_WriteScratchpad(0x7FU, 0x80U, (uint8_t)res);
    if (st != DS18B20_OK) {
        return st;
    }

    st = DS18B20_ReadScratchpad(sp);
    if (st != DS18B20_OK) {
        return st;
    }
    return (sp[4] == (uint8_t)res) ? DS18B20_OK : DS18B20_ERR_CRC;
}

DS18B20_Status_t DS18B20_ReadTemperature(int16_t *temp_cC, DS18B20_WaitFn_t wait_fn)
{
    uint8_t          sp[DS18B20_SCRATCHPAD_LEN];
    DS18B20_Status_t st;
    int16_t          raw;
    int32_t          v;

    st = DS18B20_StartConversion();
    if (st != DS18B20_OK) {
        return st;
    }

    if (wait_fn != NULL) {
        wait_fn(DS18B20_ConversionTimeMs());
    } else {
        HAL_Delay(DS18B20_ConversionTimeMs());
    }

    st = DS18B20_ReadScratchpad(sp);
    if (st != DS18B20_OK) {
        return st;
    }

    raw = (int16_t)(((uint16_t)sp[1] << 8) | sp[0]);

    if (raw == 0x0550) {
        return DS18B20_ERR_POWER_ON_VALUE;
    }

    switch ((DS18B20_Resolution_t)sp[4]) {
        case DS18B20_RES_9BIT:  raw &= (int16_t)~0x0007; break;
        case DS18B20_RES_10BIT: raw &= (int16_t)~0x0003; break;
        case DS18B20_RES_11BIT: raw &= (int16_t)~0x0001; break;
        default: break;
    }

    v = (int32_t)raw * 25;
    v = (v >= 0) ? ((v + 2) / 4) : ((v - 2) / 4);
    *temp_cC = (int16_t)v;
    return DS18B20_OK;
}
