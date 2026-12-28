/**
 ******************************************************************************
 * @file    sd_diskio.c
 * @brief   Capa diskio de FatFs R0.15 -> driver SD SPI (Core/Src/sd_spi.c).
 *
 *  Implementa directamente las funciones disk_* que exige ff.c (sin la capa
 *  ff_gen_drv de CubeMX). Una sola unidad física: pdrv 0 = MicroSD.
 ******************************************************************************
 */
#include "ff.h"
#include "diskio.h"
#include "sd_spi.h"
#include "main.h"

static volatile DSTATUS s_stat = STA_NOINIT;

DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv != 0U) { return STA_NOINIT; }
    s_stat = (SD_SPI_Init() == SD_SPI_OK) ? 0 : STA_NOINIT;
    return s_stat;
}

DSTATUS disk_status(BYTE pdrv)
{
    if (pdrv != 0U) { return STA_NOINIT; }
    if (!SD_SPI_IsReady()) { s_stat |= STA_NOINIT; }
    return s_stat;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv != 0U || count == 0U) { return RES_PARERR; }
    if (s_stat & STA_NOINIT)       { return RES_NOTRDY; }
    return (SD_SPI_ReadBlocks(buff, (uint32_t)sector, count) == SD_SPI_OK) ? RES_OK : RES_ERROR;
}

#if FF_FS_READONLY == 0
DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv != 0U || count == 0U) { return RES_PARERR; }
    if (s_stat & STA_NOINIT)       { return RES_NOTRDY; }
    return (SD_SPI_WriteBlocks(buff, (uint32_t)sector, count) == SD_SPI_OK) ? RES_OK : RES_ERROR;
}
#endif

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv != 0U)          { return RES_PARERR; }
    if (s_stat & STA_NOINIT) { return RES_NOTRDY; }

    switch (cmd) {
        case CTRL_SYNC:
            return (SD_SPI_Sync() == SD_SPI_OK) ? RES_OK : RES_ERROR;
        case GET_SECTOR_COUNT:
            *(LBA_t *)buff = (LBA_t)SD_SPI_GetSectorCount();
            return RES_OK;
        case GET_SECTOR_SIZE:
            *(WORD *)buff = 512;
            return RES_OK;
        case GET_BLOCK_SIZE:
            *(DWORD *)buff = 1;
            return RES_OK;
        default:
            return RES_PARERR;
    }
}

#if FF_FS_NORTC == 0
/* Sello de tiempo FAT: hora sincronizada por UART (T=<epoch>) o 2026-01-01. */
DWORD get_fattime(void)
{
    return (DWORD)GW_GetFatTime();
}
#endif
