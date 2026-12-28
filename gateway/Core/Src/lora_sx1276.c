/**
 ******************************************************************************
 * @file    lora_sx1276.c
 * @brief   Driver SX1276 a nivel de registros (datasheet Semtech SX1276 rev.7).
 *          RX continuo robusto + TX ACK v2 alineado 1:1 con node-glacioguard.
 ******************************************************************************
 */
#include "lora_sx1276.h"
#include "spi_bus.h"
#include <string.h>

/* ---- Registros (modo LoRa) ---------------------------------------------- */
#define REG_FIFO                 0x00
#define REG_OP_MODE              0x01
#define REG_FRF_MSB              0x06
#define REG_FRF_MID              0x07
#define REG_FRF_LSB              0x08
#define REG_PA_CONFIG            0x09
#define REG_PA_RAMP              0x0A
#define REG_OCP                  0x0B
#define REG_LNA                  0x0C
#define REG_FIFO_ADDR_PTR        0x0D
#define REG_FIFO_TX_BASE_ADDR    0x0E
#define REG_FIFO_RX_BASE_ADDR    0x0F
#define REG_FIFO_RX_CURRENT_ADDR 0x10
#define REG_IRQ_FLAGS_MASK       0x11
#define REG_IRQ_FLAGS            0x12
#define REG_RX_NB_BYTES          0x13
#define REG_PKT_SNR_VALUE        0x19
#define REG_PKT_RSSI_VALUE       0x1A
#define REG_HOP_CHANNEL          0x1C
#define REG_MODEM_CONFIG_1       0x1D
#define REG_MODEM_CONFIG_2       0x1E
#define REG_SYMB_TIMEOUT_LSB     0x1F
#define REG_PREAMBLE_MSB         0x20
#define REG_PREAMBLE_LSB         0x21
#define REG_PAYLOAD_LENGTH       0x22
#define REG_MAX_PAYLOAD_LENGTH   0x23
#define REG_MODEM_CONFIG_3       0x26
#define REG_DETECTION_OPTIMIZE   0x31
#define REG_INVERT_IQ            0x33
#define REG_DETECTION_THRESHOLD  0x37
#define REG_SYNC_WORD            0x39
#define REG_INVERT_IQ2           0x3B
#define REG_DIO_MAPPING_1        0x40
#define REG_VERSION              0x42
#define REG_PA_DAC               0x4D

/* ---- RegOpMode ---------------------------------------------------------- */
#define MODE_LONG_RANGE          0x80   /* LoRa */
#define MODE_SLEEP               0x00
#define MODE_STDBY               0x01
#define MODE_TX                  0x03
#define MODE_RX_CONTINUOUS       0x05
#define MODE_MASK                0x07

/* ---- RegIrqFlags -------------------------------------------------------- */
#define IRQ_RX_TIMEOUT           0x80
#define IRQ_RX_DONE              0x40
#define IRQ_PAYLOAD_CRC_ERROR    0x20
#define IRQ_VALID_HEADER         0x10
#define IRQ_TX_DONE              0x08

/* ---- RegPaConfig / IQ --------------------------------------------------- */
#define PA_BOOST                 0x80
#define INVERT_IQ_NORMAL         0x27   /* IQ normal (sin inversión) */
#define INVERT_IQ2_NORMAL        0x1D

#define HOP_CRC_ON_PAYLOAD       0x40
#define SX1276_VERSION           0x12
#define SX1276_FXOSC_HZ          32000000ULL
#define RSSI_OFFSET_HF           (-157)   /* puerto HF (>862 MHz) */

/* ---- Estado ------------------------------------------------------------- */
static volatile bool     s_dio0_pending = false;
static volatile uint32_t s_dio0_tick    = 0;

static LoRa_Packet_t s_queue[LORA_RX_QUEUE_DEPTH];
static uint8_t       s_q_head = 0, s_q_tail = 0, s_q_count = 0;
static LoRa_Stats_t  s_stats;
static uint32_t      s_last_supervision = 0;

