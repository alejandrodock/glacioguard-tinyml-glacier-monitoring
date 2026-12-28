/**
 ******************************************************************************
 * @file    sd_spi.c
 * @brief   Protocolo SD en modo SPI (SD Physical Layer Simplified Spec v6,
 *          capítulo 7). Solo comandos de bloque único: simple y robusto; el
 *          logger escribe pocos sectores por vaciado.
 ******************************************************************************
 */
#include "sd_spi.h"
#include "spi_bus.h"

#define CMD0    (0)            /* GO_IDLE_STATE        */
#define CMD8    (8)            /* SEND_IF_COND         */
#define CMD9    (9)            /* SEND_CSD             */
#define CMD12   (12)           /* STOP_TRANSMISSION    */
#define CMD16   (16)           /* SET_BLOCKLEN         */
#define CMD17   (17)           /* READ_SINGLE_BLOCK    */
#define CMD24   (24)           /* WRITE_BLOCK          */
#define CMD55   (55)           /* APP_CMD              */
#define CMD58   (58)           /* READ_OCR             */
#define ACMD41  (0x80 | 41)    /* SD_SEND_OP_COND      */

#define TOKEN_START_BLOCK   0xFE
#define DATA_RESP_ACCEPTED  0x05

static bool     s_ready      = false;
static bool     s_block_addr = false;   /* SDHC/SDXC: direccionamiento por sector */
static uint32_t s_sectors    = 0;

/* ---- Primitivas --------------------------------------------------------- */
static inline uint8_t xfer(uint8_t b) { return SPI_Bus_Xfer(SPI_DEV_SD, b); }

static bool wait_ready(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();
    do {
        if (xfer(0xFF) == 0xFF) { return true; }
    } while ((HAL_GetTick() - t0) < timeout_ms);
    return false;
}

static void sd_deselect(void)
{
    SPI_Bus_Deselect(SPI_DEV_SD);
    (void)xfer(0xFF);                  /* liberar DO (MISO) */
}

static bool sd_select(void)
{
    SPI_Bus_Select(SPI_DEV_SD);
    (void)xfer(0xFF);
    if (wait_ready(500)) { return true; }
    sd_deselect();
    return false;
}

static uint8_t send_cmd(uint8_t cmd, uint32_t arg)
{
    if (cmd & 0x80) {                  /* ACMDn = CMD55 + CMDn */
        cmd &= 0x7F;
        uint8_t r = send_cmd(CMD55, 0);
        if (r > 1) { return r; }
    }

    if (cmd != CMD12) {
        sd_deselect();
        if (!sd_select()) { return 0xFF; }
    }

    uint8_t frame[6];
    frame[0] = (uint8_t)(0x40 | cmd);
    frame[1] = (uint8_t)(arg >> 24);
    frame[2] = (uint8_t)(arg >> 16);
    frame[3] = (uint8_t)(arg >> 8);
    frame[4] = (uint8_t)(arg);
    frame[5] = (cmd == CMD0) ? 0x95 : (cmd == CMD8) ? 0x87 : 0x01;  /* CRC válido solo donde se exige */
    (void)SPI_Bus_Transmit(SPI_DEV_SD, frame, sizeof(frame));

    if (cmd == CMD12) { (void)xfer(0xFF); }   /* byte de relleno */

    uint8_t r1, n = 10;
    do { r1 = xfer(0xFF); } while ((r1 & 0x80) && --n);
    return r1;
}

static bool rx_datablock(uint8_t *buf, uint32_t len)
{
    uint8_t token;
    uint32_t t0 = HAL_GetTick();
    do { token = xfer(0xFF); } while (token == 0xFF && (HAL_GetTick() - t0) < 200U);
    if (token != TOKEN_START_BLOCK) { return false; }

    if (SPI_Bus_Receive(SPI_DEV_SD, buf, (uint16_t)len) != HAL_OK) { return false; }
    (void)xfer(0xFF);                  /* CRC16 (ignorado) */
    (void)xfer(0xFF);
    return true;
}

static bool tx_datablock(const uint8_t *buf, uint8_t token)
{
    if (!wait_ready(500)) { return false; }
    (void)xfer(token);
    if (SPI_Bus_Transmit(SPI_DEV_SD, buf, 512) != HAL_OK) { return false; }
    (void)xfer(0xFF);                  /* CRC16 ficticio */
    (void)xfer(0xFF);
    uint8_t resp = xfer(0xFF);
    return (resp & 0x1F) == DATA_RESP_ACCEPTED;
}

static uint32_t read_sector_count(void)
{
    uint8_t csd[16];
    if (send_cmd(CMD9, 0) != 0 || !rx_datablock(csd, 16)) { return 0; }

    if ((csd[0] >> 6) == 1) {          /* CSD v2.0 (SDHC/SDXC) */
        uint32_t c_size = ((uint32_t)(csd[7] & 0x3F) << 16) | ((uint32_t)csd[8] << 8) | csd[9];
        return (c_size + 1U) << 10;
    }
    /* CSD v1.0 (SDSC) */
    uint8_t  read_bl_len = csd[5] & 0x0F;
    uint32_t c_size      = ((uint32_t)(csd[6] & 0x03) << 10) | ((uint32_t)csd[7] << 2) | (csd[8] >> 6);
    uint8_t  c_size_mult = (uint8_t)(((csd[9] & 0x03) << 1) | (csd[10] >> 7));
    return (c_size + 1U) << (c_size_mult + 2U + read_bl_len - 9U);
}

