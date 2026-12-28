#!/usr/bin/env python3
"""
GlacioGuard-Bolivia — Decodificador de tramas LoRa (protocolo v1).

Espejo exacto de Core/Src/telemetry_decoder.c. Convierte tramas hex crudas
(capturadas por UART del gateway, o desde el CSV de la SD) en arreglos NumPy
para validar el modelo Autoencoder.

Formato de trama v1 (8..16 bytes, little-endian):
    [0]    hdr      : [7:4] versión (=1) | [3:0] tipo (1=temp+latente, 2=temp, 3=heartbeat)
    [1:3]  node_id  : uint16 LE
    [3]    seq      : uint8
    [4:6]  temp_raw : int16 LE, DS18B20 (LSB = 1/16 °C)
    [6]    lat_desc : [7:4] bits por elemento b | [3:0] N elementos
    [7:-1] latent   : N*b bits empaquetados MSB-first
    [-1]   crc8     : CRC-8/SMBUS (poly 0x07, init 0x00) de bytes [0:-1]

Uso:
    python decoder.py --hex 1101000500C3FF88...           # una trama
    python decoder.py --uart-log captura.txt --npz out.npz
    python decoder.py --serial COM5 --sync-time --npz live.npz   (requiere pyserial)
    python decoder.py --csv GG_000.CSV                    # resumen del CSV de la SD
    python decoder.py --selftest
"""
from __future__ import annotations

import argparse
import sys
import time
from dataclasses import dataclass, field
from typing import Iterable, List, Optional

import numpy as np

# ---- Constantes (deben coincidir con Core/Inc/gw_config.h) -----------------
PROTO_VERSION = 1
FRAME_MIN_LEN = 8
FRAME_MAX_LEN = 16
MAX_LATENT = 15
LATENT_MIN = -4.0
LATENT_MAX = 4.0
DS18B20_POWER_ON_RAW = 0x0550

MSG_TELEMETRY_LATENT = 0x1
MSG_TELEMETRY = 0x2
MSG_HEARTBEAT = 0x3


class FrameError(ValueError):
    """Trama inválida (longitud, CRC, versión o formato del latente)."""


# ---- Primitivas -------------------------------------------------------------
def crc8(data: bytes) -> int:
    """CRC-8/SMBUS: poly 0x07, init 0x00, sin reflexión, xorout 0x00."""
    crc = 0
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def unpack_bits(buf: bytes, n: int, nbits: int) -> np.ndarray:
    """Desempaqueta n enteros sin signo de nbits (flujo MSB-first)."""
    if n == 0:
        return np.zeros(0, dtype=np.uint8)
    bits = np.unpackbits(np.frombuffer(buf, dtype=np.uint8))  # MSB-first por byte
    bits = bits[: n * nbits].reshape(n, nbits)
    weights = 1 << np.arange(nbits - 1, -1, -1)
    return (bits * weights).sum(axis=1).astype(np.uint8)


def pack_bits(values: Iterable[int], nbits: int) -> bytes:
    bits: List[int] = []
    for v in values:
        bits.extend((int(v) >> (nbits - 1 - i)) & 1 for i in range(nbits))
    if not bits:
        return b""
    arr = np.array(bits, dtype=np.uint8)
    return np.packbits(arr).tobytes()  # rellena con ceros a la derecha


def dequantize(q: np.ndarray, nbits: int) -> np.ndarray:
    levels = (1 << nbits) - 1
    # float32 para reproducir exactamente la aritmética del MCU
    return (np.float32(LATENT_MIN)
            + q.astype(np.float32) * np.float32(LATENT_MAX - LATENT_MIN) / np.float32(levels))


def quantize(z: np.ndarray, nbits: int) -> np.ndarray:
    levels = (1 << nbits) - 1
    z = np.asarray(z, dtype=np.float32)
    q = (z - np.float32(LATENT_MIN)) * np.float32(levels) / np.float32(LATENT_MAX - LATENT_MIN)
    q = np.floor(q + np.float32(0.5))  # mismo redondeo que el C: (uint32_t)(q + 0.5f)
    q = np.where(z <= LATENT_MIN, 0, q)
    q = np.where(z >= LATENT_MAX, levels, q)
    return q.astype(np.uint8)


# ---- Estructura decodificada ------------------------------------------------
@dataclass
class TelemetryFrame:
    version: int
    msg_type: int
    node_id: int
    seq: int
    temp_raw: int
    temp_c: float
    sensor_fault: bool
    latent_bits: int
    latent_q: np.ndarray = field(repr=False)
    latent: np.ndarray
    raw: bytes = field(repr=False)

    def as_dict(self) -> dict:
        return {
            "version": self.version, "msg_type": self.msg_type, "node_id": self.node_id,
            "seq": self.seq, "temp_raw": self.temp_raw, "temp_c": self.temp_c,
            "sensor_fault": self.sensor_fault, "latent_bits": self.latent_bits,
            "latent_q": self.latent_q, "latent": self.latent,
        }