/* Valores esperados de ModemConfig1/2 para supervisión rápida */
static uint8_t       s_expected_mc1 = 0;
static uint8_t       s_expected_mc2 = 0;

/* ---- Acceso a registros (el llamador debe poseer el bus) --------------- */
static uint8_t reg_read(uint8_t addr)
{
    SPI_Bus_Select(SPI_DEV_LORA);
    (void)SPI_Bus_Xfer(SPI_DEV_LORA, addr & 0x7F);
    uint8_t v = SPI_Bus_Xfer(SPI_DEV_LORA, 0x00);
    SPI_Bus_Deselect(SPI_DEV_LORA);
    return v;
}

static void reg_write(uint8_t addr, uint8_t value)
{
    uint8_t buf[2] = { (uint8_t)(addr | 0x80), value };
    SPI_Bus_Select(SPI_DEV_LORA);
    (void)SPI_Bus_Transmit(SPI_DEV_LORA, buf, 2);
    SPI_Bus_Deselect(SPI_DEV_LORA);
}

static void fifo_read(uint8_t *dst, uint8_t len)
{
    if (len == 0U) { return; }
    SPI_Bus_Select(SPI_DEV_LORA);
    (void)SPI_Bus_Xfer(SPI_DEV_LORA, REG_FIFO & 0x7F);
    (void)SPI_Bus_Receive(SPI_DEV_LORA, dst, len);
    SPI_Bus_Deselect(SPI_DEV_LORA);
}

static void fifo_write(const uint8_t *src, uint8_t len)
{
    if (len == 0U) { return; }
    SPI_Bus_Select(SPI_DEV_LORA);
    (void)SPI_Bus_Xfer(SPI_DEV_LORA, REG_FIFO | 0x80);
    (void)SPI_Bus_Transmit(SPI_DEV_LORA, src, len);
    SPI_Bus_Deselect(SPI_DEV_LORA);
}

static void set_mode(uint8_t mode)
{
    reg_write(REG_OP_MODE, (uint8_t)(MODE_LONG_RANGE | mode));
}

/* ---- Configuración ------------------------------------------------------ */
static uint8_t bw_code(uint16_t khz)
{
    switch (khz) {
        case 125: return 0x07;
        case 250: return 0x08;
        case 500: return 0x09;
        case 62:  return 0x06;
        default:  return 0x07;
    }
}

static bool lora_needs_ldro(void)
{
    uint32_t tsym_us = ((1UL << LORA_SPREADING_FACTOR) * 1000UL) / LORA_BW_KHZ;
    return tsym_us > 16000UL;
}

static uint32_t lora_toa_ms(uint8_t payload_len)
{
    const int32_t  sf      = (int32_t)LORA_SPREADING_FACTOR;
    const int32_t  de      = lora_needs_ldro() ? 1 : 0;
    const int32_t  cr      = (int32_t)LORA_CODING_RATE_DENOM - 4;
    const uint32_t tsym_us = ((1UL << LORA_SPREADING_FACTOR) * 1000UL) / LORA_BW_KHZ;
    const int32_t  num     = (8 * (int32_t)payload_len) - (4 * sf) + 28 + 16;
    const int32_t  den     = 4 * (sf - (2 * de));
    int32_t        n_pl    = 8;
    uint32_t       t_us;

    if (num > 0) {
        n_pl += ((num + den - 1) / den) * (cr + 4);
    }
    t_us  = ((LORA_PREAMBLE_LEN * 4UL + 17UL) * tsym_us) / 4UL;
    t_us += (uint32_t)n_pl * tsym_us;
    return (t_us + 999UL) / 1000UL;
}

static void radio_set_tx_power(int8_t dbm)
{
    if (dbm < 2)  { dbm = 2; }
    if (dbm > 20) { dbm = 20; }

    if (dbm > 17) {
        reg_write(REG_PA_DAC, 0x87);
        reg_write(REG_OCP, 0x20 | 0x1B);             /* OCP 240 mA */
        reg_write(REG_PA_CONFIG, (uint8_t)(PA_BOOST | 0x70 | (uint8_t)(dbm - 5)));
    } else {
        reg_write(REG_PA_DAC, 0x84);
        reg_write(REG_OCP, 0x20 | 0x0F);             /* OCP 120 mA */
        reg_write(REG_PA_CONFIG, (uint8_t)(PA_BOOST | 0x70 | (uint8_t)(dbm - 2)));
    }
}

