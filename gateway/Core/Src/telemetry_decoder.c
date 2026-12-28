/**
 ******************************************************************************
 * @file    telemetry_decoder.c
 * @brief   Implementación del protocolo de trama v1 (ver telemetry_decoder.h).
 *          Código portable (sin HAL): compilable en PC para pruebas unitarias.
 ******************************************************************************
 */
#include "telemetry_decoder.h"
#include <string.h>

#define DS18B20_POWER_ON_RAW   0x0550    /* 85.0 °C: conversión no realizada */
#define DS18B20_MIN_C          (-55.0f)
#define DS18B20_MAX_C          (125.0f)

static Telemetry_LinkStats_t s_links[TLM_MAX_TRACKED_NODES];

uint8_t Telemetry_Crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0x00;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

uint32_t Telemetry_UnpackBits(const uint8_t *buf, uint32_t bit_offset, uint8_t nbits)
{
    /* Flujo de bits big-endian: el bit 0 del flujo es el MSB de buf[0]. */
    uint32_t value = 0;
    for (uint8_t i = 0; i < nbits; i++) {
        uint32_t pos  = bit_offset + i;
        uint8_t  byte = buf[pos >> 3];
        uint8_t  bit  = (uint8_t)((byte >> (7U - (pos & 7U))) & 1U);
        value = (value << 1) | bit;
    }
    return value;
}

static void pack_bits(uint8_t *buf, uint32_t bit_offset, uint8_t nbits, uint32_t value)
{
    for (uint8_t i = 0; i < nbits; i++) {
        uint32_t pos = bit_offset + i;
        uint8_t  bit = (uint8_t)((value >> (nbits - 1U - i)) & 1U);
        if (bit) { buf[pos >> 3] |= (uint8_t)(1U << (7U - (pos & 7U))); }
    }
}

float Telemetry_Dequantize(uint32_t q, uint8_t nbits)
{
    float levels = (float)((1UL << nbits) - 1UL);
    return TLM_LATENT_MIN + ((float)q) * (TLM_LATENT_MAX - TLM_LATENT_MIN) / levels;
}

static uint32_t quantize(float z, uint8_t nbits)
{
    uint32_t levels = (1UL << nbits) - 1UL;
    if (z <= TLM_LATENT_MIN) { return 0; }
    if (z >= TLM_LATENT_MAX) { return levels; }
    float q = (z - TLM_LATENT_MIN) * (float)levels / (TLM_LATENT_MAX - TLM_LATENT_MIN);
    return (uint32_t)(q + 0.5f);
}

