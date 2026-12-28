#!/usr/bin/env python3
"""
GlacioGuard :: decodificador de tramas LoRa v2 y generador de ACK (gateway).

Trama v2 (little-endian, ver Core/Inc/power_manager.h -> GG_FrameHeader_t):

  off  tipo     campo
  0    uint8    ver_flags   [7:4] versión (=2), [3:0] flags
                            bit0 ANOMALY, bit1 SENSOR_ERR, bit2 LSE_FAIL, bit3 LATENT
  1    uint16   node_id
  3    uint16   seq
  5    int16    temp_raw_cC   (0x8000 = sin dato)
  7    int16    temp_ae_cC
  9    uint16   rmse_mC
  11   uint16   vdda_mV
  13   uint16   vbat_mV
  15   uint16   vsol_mV
  17   int16    tbat_cC       (0x8000 = sin dato)
  19   uint8    pwr_status    bit0 SOLAR_OFF, [2:1] fuente T_bat (0 NTC, 1 MCU, 2 ninguna),
                              bit3 SURVIVAL, bit4 ADC_ERR,
                              [6:5] slot modelo diario (0..3: 00h/06h/12h/18h BOT),
                              bit7 LINK_ACK_OK (último envío confirmado)
  20   int8[16] latent        (solo si LATENT; longitud exacta 36 B, si no 20 B)

Trama ACK de vuelta del gateway al nodo (6 B):
  [0xAC, 0x02, node_id_lo, node_id_hi, seq_lo, seq_hi]

Uso:
    python gateway_decoder.py <hex>
    python gateway_decoder.py --selftest
"""
from __future__ import annotations

import json
import struct
import sys

HDR = struct.Struct("<BHHhhHHHHhB")
ACK = struct.Struct("<BBHH")
FLAGS = {0: "ANOMALY", 1: "SENSOR_ERR", 2: "LSE_FAIL", 3: "LATENT"}
TBAT_SRC = {0: "NTC", 1: "MCU", 2: "NINGUNA", 3: "?"}
MODEL_SLOTS = {
    0: "madrugada_00h",
    1: "amanecer_06h",
    2: "mediodia_12h",
    3: "atardecer_18h",
}
assert HDR.size == 20
assert ACK.size == 6


def _t(v: int) -> float | None:
    return None if v == -32768 else v / 100.0


def build_ack(node_id: int, seq: int) -> bytes:
    """Construye la trama ACK de 6 B esperada por LoRa_SendWithAck()."""
    return ACK.pack(0xAC, 2, node_id & 0xFFFF, seq & 0xFFFF)


def decode(payload: bytes) -> dict:
    if len(payload) < HDR.size:
        raise ValueError(f"trama corta: {len(payload)} B < {HDR.size} B")
    (vf, node, seq, t_raw, t_ae, rmse, vdda, vbat, vsol, tbat, pwr) = HDR.unpack_from(payload)
    if (vf >> 4) != 2:
        raise ValueError(f"versión de trama {vf >> 4} no soportada (se espera 2)")
    flags = [name for bit, name in FLAGS.items() if vf & (1 << bit)]
    has_latent = "LATENT" in flags
    expected_len = HDR.size + (16 if has_latent else 0)
    if len(payload) != expected_len:
        raise ValueError(
            f"longitud inválida: {len(payload)} B (se esperan exactamente {expected_len} B)"
        )

    slot = (pwr >> 5) & 0x03
    out = {
        "version": vf >> 4,
        "flags": flags,
        "node_id": f"0x{node:04X}",
        "seq": seq,
        "temp_c": _t(t_raw),
        "temp_denoised_c": _t(t_ae),
        "rmse_c": None if rmse == 0xFFFF else rmse / 1000.0,
        "vdda_v": vdda / 1000.0,
        "vbat_v": vbat / 1000.0,
        "vsolar_v": vsol / 1000.0,
        "tbat_c": _t(tbat),
        "tbat_source": TBAT_SRC[(pwr >> 1) & 0x3],
        "solar_off": bool(pwr & 0x01),
        "survival_mode": bool(pwr & 0x08),
        "adc_error": bool(pwr & 0x10),
        "model_slot": slot,
        "model_name": MODEL_SLOTS[slot],
        "last_link_ack_ok": bool(pwr & 0x80),
        "ack_hex": build_ack(node, seq).hex(),
    }
    if has_latent:
        out["latent_int8"] = list(struct.unpack_from("<16b", payload, HDR.size))
    return out


def _selftest() -> None:
    # 1) Trama base de 20 B (slot 2 = mediodía, ACK previo OK)
    frame20 = HDR.pack(0x21, 0x0001, 7, -1250, -1243, 210, 3301, 3987, 5120, -350, 0xC1)
    d = decode(frame20)
    assert d["flags"] == ["ANOMALY"] and d["temp_c"] == -12.5 and d["solar_off"]
    assert d["tbat_c"] == -3.5 and d["vbat_v"] == 3.987 and d["tbat_source"] == "NTC"
    assert d["model_slot"] == 2 and d["model_name"] == "mediodia_12h" and d["last_link_ack_ok"]
    assert d["ack_hex"] == "ac0201000700"

    # 2) Trama con latente (36 B exactos, flag LATENT activo)
    frame36 = HDR.pack(0x29, 0x0001, 8, -510, -490, 450, 3290, 3850, 0, -200, 0x21) + bytes(range(16))
    d36 = decode(frame36)
    assert "LATENT" in d36["flags"] and d36["latent_int8"] == list(range(16))
    assert d36["model_slot"] == 1 and d36["model_name"] == "amanecer_06h"

    # 3) Debe rechazar bytes sobrantes
    for bad in (frame20 + b"\x00", frame36 + b"\x00"):
        try:
            decode(bad)
            raise AssertionError("debió rechazar longitud sobrante")
        except ValueError:
            pass

    print("selftest OK:", frame20.hex())


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    if sys.argv[1] == "--selftest":
        _selftest()
    else:
        print(json.dumps(decode(bytes.fromhex(sys.argv[1])), indent=2, ensure_ascii=False))