static void radio_enter_rx_continuous(void)
{
    reg_write(REG_FIFO_RX_BASE_ADDR, 0x00);
    reg_write(REG_FIFO_ADDR_PTR, 0x00);
    reg_write(REG_DIO_MAPPING_1, 0x00);              /* DIO0 = RxDone */
    reg_write(REG_IRQ_FLAGS_MASK, (uint8_t)~(IRQ_RX_DONE | IRQ_PAYLOAD_CRC_ERROR));
    reg_write(REG_IRQ_FLAGS, 0xFF);
    s_dio0_pending = false;
    __HAL_GPIO_EXTI_CLEAR_IT(LORA_DIO0_Pin);
    set_mode(MODE_RX_CONTINUOUS);
}

static bool radio_configure(void)
{
    /* SX1276 §4.1.3: LongRangeMode (bit 7) SOLO puede modificarse en SLEEP.
     * Tras hardware reset el chip arranca en FSK STDBY (0x09), por lo que
     * primero pasamos a FSK SLEEP (0x00) y recién luego a LoRa SLEEP (0x80). */
    reg_write(REG_OP_MODE, MODE_SLEEP);
    HAL_Delay(2);
    set_mode(MODE_SLEEP);
    HAL_Delay(2);

    if ((reg_read(REG_OP_MODE) & MODE_LONG_RANGE) == 0U) {
        return false;
    }

    set_mode(MODE_STDBY);
    HAL_Delay(1);

    /* Frecuencia: Frf = f * 2^19 / Fxosc  (915 MHz -> 0xE4C000). */
    uint64_t frf = ((uint64_t)LORA_FREQUENCY_HZ << 19) / SX1276_FXOSC_HZ;
    reg_write(REG_FRF_MSB, (uint8_t)(frf >> 16));
    reg_write(REG_FRF_MID, (uint8_t)(frf >> 8));
    reg_write(REG_FRF_LSB, (uint8_t)(frf));

    /* FIFO completa compartida TX/RX (uso half-duplex). */
    reg_write(REG_FIFO_TX_BASE_ADDR, 0x00);
    reg_write(REG_FIFO_RX_BASE_ADDR, 0x00);

    /* LNA: ganancia máxima G1 + boost HF (150 % corriente LNA). */
    reg_write(REG_LNA, 0x23);

    /* ModemConfig1: BW | CR | header explícito (bit0 = 0). */
    uint8_t cr  = (uint8_t)(LORA_CODING_RATE_DENOM - 4);
    uint8_t mc1 = (uint8_t)((bw_code(LORA_BW_KHZ) << 4) | (cr << 1));
    /* ModemConfig2: SF | TxContinuous=0 | RxPayloadCrcOn=1 | SymbTimeoutMsb=0. */
    uint8_t mc2 = (uint8_t)((LORA_SPREADING_FACTOR << 4) | 0x04);
    /* ModemConfig3: LDRO (obligatorio si T_sym > 16 ms) | AgcAutoOn. */
    uint8_t mc3 = (uint8_t)(0x04 | (lora_needs_ldro() ? 0x08 : 0x00));

    s_expected_mc1 = mc1;
    s_expected_mc2 = mc2;

    reg_write(REG_MODEM_CONFIG_1, mc1);
    reg_write(REG_MODEM_CONFIG_2, mc2);
    reg_write(REG_MODEM_CONFIG_3, mc3);
    reg_write(REG_SYMB_TIMEOUT_LSB, 0xFF);

    reg_write(REG_PREAMBLE_MSB, (uint8_t)(LORA_PREAMBLE_LEN >> 8));
    reg_write(REG_PREAMBLE_LSB, (uint8_t)(LORA_PREAMBLE_LEN & 0xFF));
    reg_write(REG_MAX_PAYLOAD_LENGTH, 0xFF);

    /* Detección óptima para SF7..SF12 (datasheet tabla 42). */
    reg_write(REG_DETECTION_OPTIMIZE, 0xC3);
    reg_write(REG_DETECTION_THRESHOLD, 0x0A);

    /* IQ normal (no invertido) garantizado explícitamente. */
    reg_write(REG_INVERT_IQ, INVERT_IQ_NORMAL);
    reg_write(REG_INVERT_IQ2, INVERT_IQ2_NORMAL);

    reg_write(REG_SYNC_WORD, LORA_SYNC_WORD);

    /* PA_BOOST preparado para respuestas ACK v2. */
    reg_write(REG_PA_RAMP, 0x09);                    /* 40 us */
    radio_set_tx_power(LORA_TX_POWER_DBM);

    if (reg_read(REG_MODEM_CONFIG_2) != mc2) {
        return false;
    }

    radio_enter_rx_continuous();
    return true;
}

