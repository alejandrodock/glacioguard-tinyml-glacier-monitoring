/**
 ******************************************************************************
 * @file    stm32g4xx_it.h
 * @brief   Prototipos de manejadores de interrupción.
 ******************************************************************************
 */
#ifndef __STM32G4xx_IT_H
#define __STM32G4xx_IT_H

void NMI_Handler(void);
void HardFault_Handler(void);
void MemManage_Handler(void);
void BusFault_Handler(void);
void UsageFault_Handler(void);
void SVC_Handler(void);
void DebugMon_Handler(void);
void PendSV_Handler(void);
void SysTick_Handler(void);
void EXTI0_IRQHandler(void);
void I2C1_EV_IRQHandler(void);
void I2C1_ER_IRQHandler(void);
void USART2_IRQHandler(void);

#endif /* __STM32G4xx_IT_H */
