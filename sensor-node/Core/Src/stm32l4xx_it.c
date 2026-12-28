/**
 ******************************************************************************
 * @file    stm32l4xx_it.c
 * @brief   Vectores de interrupción del nodo (sustituye al generado por CubeMX).
 ******************************************************************************
 */
#include "main.h"
#include "power_manager.h"
#include "lora_sx1276.h"

/* ----------------------- Excepciones Cortex-M4 ---------------------------- */
void NMI_Handler(void)
{
    for (;;) { }
}

void HardFault_Handler(void)
{
    Error_Handler();
}

void MemManage_Handler(void)
{
    Error_Handler();
}

void BusFault_Handler(void)
{
    Error_Handler();
}

void UsageFault_Handler(void)
{
    Error_Handler();
}

void SVC_Handler(void)      { }
void DebugMon_Handler(void) { }
void PendSV_Handler(void)   { }

void SysTick_Handler(void)
{
    HAL_IncTick();
}

/* ----------------------- Periféricos -------------------------------------- */
/* PA8 (DIO0: TxDone/RxDone) y PA9 (DIO1: RxTimeout) -> EXTI líneas 8 y 9. */
void EXTI9_5_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(LORA_DIO0_PIN);
    HAL_GPIO_EXTI_IRQHandler(LORA_DIO1_PIN);
}

/* RTC Wake-Up Timer -> EXTI línea 20. Limpia WUTF y el flag EXTI. */
void RTC_WKUP_IRQHandler(void)
{
    HAL_RTCEx_WakeUpTimerIRQHandler(&hrtc);
}

/* ----------------------- Callbacks HAL ------------------------------------ */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == LORA_DIO0_PIN) {
        LoRa_OnDIO0_IRQ();
    } else if (GPIO_Pin == LORA_DIO1_PIN) {
        LoRa_OnDIO1_IRQ();
    }
}