static void radio_hw_reset(void)
{
    /* NRESET: bajo >= 100 us (2 ms margen), luego Hi-Z (open-drain) y >= 5 ms (10 ms). */
    HAL_GPIO_WritePin(LORA_NSS_GPIO_Port, LORA_NSS_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LORA_RST_GPIO_Port, LORA_RST_Pin, GPIO_PIN_RESET);
    HAL_Delay(2);
    HAL_GPIO_WritePin(LORA_RST_GPIO_Port, LORA_RST_Pin, GPIO_PIN_SET);
    HAL_Delay(10);
}

/* ---- API pública -------------------------------------------------------- */
LoRa_Status_t LoRa_Init(void)
{
    memset(&s_stats, 0, sizeof(s_stats));
    s_q_head = s_q_tail = s_q_count = 0;
    s_dio0_pending = false;

    if (!SPI_Bus_Acquire(SPI_DEV_LORA)) {
        return LORA_ERR_SPI_BUSY;
    }

    radio_hw_reset();

    uint8_t ver = reg_read(REG_VERSION);
    if (ver != SX1276_VERSION) {
        SPI_Bus_Release(SPI_DEV_LORA);
        return LORA_ERR_NOT_FOUND;
    }
    bool ok = radio_configure();
    SPI_Bus_Release(SPI_DEV_LORA);

    s_last_supervision = HAL_GetTick();
    return ok ? LORA_OK : LORA_ERR_NOT_FOUND;
}

uint8_t LoRa_ReadVersion(void)
{
    uint8_t v = 0;
    if (SPI_Bus_Acquire(SPI_DEV_LORA)) {
        v = reg_read(REG_VERSION);
        SPI_Bus_Release(SPI_DEV_LORA);
    }
    return v;
}

void LoRa_OnDio0Irq(void)
{
    /* Contexto ISR: prohibido tocar SPI (la SD podría estar usando el bus). */
    s_dio0_tick    = HAL_GetTick();
    s_dio0_pending = true;
}

