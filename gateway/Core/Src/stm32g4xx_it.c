/**
 ******************************************************************************
 * @file    stm32g4xx_it.c
 * @brief   Manejadores de interrupción. Las ISR son mínimas: delegan en HAL,
 *          que invoca los callbacks definidos en main.c / oled_display.c.
 *
 *  Prioridades NVIC (menor número = mayor prioridad):
 *    EXTI0 DIO0 2 | I2C1 3 | USART2 4 | SysTick 15 (TICK_INT_PRIORITY)
 *  Ninguna ISR usa HAL_Delay/HAL_GetTick para esperar, así que SysTick con
 *  la prioridad más baja es seguro.
 ******************************************************************************
 */
#include "main.h"
#include "stm32g4xx_it.h"

void NMI_Handler(void)        { for (;;) { } }
void HardFault_Handler(void)  { for (;;) { } }   /* IWDG reinicia */
void MemManage_Handler(void)  { for (;;) { } }
void BusFault_Handler(void)   { for (;;) { } }
void UsageFault_Handler(void) { for (;;) { } }
void SVC_Handler(void)        { }
void DebugMon_Handler(void)   { }
void PendSV_Handler(void)     { }

void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* DIO0 del SX1276 (RxDone) -> HAL_GPIO_EXTI_Callback() en main.c */
void EXTI0_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(LORA_DIO0_Pin);
}

void I2C1_EV_IRQHandler(void)
{
    HAL_I2C_EV_IRQHandler(&hi2c1);
}

void I2C1_ER_IRQHandler(void)
{
    HAL_I2C_ER_IRQHandler(&hi2c1);
}

void USART2_IRQHandler(void)
{
    HAL_UART_IRQHandler(&huart2);
}
