/**
 ******************************************************************************
 * @file    spi_bus.h
 * @brief   Árbitro del bus SPI compartido (SX1276 + MicroSD).
 *
 *  Reglas que garantiza este módulo:
 *   1. Un único dispositivo es dueño del bus a la vez (lock atómico).
 *   2. Al adquirir, TODOS los CS del bus se fuerzan a nivel alto antes de
 *      bajar el CS del dueño -> imposible tener dos esclavos seleccionados.
 *   3. Cada dispositivo tiene su propio prescaler (la SD necesita <=400 kHz
 *      durante la inicialización; el SX1276 admite hasta 10 MHz).
 *   4. Al liberar la SD se envía un byte 0xFF con CS alto: las tarjetas SD
 *      en modo SPI no liberan DO (MISO) hasta recibir un flanco de reloj con
 *      CS desactivado. Sin esto, la SD sigue manejando MISO y corrompe las
 *      lecturas del SX1276.
 *   5. Ningún acceso SPI se realiza desde ISR: las interrupciones (DIO0) solo
 *      levantan banderas; el trabajo SPI ocurre en el lazo principal.
 ******************************************************************************
 */
#ifndef SPI_BUS_H
#define SPI_BUS_H

#include "main.h"

typedef enum {
    SPI_DEV_LORA = 0,
    SPI_DEV_SD,
    SPI_DEV_COUNT
} SpiDev_t;

void              SPI_Bus_Init(void);
bool              SPI_Bus_Acquire(SpiDev_t dev);   /* false si el bus está ocupado */
void              SPI_Bus_Release(SpiDev_t dev);
void              SPI_Bus_Select(SpiDev_t dev);    /* CS = 0 (requiere Acquire) */
void              SPI_Bus_Deselect(SpiDev_t dev);  /* CS = 1                    */
uint8_t           SPI_Bus_Xfer(SpiDev_t dev, uint8_t tx);
HAL_StatusTypeDef SPI_Bus_Transmit(SpiDev_t dev, const uint8_t *tx, uint16_t len);
HAL_StatusTypeDef SPI_Bus_Receive(SpiDev_t dev, uint8_t *rx, uint16_t len);

/** Cambia la velocidad de la SD (lenta = init <=400 kHz, rápida = datos). */
void              SPI_Bus_SetSdSpeed(bool fast);

#endif /* SPI_BUS_H */
