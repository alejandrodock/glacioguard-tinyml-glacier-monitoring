/**
 ******************************************************************************
 * @file    stm32g4xx_hal_msp.c
 * @brief   Inicialización de bajo nivel (GPIO AF, relojes, NVIC) de periféricos.
 ******************************************************************************
 */
#include "main.h"

void HAL_MspInit(void)
{
    __HAL_RCC_SYSCFG_CLK_ENABLE();
    __HAL_RCC_PWR_CLK_ENABLE();

    /* CRÍTICO en STM32G4: los pines UCPD1 (PB4 = CC2, PB6 = CC1) arrancan con
     * resistencias pull-down "dead battery" (~5.1 kΩ). En PB6 (I2C1_SCL) eso
     * forma un divisor con el pull-up de 4.7 kΩ y degrada el nivel alto;
     * en PB4 (SPI3_MISO opcional) carga la línea. Se desactivan aquí. */
    HAL_PWREx_DisableUCPDDeadBattery();
}

/* ---- SPI1 (PA5/PA6/PA7) y SPI3 opcional (PB3/PB4/PB5) ------------------- */
void HAL_SPI_MspInit(SPI_HandleTypeDef *hspi)
{
    GPIO_InitTypeDef g = {0};

    if (hspi->Instance == SPI1) {
        __HAL_RCC_SPI1_CLK_ENABLE();
        __HAL_RCC_GPIOA_CLK_ENABLE();
        g.Pin       = SPI1_SCK_Pin | SPI1_MOSI_Pin;
        g.Mode      = GPIO_MODE_AF_PP;
        g.Pull      = GPIO_NOPULL;
        g.Speed     = GPIO_SPEED_FREQ_HIGH;
        g.Alternate = GPIO_AF5_SPI1;
        HAL_GPIO_Init(SPI1_GPIO_Port, &g);

        /* MISO con pull-up: estado definido cuando ningún esclavo maneja la
         * línea (la SD exige DO en alto en reposo, y evita lecturas flotantes). */
        g.Pin  = SPI1_MISO_Pin;
        g.Pull = GPIO_PULLUP;
        HAL_GPIO_Init(SPI1_GPIO_Port, &g);
    }
#if GW_SD_USE_DEDICATED_SPI3
    else if (hspi->Instance == SPI3) {
        __HAL_RCC_SPI3_CLK_ENABLE();
        __HAL_RCC_GPIOB_CLK_ENABLE();
        g.Pin       = SPI3_SCK_Pin | SPI3_MOSI_Pin;
        g.Mode      = GPIO_MODE_AF_PP;
        g.Pull      = GPIO_NOPULL;
        g.Speed     = GPIO_SPEED_FREQ_HIGH;
        g.Alternate = GPIO_AF6_SPI3;
        HAL_GPIO_Init(SPI3_GPIO_Port, &g);

        g.Pin  = SPI3_MISO_Pin;
        g.Pull = GPIO_PULLUP;
        HAL_GPIO_Init(SPI3_GPIO_Port, &g);
    }
#endif
}

void HAL_SPI_MspDeInit(SPI_HandleTypeDef *hspi)
{
    if (hspi->Instance == SPI1) {
        __HAL_RCC_SPI1_CLK_DISABLE();
        HAL_GPIO_DeInit(SPI1_GPIO_Port, SPI1_SCK_Pin | SPI1_MISO_Pin | SPI1_MOSI_Pin);
    }
#if GW_SD_USE_DEDICATED_SPI3
    else if (hspi->Instance == SPI3) {
        __HAL_RCC_SPI3_CLK_DISABLE();
        HAL_GPIO_DeInit(SPI3_GPIO_Port, SPI3_SCK_Pin | SPI3_MISO_Pin | SPI3_MOSI_Pin);
    }
#endif
}

/* ---- I2C1 (PB6 SCL / PB7 SDA) ------------------------------------------- */
void HAL_I2C_MspInit(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C1) {
        GPIO_InitTypeDef g = {0};
        __HAL_RCC_GPIOB_CLK_ENABLE();
        g.Pin       = OLED_SCL_Pin | OLED_SDA_Pin;
        g.Mode      = GPIO_MODE_AF_OD;
        g.Pull      = GPIO_NOPULL;            /* pull-ups externos 4.7 kΩ */
        g.Speed     = GPIO_SPEED_FREQ_LOW;
        g.Alternate = GPIO_AF4_I2C1;
        HAL_GPIO_Init(OLED_I2C_GPIO_Port, &g);

        __HAL_RCC_I2C1_CLK_ENABLE();
        HAL_NVIC_SetPriority(I2C1_EV_IRQn, 3, 0);
        HAL_NVIC_EnableIRQ(I2C1_EV_IRQn);
        HAL_NVIC_SetPriority(I2C1_ER_IRQn, 3, 0);
        HAL_NVIC_EnableIRQ(I2C1_ER_IRQn);
    }
}

void HAL_I2C_MspDeInit(I2C_HandleTypeDef *hi2c)
{
    if (hi2c->Instance == I2C1) {
        __HAL_RCC_I2C1_CLK_DISABLE();
        HAL_GPIO_DeInit(OLED_I2C_GPIO_Port, OLED_SCL_Pin | OLED_SDA_Pin);
        HAL_NVIC_DisableIRQ(I2C1_EV_IRQn);
        HAL_NVIC_DisableIRQ(I2C1_ER_IRQn);
    }
}

/* ---- USART2 (PA2 TX / PA3 RX -> ST-LINK VCP) ---------------------------- */
void HAL_UART_MspInit(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2) {
        GPIO_InitTypeDef g = {0};
        __HAL_RCC_USART2_CLK_ENABLE();
        __HAL_RCC_GPIOA_CLK_ENABLE();
        g.Pin       = VCP_TX_Pin | VCP_RX_Pin;
        g.Mode      = GPIO_MODE_AF_PP;
        g.Pull      = GPIO_PULLUP;
        g.Speed     = GPIO_SPEED_FREQ_LOW;
        g.Alternate = GPIO_AF7_USART2;
        HAL_GPIO_Init(VCP_GPIO_Port, &g);

        HAL_NVIC_SetPriority(USART2_IRQn, 4, 0);
        HAL_NVIC_EnableIRQ(USART2_IRQn);
    }
}

void HAL_UART_MspDeInit(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2) {
        __HAL_RCC_USART2_CLK_DISABLE();
        HAL_GPIO_DeInit(VCP_GPIO_Port, VCP_TX_Pin | VCP_RX_Pin);
        HAL_NVIC_DisableIRQ(USART2_IRQn);
    }
}
