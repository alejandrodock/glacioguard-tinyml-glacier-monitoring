#!/usr/bin/env python3
"""
GlacioGuard-Bolivia — Evaluación del Autoencoder térmico y exportación a C.

Flujo:
  1. Carga series de temperatura (CSV de la SD o de laboratorio) o genera una
     serie sintética de glaciar (ciclo diurno + deriva + ruido + anomalías).
  2. Entrena (o carga) un autoencoder:   ventana W=16 -> z (L=8) -> ventana W.
       encoder: Linear(W,H) -> ReLU -> Linear(H,L) -> 4*tanh   (z en [-4,4])
       decoder: Linear(L,H) -> ReLU -> Linear(H,W)             (lo que corre el MCU)
     Sin PyTorch: autoencoder lineal por PCA blanqueado (H = 0).
  3. Simula el enlace: cuantiza z a b bits exactamente como el nodo
     (decoder.quantize) y reconstruye con una réplica NumPy del C del gateway.
  4. Reporta RMSE, residuo de la última muestra, AUC de detección de anomalías.
  5. --export-c genera Core/Inc/autoencoder_weights.h para el firmware.
  6. --tflite opcionalmente evalúa un modelo .tflite (decoder) con la misma data.

Ejemplos:
  python test_autoencoder_eval.py --synthetic --epochs 60 --export-c ../Core/Inc/autoencoder_weights.h
  python test_autoencoder_eval.py --csv GG_000.CSV --column temp_c --bits 6
  python test_autoencoder_eval.py --uart-log captura.txt      # reconstruye tramas reales
"""
from __future__ import annotations

import argparse
import math
import os
import sys
from dataclasses import dataclass
from typing import Optional, Tuple

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import decoder as gg  # noqa: E402  (mismo directorio)

WINDOW = 16
LATENT = 8
HIDDEN = 16

try:
    import torch
    import torch.nn as nn
    HAVE_TORCH = True
except ImportError:  # pragma: no cover
    HAVE_TORCH = False


