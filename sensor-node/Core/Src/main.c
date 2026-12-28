/**
 ******************************************************************************
 * @file    main.c
 * @brief   GlacioGuard-Bolivia :: Nodo Sensor de Campo (PCB rev K)
 *          NUCLEO-L432KC sin modificaciones físicas: SB16/SB18 cerrados
 *          (PB6/PB7 analógicos), U3 vacío (3,3 V desde regulador Nucleo).
 ******************************************************************************
 */
#include "main.h"
#include "system_clock.h"
#include "power_manager.h"

static void GPIO_LowPower_Init(void);

int main(void)
{
    HAL_Init();

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_SYSCFG_CLK_ENABLE();

#if defined(GG_DEBUG) && (GG_DEBUG == 1)
    HAL_DBGMCU_EnableDBGStopMode();
#else
    HAL_DBGMCU_DisableDBGStopMode();
    HAL_DBGMCU_DisableDBGSleepMode();
    HAL_DBGMCU_DisableDBGStandbyMode();
#endif

    (void)Clock_InitLSE();

    if (SystemClock_Config_2MHz_LP() != HAL_OK) {
        Error_Handler();
    }

    GPIO_LowPower_Init();

#if GG_CONSOLE_ENABLED
    DebugConsole_Init();
    GG_LOG("\r\n============================================================\r\n");
    GG_LOG(" GlacioGuard-Bolivia SensorNode (PCB rev K | 4 tomas/24h)\r\n");
    GG_LOG(" NUCLEO-L432KC intacta | 3.3V desde STM32 | LoRa MAX-RANGE\r\n");
    GG_LOG("============================================================\r\n");
#endif

    FSM_Init();
    FSM_Run();
}

static void GPIO_LowPower_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;

    gpio.Pin = GPIO_PIN_All & ~GPIOA_RESERVED_PINS;
    HAL_GPIO_Init(GPIOA, &gpio);

    gpio.Pin = GPIO_PIN_All;
    HAL_GPIO_Init(GPIOB, &gpio);

    _Static_assert(((LORA_SCK_PIN | LORA_MISO_PIN | LORA_MOSI_PIN | LORA_RST_PIN |
                     LORA_DIO0_PIN | LORA_DIO1_PIN | SOLAR_OFF_PIN | VDD_SENS_PIN |
                     OW_PIN | VBAT_SENSE_PIN | VSOL_SENSE_PIN | DBG_TX_PIN | DBG_RX_PIN)
                    & (GPIOA_FORCE_ANALOG_PINS | GPIOA_RESERVED_PINS)) == 0U,
                   "conflicto de pines en GPIOA");
    _Static_assert(((LORA_NSS_PIN | NTC_SENSE_PIN | LED_LD3_PIN) & GPIOB_FORCE_ANALOG_PINS) == 0U,
                   "conflicto de pines en GPIOB");
}

#if GG_CONSOLE_ENABLED
#include <stdarg.h>
#include <stdio.h>

#define DBG_KERNEL_HZ   16000000UL      /* HSI16: 115200 exacto a 2 y 80 MHz */

static void dbg_hsi_on(void)
{
    if ((RCC->CR & RCC_CR_HSIRDY) == 0U) {
        SET_BIT(RCC->CR, RCC_CR_HSION);
        while ((RCC->CR & RCC_CR_HSIRDY) == 0U) { }
    }
}

void DebugConsole_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_LOW;
    gpio.Pin       = DBG_TX_PIN;
    gpio.Alternate = DBG_TX_AF;
    HAL_GPIO_Init(DBG_TX_PORT, &gpio);

    gpio.Pull      = GPIO_PULLUP;
    gpio.Pin       = DBG_RX_PIN;
    gpio.Alternate = DBG_RX_AF;
    HAL_GPIO_Init(DBG_RX_PORT, &gpio);

    dbg_hsi_on();
    __HAL_RCC_USART2_CONFIG(RCC_USART2CLKSOURCE_HSI);
    __HAL_RCC_USART2_CLK_ENABLE();

    DBG_UART_INSTANCE->CR1 = 0U;
    DBG_UART_INSTANCE->BRR = (DBG_KERNEL_HZ + (DBG_UART_BAUD / 2U)) / DBG_UART_BAUD;
    DBG_UART_INSTANCE->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_UE;

    GG_PIN_CLR(LED_LD3_PORT, LED_LD3_PIN);
    gpio.Mode      = GPIO_MODE_OUTPUT_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Pin       = LED_LD3_PIN;
    gpio.Alternate = 0U;
    HAL_GPIO_Init(LED_LD3_PORT, &gpio);
}

void DebugConsole_Printf(const char *fmt, ...)
{
    char    buf[224];
    va_list ap;
    int     n;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) {
        return;
    }
    if (n >= (int)sizeof(buf)) {
        n = (int)sizeof(buf) - 1;
    }

    dbg_hsi_on();
    for (int i = 0; i < n; i++) {
        while ((DBG_UART_INSTANCE->ISR & USART_ISR_TXE) == 0U) { }
        DBG_UART_INSTANCE->TDR = (uint8_t)buf[i];
    }
    while ((DBG_UART_INSTANCE->ISR & USART_ISR_TC) == 0U) { }
}

void DebugLED_Set(bool on)
{
    if (on) {
        GG_PIN_SET(LED_LD3_PORT, LED_LD3_PIN);
    } else {
        GG_PIN_CLR(LED_LD3_PORT, LED_LD3_PIN);
    }
}
#endif /* GG_CONSOLE_ENABLED */

void Error_Handler(void)
{
    __disable_irq();
#if defined(GG_DEBUG) && (GG_DEBUG == 1)
    __BKPT(0);
    for (;;) {
    }
#else
    NVIC_SystemReset();
#endif
}
