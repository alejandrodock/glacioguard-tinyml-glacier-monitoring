/**
 ******************************************************************************
 * @file    pinout_config.h
 * @brief   Mapa DEFINITIVO de pines de la PCB GlacioGuard sobre NUCLEO-L432KC.
 *          Única fuente de verdad: ningún otro archivo nombra puertos/pines.
 ******************************************************************************
 *  Pin MCU  Pin Nucleo     Señal        Modo
 *  -------  -------------  -----------  --------------------------------------
 *  PA5      CN4.8  (A4)    LORA_SCK     AF5 SPI1_SCK
 *  PA6      CN4.7  (A5)    LORA_MISO    AF5 SPI1_MISO
 *  PA7      CN4.6  (A6)    LORA_MOSI    AF5 SPI1_MOSI
 *  PB0      CN3.6  (D3)    LORA_NSS     Out PP, activo bajo (pull-up ext 100k)
 *  PA12     CN3.5  (D2)    LORA_RST     Out OD: pulso bajo >=100 us, reposo Hi-Z
 *  PA8      CN3.12 (D9)    LORA_DIO0    In + EXTI8 subida (TxDone/RxDone)
 *  PA9      CN3.1  (D1)    LORA_DIO1    In + EXTI9 subida (RxTimeout)
 *  PA10     CN3.2  (D0)    SOLAR_OFF    Out PP. 0 = panel conectado (PD 1M ext)
 *  PA3      CN4.10 (A2)    VDD_SENS     Out PP. Alimenta DS18B20 + 4k7 + NTC
 *  PA4      CN4.9  (A3)    OW_DQ        Out OD 1-Wire (pull-up 4k7 a VDD_SENS)
 *  PB1      CN3.9  (D6)    NTC_SENSE    ADC1_IN16
 *  PA1      CN4.11 (A1)    VBAT_SENSE   ADC1_IN6  (10M/10M + 100n -> VBAT/2)
 *  PA0      CN4.12 (A0)    VSOL_SENSE   ADC1_IN5  (1M/470k + 100n -> x0.3197)
 *  PA2      CN4.5  (A7)    DBG_TX       AF7 USART2_TX (VCP ST-LINK), solo DEBUG
 *  PA15     -              DBG_RX       AF3 USART2_RX (VCP ST-LINK), solo DEBUG
 *  PB3      CN4.15 (D13)   LED LD3      Out PP, solo DEBUG
 *
 *  Analógico fijo (fugas cero): PA11, PB4, PB5, PB6, PB7.
 *  PB6 está unido a PA6 (SB16) y PB7 a PA5 (SB18) en la NUCLEO: NUNCA como
 *  salida ni con pull. Reservados: PC14/PC15 (LSE), PA13/PA14 (SWD).
 ******************************************************************************
 */
#ifndef GG_PINOUT_CONFIG_H
#define GG_PINOUT_CONFIG_H

#include "stm32l4xx_hal.h"

/* ------------------------------ Radio SX1276 (SPI1) ----------------------- */
#define LORA_SPI_INSTANCE          SPI1
#define LORA_SPI_AF                GPIO_AF5_SPI1
#define LORA_SPI_PORT              GPIOA
#define LORA_SCK_PIN               GPIO_PIN_5
#define LORA_MISO_PIN              GPIO_PIN_6
#define LORA_MOSI_PIN              GPIO_PIN_7

#define LORA_NSS_PORT              GPIOB
#define LORA_NSS_PIN               GPIO_PIN_0
#define LORA_RST_PORT              GPIOA
#define LORA_RST_PIN               GPIO_PIN_12
#define LORA_DIO0_PORT             GPIOA
#define LORA_DIO0_PIN              GPIO_PIN_8
#define LORA_DIO1_PORT             GPIOA
#define LORA_DIO1_PIN              GPIO_PIN_9
#define LORA_DIO_IRQn              EXTI9_5_IRQn     /* líneas 8 y 9 comparten */

/* ------------------------------ Energía ----------------------------------- */
#define SOLAR_OFF_PORT             GPIOA
#define SOLAR_OFF_PIN              GPIO_PIN_10
#define VDD_SENS_PORT              GPIOA
#define VDD_SENS_PIN               GPIO_PIN_3

/* ------------------------------ 1-Wire DS18B20 ---------------------------- */
#define OW_GPIO_PORT               GPIOA
#define OW_PIN                     GPIO_PIN_4

/* ------------------------------ ADC1 -------------------------------------- */
#define NTC_SENSE_PORT             GPIOB
#define NTC_SENSE_PIN              GPIO_PIN_1
#define NTC_SENSE_ADC_CH           ADC_CHANNEL_16
#define VBAT_SENSE_PORT            GPIOA
#define VBAT_SENSE_PIN             GPIO_PIN_1
#define VBAT_SENSE_ADC_CH          ADC_CHANNEL_6
#define VSOL_SENSE_PORT            GPIOA
#define VSOL_SENSE_PIN             GPIO_PIN_0
#define VSOL_SENSE_ADC_CH          ADC_CHANNEL_5

/* ------------------------------ Depuración -------------------------------- */
#define DBG_UART_INSTANCE          USART2
#define DBG_TX_PORT                GPIOA
#define DBG_TX_PIN                 GPIO_PIN_2
#define DBG_TX_AF                  GPIO_AF7_USART2
#define DBG_RX_PORT                GPIOA
#define DBG_RX_PIN                 GPIO_PIN_15
#define DBG_RX_AF                  GPIO_AF3_USART2
#define DBG_UART_BAUD              115200U

#define LED_LD3_PORT               GPIOB
#define LED_LD3_PIN                GPIO_PIN_3

/* ------------------------------ Pines forzados a analógico ---------------- */
#define GPIOA_FORCE_ANALOG_PINS    (GPIO_PIN_11)
#define GPIOB_FORCE_ANALOG_PINS    (GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7)
/* Nunca reconfigurables (SWD); PC14/PC15 no se tocan (dominio backup). */
#define GPIOA_RESERVED_PINS        (GPIO_PIN_13 | GPIO_PIN_14)

/* ------------------------------ Acceso rápido por registro ---------------- */
#define GG_PIN_SET(port, pin)      ((port)->BSRR = (uint32_t)(pin))
#define GG_PIN_CLR(port, pin)      ((port)->BRR  = (uint32_t)(pin))
#define GG_PIN_READ(port, pin)     (((port)->IDR & (uint32_t)(pin)) != 0U)

#endif /* GG_PINOUT_CONFIG_H */