# =============================================================================
#  Datos
# =============================================================================
def synthetic_glacier_series(n: int = 20000, dt_min: float = 10.0, seed: int = 0
                             ) -> Tuple[np.ndarray, np.ndarray]:
    """Temperatura de superficie/hielo: media -6 °C, ciclo diurno 4 °C, deriva
    estacional, ruido del DS18B20 (cuantizado a 1/16 °C) y anomalías inyectadas
    (saltos de fusión, escalones de falla de sensor, picos)."""
    rng = np.random.default_rng(seed)
    t = np.arange(n) * dt_min / 60.0                       # horas
    temp = (-6.0
            + 4.0 * np.sin(2 * np.pi * (t - 9) / 24.0)
            + 2.0 * np.sin(2 * np.pi * t / (24.0 * 60))
            + np.cumsum(rng.normal(0, 0.02, n)))
    temp += rng.normal(0, 0.15, n)
    labels = np.zeros(n, dtype=bool)
    for _ in range(n // 800):
        i = rng.integers(WINDOW, n - 60)
        kind = rng.integers(3)
        L = int(rng.integers(6, 40))
        if kind == 0:   temp[i:i + L] += rng.uniform(3, 7)         # evento de fusión
        elif kind == 1: temp[i:i + L] = temp[i]                    # sensor congelado
        else:           temp[i] += rng.choice([-1, 1]) * rng.uniform(4, 10)  # pico
        labels[i:i + L] = True
    temp = np.round(temp * 16) / 16                         # resolución DS18B20
    return temp.astype(np.float32), labels


def make_windows(series: np.ndarray, labels: Optional[np.ndarray] = None
                 ) -> Tuple[np.ndarray, np.ndarray]:
    idx = np.arange(WINDOW)[None, :] + np.arange(len(series) - WINDOW + 1)[:, None]
    X = series[idx]
    y = labels[idx[:, -1]] if labels is not None else np.zeros(len(X), dtype=bool)
    return X.astype(np.float32), y


def load_csv_series(path: str, column: str) -> np.ndarray:
    data = np.atleast_1d(gg.load_sd_csv(path))
    s = np.asarray(data[column], dtype=np.float32)
    return s[~np.isnan(s)]


# =============================================================================
#  Modelos
# =============================================================================
@dataclass
class DecoderWeights:
    W1: Optional[np.ndarray]   # [H, L] o None si H = 0
    B1: Optional[np.ndarray]
    W2: np.ndarray             # [W, H] o [W, L]
    B2: np.ndarray
    mean: float
    std: float


if HAVE_TORCH:
    class ThermalAE(nn.Module):
        def __init__(self):
            super().__init__()
            self.enc = nn.Sequential(nn.Linear(WINDOW, HIDDEN), nn.ReLU(), nn.Linear(HIDDEN, LATENT))
            self.dec = nn.Sequential(nn.Linear(LATENT, HIDDEN), nn.ReLU(), nn.Linear(HIDDEN, WINDOW))

        def encode(self, x):
            return 4.0 * torch.tanh(self.enc(x))      # acota z al rango de cuantización

        def forward(self, x):
            return self.dec(self.encode(x))


def train_torch(Xn: np.ndarray, epochs: int, bits: int, seed: int = 0):
    torch.manual_seed(seed)
    model = ThermalAE()
    opt = torch.optim.Adam(model.parameters(), lr=3e-3)
    X = torch.from_numpy(Xn)
    step = (gg.LATENT_MAX - gg.LATENT_MIN) / ((1 << bits) - 1)
    for ep in range(epochs):
        perm = torch.randperm(len(X))
        total = 0.0
        for i in range(0, len(X), 256):
            xb = X[perm[i:i + 256]]
            z = model.encode(xb)
            # ruido uniforme = cuantización simulada (robustez a b bits)
            z = z + (torch.rand_like(z) - 0.5) * step
            loss = nn.functional.mse_loss(model.dec(z), xb)
            opt.zero_grad()
            loss.backward()
            opt.step()
            total += loss.item() * len(xb)
        if ep % max(1, epochs // 10) == 0 or ep == epochs - 1:
            print(f"  epoch {ep:3d}  mse(norm)={total / len(X):.5f}")
    model.eval()

    def encode(xn: np.ndarray) -> np.ndarray:
        with torch.no_grad():
            return model.encode(torch.from_numpy(xn)).numpy()

    d = model.dec
    w = DecoderWeights(d[0].weight.detach().numpy().copy(), d[0].bias.detach().numpy().copy(),
                       d[2].weight.detach().numpy().copy(), d[2].bias.detach().numpy().copy(), 0.0, 1.0)
    return encode, w, model


def train_pca(Xn: np.ndarray):
    """AE lineal: z = 4*tanh-free PCA blanqueado y recortado a [-4,4]."""
    mu = Xn.mean(axis=0)
    U, S, Vt = np.linalg.svd(Xn - mu, full_matrices=False)
    comps = Vt[:LATENT]                                   # [L, W]
    scale = S[:LATENT] / math.sqrt(len(Xn))               # σ de cada componente

    def encode(xn: np.ndarray) -> np.ndarray:
        return np.clip(((xn - mu) @ comps.T) / scale, gg.LATENT_MIN, gg.LATENT_MAX)

    W2 = (comps.T * scale).astype(np.float32)             # [W, L]
    w = DecoderWeights(None, None, W2, mu.astype(np.float32), 0.0, 1.0)
    return encode, w


# =============================================================================
#  Réplica NumPy del firmware (autoencoder_bridge.c) en float32
# =============================================================================
def mcu_decode(z: np.ndarray, w: DecoderWeights) -> np.ndarray:
    z = z.astype(np.float32)
    h = z
    if w.W1 is not None:
        h = np.maximum(z @ w.W1.T + w.B1, 0).astype(np.float32)
    y = (h @ w.W2.T + w.B2).astype(np.float32)
    return y * np.float32(w.std) + np.float32(w.mean)


def link_quantize(z: np.ndarray, bits: int) -> np.ndarray:
    """z -> q (nodo) -> z' (gateway): idéntico al protocolo real."""
    return gg.dequantize(gg.quantize(z, bits), bits).reshape(z.shape)


def roc_auc(scores: np.ndarray, labels: np.ndarray) -> float:
    pos, neg = scores[labels], scores[~labels]
    if len(pos) == 0 or len(neg) == 0:
        return float("nan")
    order = np.argsort(np.concatenate([neg, pos]))
    ranks = np.empty_like(order, dtype=np.float64)
    ranks[order] = np.arange(1, len(order) + 1)
    return float((ranks[len(neg):].sum() - len(pos) * (len(pos) + 1) / 2) / (len(pos) * len(neg)))


# =============================================================================
#  Exportación a C
# =============================================================================
def _c_array(name: str, a: np.ndarray) -> str:
    if a.ndim == 1:
        body = ", ".join(f"{v:.8e}f" for v in a)
        return f"static const float {name}[{a.shape[0]}] = {{ {body} }};\n"
    rows = ",\n    ".join("{ " + ", ".join(f"{v:.8e}f" for v in r) + " }" for r in a)
    return f"static const float {name}[{a.shape[0]}][{a.shape[1]}] = {{\n    {rows}\n}};\n"


def export_c_header(path: str, w: DecoderWeights, resid_sigma: float, norm_p99: float) -> None:
    hidden = 0 if w.W1 is None else w.W1.shape[0]
    lines = [
        "/* AUTO-GENERADO por tools_python/test_autoencoder_eval.py — NO EDITAR */",
        "#ifndef AUTOENCODER_WEIGHTS_H", "#define AUTOENCODER_WEIGHTS_H", "",
        "#define AE_WEIGHTS_VALID   1",
        f"#define AE_LATENT_DIM      {w.W2.shape[1] if hidden == 0 else w.W1.shape[1]}",
        f"#define AE_HIDDEN_DIM      {hidden}",
        f"#define AE_OUT_DIM         {w.W2.shape[0]}", "",
        f"#define AE_OUT_MEAN        ({w.mean:.8e}f)",
        f"#define AE_OUT_STD         ({w.std:.8e}f)",
        f"#define AE_RESID_SIGMA     ({resid_sigma:.8e}f)",
        f"#define AE_LATENT_NORM_P99 ({norm_p99:.8e}f)", "",
    ]
    src = "\n".join(lines) + "\n"
    if hidden:
        src += _c_array("AE_W1", w.W1) + _c_array("AE_B1", w.B1)
    src += _c_array("AE_W2", w.W2) + _c_array("AE_B2", w.B2)
    src += "\n#endif /* AUTOENCODER_WEIGHTS_H */\n"
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(src)
    print(f"Header C exportado: {path}  ({w.W2.size + (w.W1.size if hidden else 0)} pesos)")


# =============================================================================
#  TFLite (opcional)
# =============================================================================
def eval_tflite(path: str, z: np.ndarray, mean: float, std: float) -> Optional[np.ndarray]:
    try:
        from tflite_runtime.interpreter import Interpreter
    except ImportError:
        try:
            from tensorflow.lite.python.interpreter import Interpreter  # type: ignore
        except ImportError:
            print("TFLite no disponible (pip install tflite-runtime o tensorflow)")
            return None
    itp = Interpreter(model_path=path)
    itp.allocate_tensors()
    inp, out = itp.get_input_details()[0], itp.get_output_details()[0]
    res = []
    for row in z.astype(np.float32):
        x = row[None, :]
        if inp["dtype"] == np.int8:                      # modelo cuantizado int8
            s, zp = inp["quantization"]
            x = np.clip(np.round(x / s + zp), -128, 127).astype(np.int8)
        itp.set_tensor(inp["index"], x)
        itp.invoke()
        y = itp.get_tensor(out["index"])[0]
        if out["dtype"] == np.int8:
            s, zp = out["quantization"]
            y = (y.astype(np.float32) - zp) * s
        res.append(y)
    return np.array(res, dtype=np.float32) * std + mean


# =============================================================================
#  Main
# =============================================================================
def main() -> None:
    ap = argparse.ArgumentParser(description="Evaluación del Autoencoder GlacioGuard")
    ap.add_argument("--synthetic", action="store_true", help="usar serie sintética de glaciar")
    ap.add_argument("--csv", help="CSV con serie de temperatura (p.ej. GG_000.CSV)")
    ap.add_argument("--column", default="temp_c")
    ap.add_argument("--uart-log", help="log del gateway: reconstruir tramas reales")
    ap.add_argument("--bits", type=int, default=6, help="bits por elemento latente en el enlace")
    ap.add_argument("--epochs", type=int, default=40)
    ap.add_argument("--force-pca", action="store_true", help="ignorar PyTorch y usar PCA")
    ap.add_argument("--export-c", help="ruta de salida para autoencoder_weights.h")
    ap.add_argument("--save-torch", help="guardar state_dict de PyTorch (.pt)")
    ap.add_argument("--tflite", help="modelo .tflite del decoder para comparar")
    args = ap.parse_args()

    frame_len = gg.FRAME_MIN_LEN + (LATENT * args.bits + 7) // 8
    if frame_len > gg.FRAME_MAX_LEN:
        sys.exit(f"L={LATENT}, b={args.bits} => trama de {frame_len} B > {gg.FRAME_MAX_LEN} B")
    print(f"Enlace: L={LATENT}, b={args.bits} bits -> trama de {frame_len} bytes")

    # ---- datos ----
    if args.csv:
        series, labels = load_csv_series(args.csv, args.column), None
        print(f"Serie real: {len(series)} muestras de '{args.column}'")
    else:
        series, labels = synthetic_glacier_series()
        print(f"Serie sintética: {len(series)} muestras, {labels.mean() * 100:.1f}% anómalas")
    X, y = make_windows(series, labels)
    split = int(0.7 * len(X))
    Xtr, Xte, yte = X[:split], X[split:], y[split:]
    if labels is not None:
        Xtr = Xtr[~y[:split]]                     # entrenar solo con régimen normal
    mean, std = float(Xtr.mean()), float(Xtr.std() + 1e-6)
    norm = lambda a: ((a - mean) / std).astype(np.float32)  # noqa: E731

    # ---- entrenamiento ----
    use_torch = HAVE_TORCH and not args.force_pca
    print(f"Backend: {'PyTorch MLP' if use_torch else 'PCA lineal (NumPy)'}")
    if use_torch:
        encode, w, model = train_torch(norm(Xtr), args.epochs, args.bits)
        if args.save_torch:
            torch.save(model.state_dict(), args.save_torch)
    else:
        encode, w = train_pca(norm(Xtr))
    w.mean, w.std = mean, std

    # ---- evaluación a través del enlace cuantizado ----
    z = encode(norm(Xte))
    zq = link_quantize(z, args.bits)
    rec_float = mcu_decode(z, w)
    rec_q = mcu_decode(zq, w)

    normal = ~yte
    rmse_f = float(np.sqrt(np.mean((rec_float[normal] - Xte[normal]) ** 2)))
    rmse_q = float(np.sqrt(np.mean((rec_q[normal] - Xte[normal]) ** 2)))
    resid_last = Xte[:, -1] - rec_q[:, -1]
    resid_sigma = float(np.std(resid_last[normal]))
    z_rms = np.sqrt(np.mean(zq ** 2, axis=1))
    norm_p99 = float(np.percentile(z_rms[normal], 99))
    print(f"RMSE ventana (float z)     : {rmse_f:.4f} °C")
    print(f"RMSE ventana ({args.bits}-bit z)     : {rmse_q:.4f} °C   (degradación por cuantización "
          f"{(rmse_q - rmse_f) * 1000:+.1f} m°C)")
    print(f"σ residuo última muestra   : {resid_sigma:.4f} °C  -> AE_RESID_SIGMA")
    print(f"p99 ||z||/sqrt(L)          : {norm_p99:.4f}      -> AE_LATENT_NORM_P99")

    # Anomaly score idéntico al firmware
    score_model = np.abs(resid_last) / resid_sigma
    score_window = np.sqrt(np.mean((rec_q - Xte) ** 2, axis=1)) / resid_sigma
    score_latent = z_rms / norm_p99
    if yte.any():
        print(f"AUC score firmware (|T-T̂|/σ): {roc_auc(score_model, yte):.3f}")
        print(f"AUC score ventana  (RMSE/σ) : {roc_auc(score_window, yte):.3f}   (requiere historial en gateway)")
        print(f"AUC score latente (fallback): {roc_auc(score_latent, yte):.3f}")
        thr = 3.0   # = AE_ANOMALY_THRESHOLD en gw_config.h
        tp = np.sum((score_model >= thr) & yte); fp = np.sum((score_model >= thr) & ~yte)
        print(f"Umbral AE_ANOMALY_THRESHOLD={thr}: TPR={tp / max(1, yte.sum()):.3f} "
              f"FPR={fp / max(1, (~yte).sum()):.3f}")

    # ---- prueba de extremo a extremo con tramas reales del protocolo ----
    i = int(np.argmax(normal))
    frame = gg.build_lora_frame(0x0001, 7, float(Xte[i, -1]), z[i], args.bits)
    f = gg.parse_lora_frame(frame.hex())
    t_hat = mcu_decode(f.latent[None, :], w)[0, -1]
    print(f"E2E: trama {frame.hex().upper()} -> T={f.temp_c:.4f} T̂={t_hat:.4f} "
          f"score={abs(f.temp_c - t_hat) / resid_sigma:.3f}")

    if args.tflite:
        r = eval_tflite(args.tflite, zq, mean, std)
        if r is not None:
            print(f"TFLite vs réplica MCU: max|Δ| = {np.max(np.abs(r - rec_q)):.5f} °C")

    if args.uart_log:
        recs = [r for r in gg.load_uart_log(args.uart_log) if r.frame is not None and len(r.frame.latent)]
        print(f"\nTramas reales con latente: {len(recs)}")
        for r in recs[:20]:
            fr = r.frame
            if len(fr.latent) != LATENT:
                print(f"  seq={fr.seq}: L={len(fr.latent)} != {LATENT}, se omite")
                continue
            t_hat = mcu_decode(fr.latent[None, :], w)[0, -1]
            print(f"  node=0x{fr.node_id:04X} seq={fr.seq:3d} T={fr.temp_c:+.3f} T̂={t_hat:+.3f} "
                  f"AS={abs(fr.temp_c - t_hat) / resid_sigma:.3f}")

    if args.export_c:
        export_c_header(args.export_c, w, resid_sigma, norm_p99)


if __name__ == "__main__":
    main()