/* ---- API ---------------------------------------------------------------- */
SD_SPI_Status_t SD_SPI_Init(void)
{
    s_ready = false;
    SPI_Bus_SetSdSpeed(false);                    /* <= 400 kHz */
    if (!SPI_Bus_Acquire(SPI_DEV_SD)) { return SD_SPI_ERR_BUS_BUSY; }

    /* >= 74 ciclos de reloj con CS alto (y el SX1276 también deseleccionado). */
    SPI_Bus_Deselect(SPI_DEV_SD);
    for (uint8_t i = 0; i < 10; i++) { (void)xfer(0xFF); }

    SD_SPI_Status_t st = SD_SPI_ERR_NO_CARD;
    uint8_t ocr[4];

    if (send_cmd(CMD0, 0) == 1) {
        uint32_t t0 = HAL_GetTick();
        if (send_cmd(CMD8, 0x1AA) == 1) {
            /* SD v2: verificar patrón de eco y rango de voltaje. */
            for (uint8_t i = 0; i < 4; i++) { ocr[i] = xfer(0xFF); }
            if (ocr[2] == 0x01 && ocr[3] == 0xAA) {
                while ((HAL_GetTick() - t0) < 1000U && send_cmd(ACMD41, 1UL << 30) != 0) { }
                if ((HAL_GetTick() - t0) < 1000U && send_cmd(CMD58, 0) == 0) {
                    for (uint8_t i = 0; i < 4; i++) { ocr[i] = xfer(0xFF); }
                    s_block_addr = (ocr[0] & 0x40) != 0;  /* CCS */
                    st = SD_SPI_OK;
                } else {
                    st = SD_SPI_ERR_TIMEOUT;
                }
            }
        } else {
            /* SD v1 (SDSC): byte addressing, bloque 512 B forzado. */
            while ((HAL_GetTick() - t0) < 1000U && send_cmd(ACMD41, 0) != 0) { }
            if ((HAL_GetTick() - t0) < 1000U && send_cmd(CMD16, 512) == 0) {
                s_block_addr = false;
                st = SD_SPI_OK;
            } else {
                st = SD_SPI_ERR_TIMEOUT;
            }
        }
    }

    if (st == SD_SPI_OK) {
        SPI_Bus_SetSdSpeed(true);                 /* régimen: 5.3 MHz */
        s_sectors = read_sector_count();
        s_ready = (s_sectors != 0U);
        if (!s_ready) { st = SD_SPI_ERR_IO; }
    }
    sd_deselect();
    SPI_Bus_Release(SPI_DEV_SD);
    return st;
}

bool SD_SPI_IsReady(void)        { return s_ready; }
uint32_t SD_SPI_GetSectorCount(void) { return s_sectors; }
void SD_SPI_MarkNotReady(void)   { s_ready = false; }

SD_SPI_Status_t SD_SPI_ReadBlocks(uint8_t *buf, uint32_t sector, uint32_t count)
{
    if (!s_ready) { return SD_SPI_ERR_NO_CARD; }
    if (!SPI_Bus_Acquire(SPI_DEV_SD)) { return SD_SPI_ERR_BUS_BUSY; }

    SD_SPI_Status_t st = SD_SPI_OK;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t addr = s_block_addr ? (sector + i) : ((sector + i) * 512U);
        if (send_cmd(CMD17, addr) != 0 || !rx_datablock(buf + i * 512U, 512)) {
            st = SD_SPI_ERR_IO;
            break;
        }
    }
    sd_deselect();
    SPI_Bus_Release(SPI_DEV_SD);
    if (st != SD_SPI_OK) { s_ready = false; }
    return st;
}

SD_SPI_Status_t SD_SPI_WriteBlocks(const uint8_t *buf, uint32_t sector, uint32_t count)
{
    if (!s_ready) { return SD_SPI_ERR_NO_CARD; }
    if (!SPI_Bus_Acquire(SPI_DEV_SD)) { return SD_SPI_ERR_BUS_BUSY; }

    SD_SPI_Status_t st = SD_SPI_OK;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t addr = s_block_addr ? (sector + i) : ((sector + i) * 512U);
        if (send_cmd(CMD24, addr) != 0 || !tx_datablock(buf + i * 512U, TOKEN_START_BLOCK)) {
            st = SD_SPI_ERR_IO;
            break;
        }
        /* Esperar fin de programación antes de liberar el bus. */
        if (!wait_ready(500)) { st = SD_SPI_ERR_TIMEOUT; break; }
    }
    sd_deselect();
    SPI_Bus_Release(SPI_DEV_SD);
    if (st != SD_SPI_OK) { s_ready = false; }
    return st;
}

SD_SPI_Status_t SD_SPI_Sync(void)
{
    if (!s_ready) { return SD_SPI_ERR_NO_CARD; }
    if (!SPI_Bus_Acquire(SPI_DEV_SD)) { return SD_SPI_ERR_BUS_BUSY; }
    bool ok = sd_select();
    sd_deselect();
    SPI_Bus_Release(SPI_DEV_SD);
    return ok ? SD_SPI_OK : SD_SPI_ERR_TIMEOUT;
}