def parse_lora_frame(hex_data: str | bytes) -> TelemetryFrame:
    """
    Convierte una trama hex cruda (p.ej. 'A1B2...' o bytes) en TelemetryFrame.
    `latent` y `latent_q` son np.ndarray (float32 / uint8) listos para el modelo.
    Lanza FrameError si la trama no es válida.
    """
    if isinstance(hex_data, (bytes, bytearray)):
        buf = bytes(hex_data)
    else:
        cleaned = "".join(hex_data.split()).replace("0x", "").replace(":", "")
        try:
            buf = bytes.fromhex(cleaned)
        except ValueError as exc:
            raise FrameError(f"hex inválido: {exc}") from exc

    n_bytes = len(buf)
    if not FRAME_MIN_LEN <= n_bytes <= FRAME_MAX_LEN:
        raise FrameError(f"longitud {n_bytes} fuera de [{FRAME_MIN_LEN},{FRAME_MAX_LEN}]")
    if crc8(buf[:-1]) != buf[-1]:
        raise FrameError(f"CRC: calculado 0x{crc8(buf[:-1]):02X} != recibido 0x{buf[-1]:02X}")

    version, msg_type = buf[0] >> 4, buf[0] & 0x0F
    if version != PROTO_VERSION:
        raise FrameError(f"versión {version} no soportada")
    if msg_type not in (MSG_TELEMETRY_LATENT, MSG_TELEMETRY, MSG_HEARTBEAT):
        raise FrameError(f"tipo de mensaje {msg_type} desconocido")

    node_id = int.from_bytes(buf[1:3], "little")
    seq = buf[3]
    temp_raw = int.from_bytes(buf[4:6], "little", signed=True)
    temp_c = temp_raw / 16.0
    sensor_fault = temp_raw == DS18B20_POWER_ON_RAW or not (-55.0 <= temp_c <= 125.0)

    b, n = buf[6] >> 4, buf[6] & 0x0F
    if b == 0:
        n = 0
    if n > 0 and not 2 <= b <= 8:
        raise FrameError(f"bits por elemento {b} fuera de [2,8]")
    packed = (n * b + 7) // 8
    if n_bytes != FRAME_MIN_LEN + packed:
        raise FrameError(f"longitud {n_bytes} != {FRAME_MIN_LEN + packed} esperada para N={n}, b={b}")
    if msg_type == MSG_TELEMETRY_LATENT and n == 0:
        raise FrameError("tipo 1 sin vector latente")

    q = unpack_bits(buf[7:7 + packed], n, b) if n else np.zeros(0, dtype=np.uint8)
    z = dequantize(q, b) if n else np.zeros(0, dtype=np.float32)

    return TelemetryFrame(version, msg_type, node_id, seq, temp_raw, temp_c, sensor_fault,
                          b, q, z, buf)


def build_lora_frame(node_id: int, seq: int, temp_c: float,
                     latent: Optional[np.ndarray] = None, bits: int = 6,
                     msg_type: Optional[int] = None) -> bytes:
    """Codificador de referencia (equivalente a Telemetry_Encode en C)."""
    latent = np.zeros(0, dtype=np.float32) if latent is None else np.asarray(latent, np.float32)
    n = len(latent)
    if n > MAX_LATENT:
        raise ValueError("máximo 15 elementos latentes")
    if n and not 2 <= bits <= 8:
        raise ValueError("bits debe estar en [2,8]")
    b = bits if n else 0
    if msg_type is None:
        msg_type = MSG_TELEMETRY_LATENT if n else MSG_TELEMETRY
    temp_raw = int(round(temp_c * 16.0))
    body = bytearray()
    body.append((PROTO_VERSION << 4) | (msg_type & 0x0F))
    body += int(node_id).to_bytes(2, "little")
    body.append(seq & 0xFF)
    body += temp_raw.to_bytes(2, "little", signed=True)
    body.append((b << 4) | (n & 0x0F))
    body += pack_bits(quantize(latent, b), b) if n else b""
    if len(body) + 1 > FRAME_MAX_LEN:
        raise ValueError(f"trama de {len(body) + 1} B excede {FRAME_MAX_LEN} B (reduce N o b)")
    body.append(crc8(bytes(body)))
    return bytes(body)


# ---- Parsers de las salidas del gateway --------------------------------------
@dataclass
class RxRecord:
    timestamp: str
    tick_ms: int
    rssi_dbm: int
    snr_db: float
    frame: Optional[TelemetryFrame]
    error: Optional[str]