void LoRa_Task(void)
{
    /* Re-chequear también el nivel del pin: cubre un flanco perdido mientras
     * la bandera ya estaba activa o antes de habilitar NVIC. */
    bool pin_high = (HAL_GPIO_ReadPin(LORA_DIO0_GPIO_Port, LORA_DIO0_Pin) == GPIO_PIN_SET);
    if (!s_dio0_pending && !pin_high) {
        return;
    }
    if (!SPI_Bus_Acquire(SPI_DEV_LORA)) {
        return;                         /* bus ocupado: reintentar en el siguiente ciclo */
    }
    uint32_t rx_tick = s_dio0_pending ? s_dio0_tick : HAL_GetTick();
    s_dio0_pending = false;

    uint8_t irq = reg_read(REG_IRQ_FLAGS);
    reg_write(REG_IRQ_FLAGS, 0xFF);     /* limpiar -> DIO0 baja */

    if (irq & IRQ_RX_DONE) {
        if (irq & IRQ_PAYLOAD_CRC_ERROR) {
            s_stats.rx_crc_err++;
        } else {
            LoRa_Packet_t pkt;
            uint8_t len  = reg_read(REG_RX_NB_BYTES);
            uint8_t addr = reg_read(REG_FIFO_RX_CURRENT_ADDR);
            if (len > LORA_MAX_PAYLOAD) { len = LORA_MAX_PAYLOAD; }

            if (len > 0U) {
                reg_write(REG_FIFO_ADDR_PTR, addr);
                fifo_read(pkt.data, len);
                pkt.len = len;

                /* Header explícito: el transmisor indica si incluyó CRC. */
                bool crc_present = (reg_read(REG_HOP_CHANNEL) & HOP_CRC_ON_PAYLOAD) != 0;
                pkt.crc_ok = crc_present;
                if (!crc_present) { s_stats.rx_no_crc++; }

                /* Fórmula datasheet SX1276 §5.5.5 (puerto HF 915 MHz). */
                int8_t  snr_x4   = (int8_t)reg_read(REG_PKT_SNR_VALUE);
                uint8_t rssi_raw = reg_read(REG_PKT_RSSI_VALUE);
                int16_t rssi;
                if (snr_x4 >= 0) {
                    rssi = (int16_t)(RSSI_OFFSET_HF + (((int32_t)rssi_raw * 16) / 15));
                } else {
                    rssi = (int16_t)(RSSI_OFFSET_HF + (int32_t)rssi_raw + ((int32_t)snr_x4 / 4));
                }
                pkt.snr_x4   = snr_x4;
                pkt.rssi_dbm = rssi;
                pkt.rx_tick  = rx_tick;

                if (s_q_count < LORA_RX_QUEUE_DEPTH) {
                    s_queue[s_q_head] = pkt;
                    s_q_head = (uint8_t)((s_q_head + 1U) % LORA_RX_QUEUE_DEPTH);
                    s_q_count++;
                    s_stats.rx_ok++;
                } else {
                    s_stats.queue_overflow++;
                }
            }
        }
    }

    /* Garantizar permanencia en RX continuo tras RX_DONE / CRC_ERROR / RX_TIMEOUT. */
    if (reg_read(REG_OP_MODE) != (MODE_LONG_RANGE | MODE_RX_CONTINUOUS)) {
        radio_enter_rx_continuous();
    }
    SPI_Bus_Release(SPI_DEV_LORA);
}

bool LoRa_GetPacket(LoRa_Packet_t *out)
{
    if (s_q_count == 0U) { return false; }
    *out = s_queue[s_q_tail];
    s_q_tail = (uint8_t)((s_q_tail + 1U) % LORA_RX_QUEUE_DEPTH);
    s_q_count--;
    return true;
}

LoRa_Status_t LoRa_SendPacket(const uint8_t *payload, uint8_t len)
{
    if (payload == NULL || len == 0U || len > LORA_MAX_PAYLOAD) {
        return LORA_ERR_PARAM;
    }
    if (!SPI_Bus_Acquire(SPI_DEV_LORA)) {
        return LORA_ERR_SPI_BUSY;
    }

    set_mode(MODE_STDBY);
    HAL_Delay(1);

    reg_write(REG_DIO_MAPPING_1, 0x40);              /* DIO0 = TxDone */
    reg_write(REG_IRQ_FLAGS_MASK, (uint8_t)~IRQ_TX_DONE);
    reg_write(REG_FIFO_TX_BASE_ADDR, 0x00);
    reg_write(REG_FIFO_ADDR_PTR, 0x00);
    fifo_write(payload, len);
    reg_write(REG_PAYLOAD_LENGTH, len);
    reg_write(REG_IRQ_FLAGS, 0xFF);

    s_dio0_pending = false;
    __HAL_GPIO_EXTI_CLEAR_IT(LORA_DIO0_Pin);

    uint32_t timeout_ms = ((lora_toa_ms(len) * 3U) / 2U) + 300U;
    if (timeout_ms > 2500U) { timeout_ms = 2500U; }

    set_mode(MODE_TX);

    uint32_t t0 = HAL_GetTick();
    uint32_t last_poll = t0;
    bool     tx_done = false;

    while ((HAL_GetTick() - t0) <= timeout_ms) {
        if (s_dio0_pending ||
            (HAL_GPIO_ReadPin(LORA_DIO0_GPIO_Port, LORA_DIO0_Pin) == GPIO_PIN_SET)) {
            if ((reg_read(REG_IRQ_FLAGS) & IRQ_TX_DONE) != 0U) {
                tx_done = true;
                break;
            }
            s_dio0_pending = false;
        }
        uint32_t now = HAL_GetTick();
        if ((now - last_poll) >= 25U) {
            last_poll = now;
            if ((reg_read(REG_IRQ_FLAGS) & IRQ_TX_DONE) != 0U) {
                tx_done = true;
                break;
            }
        }
        __WFI();
    }

    if (!tx_done) {
        tx_done = ((reg_read(REG_IRQ_FLAGS) & IRQ_TX_DONE) != 0U);
    }

    /* Limpiar IRQ y restaurar recepción continua inmediatamente. */
    reg_write(REG_IRQ_FLAGS, 0xFF);
    set_mode(MODE_STDBY);
    radio_enter_rx_continuous();

    if (reg_read(REG_OP_MODE) != (MODE_LONG_RANGE | MODE_RX_CONTINUOUS)) {
        (void)radio_configure();
    }

    SPI_Bus_Release(SPI_DEV_LORA);
    return tx_done ? LORA_OK : LORA_ERR_TIMEOUT;
}