static Telemetry_Result_t decode_v2(const uint8_t *buf, uint8_t len, Telemetry_Frame_t *out)
{
    uint8_t flags = (uint8_t)(buf[0] & 0x0FU);
    bool has_latent = (flags & TLM_V2_FLAG_LATENT) != 0U;
    uint8_t expected_len = has_latent ? (uint8_t)TLM_V2_MAX_LEN : (uint8_t)TLM_V2_HEADER_LEN;

    if (len != expected_len) {
        return TLM_ERR_LENGTH;
    }

    memset(out, 0, sizeof(*out));
    out->version    = TLM_PROTO_VERSION_V2;
    out->msg_type   = flags;
    out->flags_v2   = flags;
    out->anomaly_v2 = (flags & TLM_V2_FLAG_ANOMALY) != 0U;

    out->node_id = (uint16_t)((uint16_t)buf[1] | ((uint16_t)buf[2] << 8));
    out->seq16   = (uint16_t)((uint16_t)buf[3] | ((uint16_t)buf[4] << 8));
    out->seq     = (uint8_t)(out->seq16 & 0xFFU);

    int16_t temp_raw_cC = (int16_t)((uint16_t)buf[5] | ((uint16_t)buf[6] << 8));
    int16_t temp_ae_cC  = (int16_t)((uint16_t)buf[7] | ((uint16_t)buf[8] << 8));

    out->temp_raw = temp_raw_cC;
    out->temp_c   = (float)temp_raw_cC / 100.0f;
    out->sensor_fault = ((flags & TLM_V2_FLAG_SENSOR_ERR) != 0U) ||
                        (temp_raw_cC == INT16_MIN) ||
                        (out->temp_c < DS18B20_MIN_C) || (out->temp_c > DS18B20_MAX_C);

    out->temp_ae_valid = (temp_ae_cC != INT16_MIN) && ((flags & TLM_V2_FLAG_SENSOR_ERR) == 0U);
    out->temp_ae_c     = (float)temp_ae_cC / 100.0f;

    out->rmse_mC    = (uint16_t)((uint16_t)buf[9]  | ((uint16_t)buf[10] << 8));
    out->rmse_c     = (out->rmse_mC == 0xFFFFU) ? 0.0f : ((float)out->rmse_mC / 1000.0f);
    out->vdda_mV    = (uint16_t)((uint16_t)buf[11] | ((uint16_t)buf[12] << 8));
    out->vbat_mV    = (uint16_t)((uint16_t)buf[13] | ((uint16_t)buf[14] << 8));
    out->vsol_mV    = (uint16_t)((uint16_t)buf[15] | ((uint16_t)buf[16] << 8));
    out->tbat_cC    = (int16_t) ((uint16_t)buf[17] | ((uint16_t)buf[18] << 8));
    out->pwr_status = buf[19];
    out->model_slot = (uint8_t)((out->pwr_status & TLM_V2_PWR_MODEL_SLOT_Msk) >> TLM_V2_PWR_MODEL_SLOT_Pos);

    if (has_latent) {
        out->latent_v2_len = TLM_V2_LATENT_LEN;
        for (uint8_t i = 0; i < TLM_V2_LATENT_LEN; i++) {
            out->latent_v2[i] = (int8_t)buf[TLM_V2_HEADER_LEN + i];
        }
    }
    return TLM_OK;
}

Telemetry_Result_t Telemetry_Decode(const uint8_t *buf, uint8_t len, Telemetry_Frame_t *out)
{
    if (buf == NULL || out == NULL || len == 0U)            { return TLM_ERR_LENGTH; }

    uint8_t version = (uint8_t)(buf[0] >> 4);
    if (version == TLM_PROTO_VERSION_V2) {
        return decode_v2(buf, len, out);
    }

    if (len < TLM_FRAME_MIN_LEN || len > TLM_FRAME_MAX_LEN) { return TLM_ERR_LENGTH; }

    /* Trama v1: el CRC-8 se verifica primero para descartar tráfico ajeno. */
    if (Telemetry_Crc8(buf, (size_t)len - 1U) != buf[len - 1U]) { return TLM_ERR_CRC; }

    memset(out, 0, sizeof(*out));
    out->version  = version;
    out->msg_type = (uint8_t)(buf[0] & 0x0F);
    if (out->version != TLM_PROTO_VERSION) { return TLM_ERR_VERSION; }
    if (out->msg_type < TLM_MSG_TELEMETRY_LATENT || out->msg_type > TLM_MSG_HEARTBEAT) {
        return TLM_ERR_MSG_TYPE;
    }

    out->node_id  = (uint16_t)(buf[1] | ((uint16_t)buf[2] << 8));
    out->seq      = buf[3];
    out->seq16    = buf[3];
    out->temp_raw = (int16_t)((uint16_t)buf[4] | ((uint16_t)buf[5] << 8));
    out->temp_c   = (float)out->temp_raw / 16.0f;
    out->sensor_fault = (out->temp_raw == DS18B20_POWER_ON_RAW) ||
                        (out->temp_c < DS18B20_MIN_C) || (out->temp_c > DS18B20_MAX_C);

    uint8_t b = (uint8_t)(buf[6] >> 4);
    uint8_t n = (uint8_t)(buf[6] & 0x0F);
    if (b == 0U) { n = 0U; }
    if (n > 0U && (b < 2U || b > 8U)) { return TLM_ERR_LATENT_FORMAT; }

    uint32_t nbits    = (uint32_t)n * b;
    uint32_t packed   = (nbits + 7U) / 8U;
    if ((uint32_t)len != TLM_FRAME_MIN_LEN + packed)      { return TLM_ERR_LENGTH; }
    if (out->msg_type == TLM_MSG_TELEMETRY_LATENT && n == 0U) { return TLM_ERR_LATENT_FORMAT; }

    out->latent_bits = b;
    out->latent_len  = n;
    for (uint8_t i = 0; i < n; i++) {
        uint32_t q = Telemetry_UnpackBits(&buf[7], (uint32_t)i * b, b);
        out->latent_q[i] = (uint8_t)q;
        out->latent[i]   = Telemetry_Dequantize(q, b);
    }
    return TLM_OK;
}

