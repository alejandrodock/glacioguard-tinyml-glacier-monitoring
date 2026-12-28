/**
 ******************************************************************************
 * @file    stm32l4xx_hal_conf.h
 * @brief   Configuración HAL escrita a mano (reemplaza la generada por CubeMX).
 *          Solo se habilitan los módulos que usa el nodo para minimizar Flash.
 ******************************************************************************
 */
#ifndef STM32L4xx_HAL_CONF_H
#define STM32L4xx_HAL_CONF_H

#ifdef __cplusplus
extern "C" {
#endif

/* ########################## Módulos habilitados ########################### */
#define HAL_MODULE_ENABLED
#define HAL_ADC_MODULE_ENABLED      /* VREFINT -> medición de VDDA            */
#define HAL_CORTEX_MODULE_ENABLED
#define HAL_DMA_MODULE_ENABLED      /* requerido por los tipos de HAL_SPI     */
#define HAL_EXTI_MODULE_ENABLED
#define HAL_FLASH_MODULE_ENABLED
#define HAL_GPIO_MODULE_ENABLED
#define HAL_PWR_MODULE_ENABLED
#define HAL_RCC_MODULE_ENABLED
#define HAL_RTC_MODULE_ENABLED
#define HAL_SPI_MODULE_ENABLED

/* ########################## Osciladores ################################### */
#if !defined(HSE_VALUE)
#define HSE_VALUE                   8000000U   /* No usado (sin HSE)          */
#endif
#if !defined(HSE_STARTUP_TIMEOUT)
#define HSE_STARTUP_TIMEOUT         100U
#endif
#if !defined(MSI_VALUE)
#define MSI_VALUE                   4000000U   /* MSI tras reset: rango 6     */
#endif
#if !defined(HSI_VALUE)
#define HSI_VALUE                   16000000U
#endif
#if !defined(HSI48_VALUE)
#define HSI48_VALUE                 48000000U
#endif
#if !defined(LSI_VALUE)
#define LSI_VALUE                   32000U
#endif
#if !defined(LSE_VALUE)
#define LSE_VALUE                   32768U     /* Cristal X2 de la NUCLEO     */
#endif
#if !defined(LSE_STARTUP_TIMEOUT)
#define LSE_STARTUP_TIMEOUT         5000U      /* ms: arranque lento en frío  */
#endif
#if !defined(EXTERNAL_SAI1_CLOCK_VALUE)
#define EXTERNAL_SAI1_CLOCK_VALUE   2097000U
#endif
#if !defined(EXTERNAL_SAI2_CLOCK_VALUE)
#define EXTERNAL_SAI2_CLOCK_VALUE   2097000U
#endif

/* ########################## Sistema ####################################### */
#define VDD_VALUE                   3300U      /* mV (HT7333)                 */
#define TICK_INT_PRIORITY           15U        /* SysTick: menor prioridad    */
#define USE_RTOS                    0U
#define PREFETCH_ENABLE             0U         /* ahorro energético           */
#define INSTRUCTION_CACHE_ENABLE    1U
#define DATA_CACHE_ENABLE           1U

/* ########################## Callbacks registrables (desactivados) ######### */
#define USE_HAL_ADC_REGISTER_CALLBACKS   0U
#define USE_HAL_RTC_REGISTER_CALLBACKS   0U
#define USE_HAL_SPI_REGISTER_CALLBACKS   0U

/* ########################## SPI ########################################### */
#define USE_SPI_CRC                 0U

/* ########################## assert ######################################## */
#define assert_param(expr)          ((void)0U)

/* ########################## Includes ###################################### */
#ifdef HAL_RCC_MODULE_ENABLED
#include "stm32l4xx_hal_rcc.h"
#endif
#ifdef HAL_EXTI_MODULE_ENABLED
#include "stm32l4xx_hal_exti.h"
#endif
#ifdef HAL_GPIO_MODULE_ENABLED
#include "stm32l4xx_hal_gpio.h"
#endif
#ifdef HAL_DMA_MODULE_ENABLED
#include "stm32l4xx_hal_dma.h"
#endif
#ifdef HAL_CORTEX_MODULE_ENABLED
#include "stm32l4xx_hal_cortex.h"
#endif
#ifdef HAL_ADC_MODULE_ENABLED
#include "stm32l4xx_hal_adc.h"
#endif
#ifdef HAL_FLASH_MODULE_ENABLED
#include "stm32l4xx_hal_flash.h"
#endif
#ifdef HAL_PWR_MODULE_ENABLED
#include "stm32l4xx_hal_pwr.h"
#endif
#ifdef HAL_RTC_MODULE_ENABLED
#include "stm32l4xx_hal_rtc.h"
#endif
#ifdef HAL_SPI_MODULE_ENABLED
#include "stm32l4xx_hal_spi.h"
#endif

#ifdef __cplusplus
}
#endif

#endif /* STM32L4xx_HAL_CONF_H */