def parse_uart_line(line: str) -> Optional[RxRecord]:
    """
    Línea del gateway:  RX,<timestamp>,<tick_ms>,<rssi>,<snr>,<len>,<HEX>
    Devuelve None para líneas que no son RX (DEC, STAT, banners...).
    """
    line = line.strip()
    if not line.startswith("RX,"):
        return None
    parts = line.split(",")
    if len(parts) != 7:
        return None
    _, ts, tick, rssi, snr, _length, hexs = parts
    try:
        frame, err = parse_lora_frame(hexs), None
    except FrameError as exc:
        frame, err = None, str(exc)
    return RxRecord(ts, int(tick), int(rssi), float(snr), frame, err)


def records_to_arrays(records: List[RxRecord]) -> dict:
    """
    Agrupa tramas válidas en arreglos NumPy:
      latent [N, L] float32 (NaN-padded si L varía), latent_q [N, L] (255 = vacío),
      temp_c [N], node_id [N], seq [N], rssi [N], snr [N], tick_ms [N]
    """
    good = [r for r in records if r.frame is not None]
    n = len(good)
    lmax = max((len(r.frame.latent) for r in good), default=0)
    latent = np.full((n, lmax), np.nan, dtype=np.float32)
    latent_q = np.full((n, lmax), 255, dtype=np.uint8)
    for i, r in enumerate(good):
        k = len(r.frame.latent)
        latent[i, :k] = r.frame.latent
        latent_q[i, :k] = r.frame.latent_q
    return {
        "latent": latent,
        "latent_q": latent_q,
        "temp_c": np.array([r.frame.temp_c for r in good], dtype=np.float32),
        "sensor_fault": np.array([r.frame.sensor_fault for r in good], dtype=bool),
        "node_id": np.array([r.frame.node_id for r in good], dtype=np.uint16),
        "seq": np.array([r.frame.seq for r in good], dtype=np.uint8),
        "rssi_dbm": np.array([r.rssi_dbm for r in good], dtype=np.int16),
        "snr_db": np.array([r.snr_db for r in good], dtype=np.float32),
        "tick_ms": np.array([r.tick_ms for r in good], dtype=np.int64),
        "timestamp": np.array([r.timestamp for r in good]),
    }


def load_uart_log(path: str) -> List[RxRecord]:
    out: List[RxRecord] = []
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for line in fh:
            rec = parse_uart_line(line)
            if rec is not None:
                out.append(rec)
    return out


def load_sd_csv(path: str) -> np.ndarray:
    """Carga GG_nnn.CSV de la SD como arreglo estructurado NumPy (NaN en vacíos)."""
    return np.genfromtxt(
        path, delimiter=",", names=True, dtype=None, encoding="utf-8",
        missing_values="", filling_values=np.nan,
    )


def packet_delivery_ratio(node_ids: np.ndarray, seqs: np.ndarray) -> dict:
    """PDR por nodo a partir del contador de secuencia de 8 bits."""
    result = {}
    for nid in np.unique(node_ids):
        s = seqs[node_ids == nid].astype(np.int32)
        if len(s) < 2:
            result[int(nid)] = {"received": len(s), "lost": 0, "pdr": 1.0}
            continue
        gaps = np.diff(s) % 256
        gaps = gaps[(gaps > 0) & (gaps < 128)]   # descarta duplicados y reinicios
        lost = int((gaps - 1).sum())
        rx = len(s)
        result[int(nid)] = {"received": rx, "lost": lost, "pdr": rx / (rx + lost)}
    return result


# ---- Captura en vivo ---------------------------------------------------------
def capture_serial(port: str, baud: int, sync_time: bool, duration: float,
                   log_path: Optional[str]) -> List[RxRecord]:
    try:
        import serial  # pyserial
    except ImportError:
        sys.exit("pyserial no instalado: pip install pyserial")

    records: List[RxRecord] = []
    log_fh = open(log_path, "a", encoding="utf-8") if log_path else None
    with serial.Serial(port, baud, timeout=0.5) as ser:
        if sync_time:
            ser.write(f"T={int(time.time())}\n".encode())
        t_end = time.time() + duration if duration > 0 else float("inf")
        try:
            while time.time() < t_end:
                line = ser.readline().decode("utf-8", errors="replace")
                if not line:
                    continue
                if log_fh:
                    log_fh.write(line if line.endswith("\n") else line + "\n")
                rec = parse_uart_line(line)
                if rec is None:
                    print(line.rstrip())
                    continue
                records.append(rec)
                if rec.frame:
                    f = rec.frame
                    print(f"[{rec.timestamp}] node=0x{f.node_id:04X} seq={f.seq:3d} "
                          f"T={f.temp_c:+.4f}C z={np.array2string(f.latent, precision=2)} "
                          f"RSSI={rec.rssi_dbm} SNR={rec.snr_db}")
                else:
                    print(f"[{rec.timestamp}] TRAMA INVÁLIDA: {rec.error}")
        except KeyboardInterrupt:
            pass
    if log_fh:
        log_fh.close()
    return records