uint8_t Telemetry_Encode(const Telemetry_Frame_t *in, uint8_t *out, uint8_t max_len)
{
    uint8_t n = (in->latent_bits == 0U) ? 0U : in->latent_len;
    uint8_t b = in->latent_bits;
    if (n > TLM_MAX_LATENT || (n > 0U && (b < 2U || b > 8U))) { return 0; }

    uint32_t packed = ((uint32_t)n * b + 7U) / 8U;
    uint32_t len    = TLM_FRAME_MIN_LEN + packed;
    if (len > TLM_FRAME_MAX_LEN || len > max_len) { return 0; }

    memset(out, 0, len);
    out[0] = (uint8_t)((TLM_PROTO_VERSION << 4) | (in->msg_type & 0x0F));
    out[1] = (uint8_t)(in->node_id & 0xFF);
    out[2] = (uint8_t)(in->node_id >> 8);
    out[3] = in->seq;
    out[4] = (uint8_t)((uint16_t)in->temp_raw & 0xFF);
    out[5] = (uint8_t)((uint16_t)in->temp_raw >> 8);
    out[6] = (uint8_t)((b << 4) | (n & 0x0F));
    for (uint8_t i = 0; i < n; i++) {
        pack_bits(&out[7], (uint32_t)i * b, b, quantize(in->latent[i], b));
    }
    out[len - 1U] = Telemetry_Crc8(out, len - 1U);
    return (uint8_t)len;
}

const char *Telemetry_ResultStr(Telemetry_Result_t r)
{
    switch (r) {
        case TLM_OK:                return "OK";
        case TLM_ERR_LENGTH:        return "LEN";
        case TLM_ERR_VERSION:       return "VER";
        case TLM_ERR_CRC:           return "CRC";
        case TLM_ERR_LATENT_FORMAT: return "LAT";
        case TLM_ERR_MSG_TYPE:      return "TYPE";
        default:                    return "?";
    }
}

uint32_t Telemetry_UpdateLinkStats(uint16_t node_id, uint8_t seq)
{
    Telemetry_LinkStats_t *slot = NULL;
    for (uint8_t i = 0; i < TLM_MAX_TRACKED_NODES; i++) {
        if (s_links[i].valid && s_links[i].node_id == node_id) { slot = &s_links[i]; break; }
    }
    if (slot == NULL) {
        for (uint8_t i = 0; i < TLM_MAX_TRACKED_NODES; i++) {
            if (!s_links[i].valid) { slot = &s_links[i]; break; }
        }
        if (slot == NULL) { return 0; }        /* tabla llena: no se rastrea */
        slot->valid    = true;
        slot->node_id  = node_id;
        slot->last_seq = seq;
        slot->received = 1;
        slot->lost     = 0;
        return 0;
    }

    uint8_t gap = (uint8_t)(seq - slot->last_seq);   /* aritmética módulo 256 */
    uint32_t lost = 0;
    if (gap == 0U) {
        return 0;                                    /* duplicado */
    } else if (gap < 128U) {
        lost = (uint32_t)gap - 1U;
    }
    /* gap >= 128: reinicio del nodo -> no se cuentan pérdidas */
    slot->lost += lost;
    slot->received++;
    slot->last_seq = seq;
    return lost;
}

const Telemetry_LinkStats_t *Telemetry_GetLinkStats(uint16_t node_id)
{
    for (uint8_t i = 0; i < TLM_MAX_TRACKED_NODES; i++) {
        if (s_links[i].valid && s_links[i].node_id == node_id) { return &s_links[i]; }
    }
    return NULL;
}
