/**
 ******************************************************************************
 * @file    sd_spi.h
 * @brief   Driver de bajo nivel MicroSD en modo SPI (SDSC/SDHC/SDXC).
 *          Usado por FATFS/Target/user_diskio.c. Cada operación adquiere y
 *          libera el bus SPI a través de spi_bus.c (arbitraje con el SX1276).
 ******************************************************************************
 */
#ifndef SD_SPI_H
#define SD_SPI_H

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    SD_SPI_OK = 0,
    SD_SPI_ERR_NO_CARD,
    SD_SPI_ERR_TIMEOUT,
    SD_SPI_ERR_IO,
    SD_SPI_ERR_BUS_BUSY,
} SD_SPI_Status_t;

SD_SPI_Status_t SD_SPI_Init(void);
bool            SD_SPI_IsReady(void);
SD_SPI_Status_t SD_SPI_ReadBlocks(uint8_t *buf, uint32_t sector, uint32_t count);
SD_SPI_Status_t SD_SPI_WriteBlocks(const uint8_t *buf, uint32_t sector, uint32_t count);
SD_SPI_Status_t SD_SPI_Sync(void);
uint32_t        SD_SPI_GetSectorCount(void);
void            SD_SPI_MarkNotReady(void);

#endif /* SD_SPI_H */