# ---- Autoprueba ---------------------------------------------------------------
def selftest() -> None:
    rng = np.random.default_rng(2026)
    for bits in range(2, 9):
        for n in range(0, MAX_LATENT + 1):
            if FRAME_MIN_LEN + (n * bits + 7) // 8 > FRAME_MAX_LEN:
                continue
            z = rng.uniform(LATENT_MIN, LATENT_MAX, n).astype(np.float32)
            temp = float(rng.uniform(-30, 10))
            fr = build_lora_frame(0x0001, 42, temp, z if n else None, bits)
            dec = parse_lora_frame(fr.hex())
            step = (LATENT_MAX - LATENT_MIN) / ((1 << bits) - 1)
            assert dec.node_id == 1 and dec.seq == 42
            assert abs(dec.temp_c - round(temp * 16) / 16) < 1e-9
            assert len(dec.latent) == n
            if n:
                assert np.all(np.abs(dec.latent - z) <= step / 2 + 1e-5), (bits, n)
    # corrupción -> CRC
    fr = bytearray(build_lora_frame(7, 1, -2.5, np.zeros(8), 6))
    fr[4] ^= 0x01
    try:
        parse_lora_frame(bytes(fr))
        raise AssertionError("CRC no detectó corrupción")
    except FrameError:
        pass
    # vector conocido (también usado como prueba cruzada con el firmware C)
    known = build_lora_frame(0x0001, 0x2A, -3.25, np.array([-4, 4, 0, 1, -1, 2, -2, 0.5]), 6)
    print("Trama de referencia (node=1, seq=42, T=-3.25, N=8, b=6):", known.hex().upper())
    print("selftest OK")


# ---- CLI ---------------------------------------------------------------------
def main() -> None:
    ap = argparse.ArgumentParser(description="Decodificador de tramas GlacioGuard v1")
    ap.add_argument("--hex", nargs="+", help="una o más tramas hex")
    ap.add_argument("--uart-log", help="archivo de log capturado del VCP")
    ap.add_argument("--serial", help="puerto serie del gateway (COM5, /dev/ttyACM0)")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--sync-time", action="store_true", help="enviar T=<epoch> al gateway")
    ap.add_argument("--duration", type=float, default=0, help="segundos de captura (0 = Ctrl+C)")
    ap.add_argument("--save-log", help="guardar líneas crudas del puerto serie")
    ap.add_argument("--csv", help="CSV de la SD (GG_nnn.CSV)")
    ap.add_argument("--npz", help="guardar arreglos NumPy en .npz")
    ap.add_argument("--selftest", action="store_true")
    args = ap.parse_args()

    if args.selftest:
        selftest()
        return

    records: List[RxRecord] = []
    if args.hex:
        for h in args.hex:
            try:
                f = parse_lora_frame(h)
                print(f)
                print("  latent  =", np.array2string(f.latent, precision=4))
                print("  latent_q=", f.latent_q)
                records.append(RxRecord("", 0, 0, 0.0, f, None))
            except FrameError as exc:
                print(f"{h}: ERROR {exc}")
    if args.uart_log:
        records += load_uart_log(args.uart_log)
    if args.serial:
        records += capture_serial(args.serial, args.baud, args.sync_time, args.duration, args.save_log)

    if records:
        arrays = records_to_arrays(records)
        n_bad = sum(r.frame is None for r in records)
        print(f"\nTramas: {len(records)} (válidas {len(records) - n_bad}, inválidas {n_bad})")
        if len(arrays["node_id"]):
            for nid, s in packet_delivery_ratio(arrays["node_id"], arrays["seq"]).items():
                print(f"  nodo 0x{nid:04X}: rx={s['received']} perdidas={s['lost']} PDR={s['pdr']:.3f}")
            print(f"  latent shape: {arrays['latent'].shape}")
        if args.npz:
            np.savez(args.npz, **arrays)
            print(f"Guardado {args.npz}")

    if args.csv:
        data = load_sd_csv(args.csv)
        print(f"{args.csv}: {data.size} filas, columnas {data.dtype.names}")
        if data.size:
            a = np.atleast_1d(data)
            print(f"  temp_decoded_c: min={np.nanmin(a['temp_decoded_c']):.3f} "
                  f"max={np.nanmax(a['temp_decoded_c']):.3f}")
            print(f"  anomaly_score : max={np.nanmax(a['anomaly_score']):.3f}")

    if not (args.hex or args.uart_log or args.serial or args.csv):
        ap.print_help()


if __name__ == "__main__":
    main()
