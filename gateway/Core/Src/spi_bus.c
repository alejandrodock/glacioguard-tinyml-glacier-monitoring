/**
 ******************************************************************************
 * @file    spi_bus.c
 * @brief   Árbitro del bus SPI compartido (ver spi_bus.h).
 *
 *  Relojes: PCLK2 = 85 MHz (APB2 /2) para SPI1; PCLK1 = 85 MHz para SPI3.
 *   - /256 -> 332 kHz  (inicialización SD, <= 400 kHz por especificación)
 *   - /16  -> 5.31 MHz (SX1276 y SD en régimen; seguro con cables de 10-15 cm)
 ******************************************************************************
 */
#include "spi_bus.h"

#define SPI_XFER_TIMEOUT_MS   10U

typedef struct {
    SPI_HandleTypeDef *hspi;
    GPIO_TypeDef      *cs_port;
    uint16_t           cs_pin;
    uint32_t           prescaler;     /* SPI_BAUDRATEPRESCALER_x actual */
} SpiDevDesc_t;

static SpiDevDesc_t s_dev[SPI_DEV_COUNT];

/* Dueño actual por bus físico (índice 0 = SPI1, 1 = SPI3). */
static volatile int8_t s_owner[2] = { -1, -1 };

static inline uint8_t bus_index(SPI_HandleTypeDef *h)
{
    return (h == &hspi1) ? 0U : 1U;
}

static void all_cs_high(void)
{
    HAL_GPIO_WritePin(LORA_NSS_GPIO_Port, LORA_NSS_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(SD_CS_GPIO_Port,    SD_CS_Pin,    GPIO_PIN_SET);
}

static void apply_prescaler(SPI_HandleTypeDef *h, uint32_t presc)
{
    if ((h->Instance->CR1 & SPI_CR1_BR) != presc) {
        /* BR solo puede cambiarse con SPE = 0. HAL re-habilita SPE en la
         * siguiente transferencia. Bucle acotado para evitar bloqueos. */
        uint32_t guard = 100000U;
        while ((h->Instance->SR & SPI_SR_BSY) && (guard > 0U)) { guard--; }
        __HAL_SPI_DISABLE(h);
        MODIFY_REG(h->Instance->CR1, SPI_CR1_BR, presc);
        h->Init.BaudRatePrescaler = presc;
    }
}

void SPI_Bus_Init(void)
{
    all_cs_high();

    s_dev[SPI_DEV_LORA].hspi      = &hspi1;
    s_dev[SPI_DEV_LORA].cs_port   = LORA_NSS_GPIO_Port;
    s_dev[SPI_DEV_LORA].cs_pin    = LORA_NSS_Pin;
    s_dev[SPI_DEV_LORA].prescaler = SPI_BAUDRATEPRESCALER_16;

#if GW_SD_USE_DEDICATED_SPI3
    s_dev[SPI_DEV_SD].hspi        = &hspi3;
#else
    s_dev[SPI_DEV_SD].hspi        = &hspi1;
#endif
    s_dev[SPI_DEV_SD].cs_port     = SD_CS_GPIO_Port;
    s_dev[SPI_DEV_SD].cs_pin      = SD_CS_Pin;
    s_dev[SPI_DEV_SD].prescaler   = SPI_BAUDRATEPRESCALER_256;
}

bool SPI_Bus_Acquire(SpiDev_t dev)
{
    SpiDevDesc_t *d = &s_dev[dev];
    uint8_t bi = bus_index(d->hspi);
    bool ok = false;

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_owner[bi] < 0 || s_owner[bi] == (int8_t)dev) {
        s_owner[bi] = (int8_t)dev;
        ok = true;
    }
    __set_PRIMASK(primask);

    if (ok) {
        /* Regla 2: ningún otro esclavo puede quedar seleccionado. */
        all_cs_high();
        apply_prescaler(d->hspi, d->prescaler);
    }
    return ok;
}

void SPI_Bus_Release(SpiDev_t dev)
{
    SpiDevDesc_t *d = &s_dev[dev];
    uint8_t bi = bus_index(d->hspi);

    HAL_GPIO_WritePin(d->cs_port, d->cs_pin, GPIO_PIN_SET);
    if (dev == SPI_DEV_SD) {
        /* Regla 4: 8 clocks con CS alto para que la SD libere MISO. */
        uint8_t ff = 0xFF, dummy;
        (void)HAL_SPI_TransmitReceive(d->hspi, &ff, &dummy, 1, SPI_XFER_TIMEOUT_MS);
    }

    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (s_owner[bi] == (int8_t)dev) {
        s_owner[bi] = -1;
    }
    __set_PRIMASK(primask);
}

void SPI_Bus_Select(SpiDev_t dev)
{
    HAL_GPIO_WritePin(s_dev[dev].cs_port, s_dev[dev].cs_pin, GPIO_PIN_RESET);
}

void SPI_Bus_Deselect(SpiDev_t dev)
{
    HAL_GPIO_WritePin(s_dev[dev].cs_port, s_dev[dev].cs_pin, GPIO_PIN_SET);
}

uint8_t SPI_Bus_Xfer(SpiDev_t dev, uint8_t tx)
{
    uint8_t rx = 0xFF;
    (void)HAL_SPI_TransmitReceive(s_dev[dev].hspi, &tx, &rx, 1, SPI_XFER_TIMEOUT_MS);
    return rx;
}

HAL_StatusTypeDef SPI_Bus_Transmit(SpiDev_t dev, const uint8_t *tx, uint16_t len)
{
    return HAL_SPI_Transmit(s_dev[dev].hspi, (uint8_t *)tx, len, SPI_XFER_TIMEOUT_MS + len / 64U);
}

HAL_StatusTypeDef SPI_Bus_Receive(SpiDev_t dev, uint8_t *rx, uint16_t len)
{
    /* En modo full-duplex HAL_SPI_Receive transmite el contenido de rx como
     * dummy; la SD exige MOSI = 1 (0xFF) mientras se leen datos. */
    for (uint16_t i = 0; i < len; i++) { rx[i] = 0xFF; }
    return HAL_SPI_TransmitReceive(s_dev[dev].hspi, rx, rx, len, SPI_XFER_TIMEOUT_MS + len / 64U);
}

void SPI_Bus_SetSdSpeed(bool fast)
{
    s_dev[SPI_DEV_SD].prescaler = fast ? SPI_BAUDRATEPRESCALER_16
                                       : SPI_BAUDRATEPRESCALER_256;
    /* Si la SD ya es dueña del bus, aplicar inmediatamente. */
    uint8_t bi = bus_index(s_dev[SPI_DEV_SD].hspi);
    if (s_owner[bi] == (int8_t)SPI_DEV_SD) {
        apply_prescaler(s_dev[SPI_DEV_SD].hspi, s_dev[SPI_DEV_SD].prescaler);
    }
}