LoRa_Status_t LoRa_SendAck(uint16_t node_id, uint16_t seq)
{
    uint8_t ack[LORA_ACK_FRAME_LEN] = {
        (uint8_t)LORA_ACK_MAGIC,
        (uint8_t)LORA_ACK_VERSION,
        (uint8_t)(node_id & 0xFFU),
        (uint8_t)(node_id >> 8),
        (uint8_t)(seq & 0xFFU),
        (uint8_t)(seq >> 8)
    };

    /* Pausa breve para asegurar que el nodo ya conmutó de TX a RX continuo. */
    if (LORA_ACK_DELAY_MS > 0UL) {
        HAL_Delay(LORA_ACK_DELAY_MS);
    }

    LoRa_Status_t st = LoRa_SendPacket(ack, (uint8_t)sizeof(ack));
    if (st == LORA_OK) {
        s_stats.tx_ack_ok++;
    } else {
        s_stats.tx_ack_err++;
    }
    return st;
}

void LoRa_Supervise(uint32_t now_ms)
{
    /* Un brown-out del módulo RF (p.ej. pico de corriente de la SD) puede
     * dejar el SX1276 en SLEEP/STDBY o resetear sus registros sin avisar. */
    if ((now_ms - s_last_supervision) < LORA_SUPERVISION_PERIOD_MS) { return; }
    s_last_supervision = now_ms;

    if (!SPI_Bus_Acquire(SPI_DEV_LORA)) { return; }
    uint8_t opmode = reg_read(REG_OP_MODE);
    uint8_t ver    = reg_read(REG_VERSION);
    uint8_t mc1    = reg_read(REG_MODEM_CONFIG_1);
    uint8_t mc2    = reg_read(REG_MODEM_CONFIG_2);
    uint8_t sync   = reg_read(REG_SYNC_WORD);

    bool healthy = (ver == SX1276_VERSION) &&
                   (opmode == (MODE_LONG_RANGE | MODE_RX_CONTINUOUS)) &&
                   (mc1 == s_expected_mc1) &&
                   (mc2 == s_expected_mc2) &&
                   (sync == LORA_SYNC_WORD);

    if (!healthy && ver == SX1276_VERSION) {
        (void)radio_configure();
        s_stats.radio_reinit++;
    }
    SPI_Bus_Release(SPI_DEV_LORA);

    if (ver != SX1276_VERSION) {
        /* Radio no responde: reset por hardware completo conservando métricas. */
        s_stats.radio_reinit++;
        LoRa_Stats_t keep = s_stats;
        (void)LoRa_Init();
        s_stats = keep;
    }
}

const LoRa_Stats_t *LoRa_GetStats(void)
{
    return &s_stats;
}
