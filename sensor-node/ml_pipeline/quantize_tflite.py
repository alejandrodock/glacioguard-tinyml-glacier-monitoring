#!/usr/bin/env python3
"""
GlacioGuard-Bolivia :: Cuantización INT8 de los 4 Autoencoders 1D-CNN (24 h)
============================================================================

Cuantiza cada uno de los 4 modelos (slot 0..3: 00h, 06h, 12h, 18h La Paz):
  1) artifacts/ae_slot{s}_int8.tflite   (full-integer TFLite)
  2) artifacts/ae_int8_params.npz + ae_int8_params.json
     Parámetros bit-exactos del motor C (Core/Src/tinyml_autoencoder.c) para
     los 4 modelos, incluyendo umbral p99.5 y vector de prueba por modelo.
"""
from __future__ import annotations

import argparse
import json
import math
import os
from pathlib import Path

import numpy as np

os.environ.setdefault("TF_CPP_MIN_LOG_LEVEL", "2")
import tensorflow as tf  # noqa: E402

HERE = Path(__file__).resolve().parent
ARTIFACTS = HERE / "artifacts"

LAYER_SPECS = [
    ("enc0",   2, 1, 1),
    ("latent", 2, 1, 0),
    ("dec0",   1, 2, 1),
    ("recon",  1, 2, 0),
]
LATENT_LAYER_INDEX = 1
ACT_PERCENTILE = 99.99


def round_half_away(x: np.ndarray) -> np.ndarray:
    return np.sign(x) * np.floor(np.abs(x) + 0.5)


def quantize_multiplier(m: float) -> tuple[int, int]:
    if m <= 0.0:
        return 0, 31
    frac, exp = math.frexp(m)
    mult = int(round(frac * (1 << 31)))
    if mult == (1 << 31):
        mult //= 2
        exp += 1
    shift = 31 - exp
    if shift < 1:
        raise ValueError(f"Multiplicador demasiado grande (M={m:.3e})")
    if shift > 62:
        return 0, 62
    return mult, shift


def calc_scale(values: np.ndarray, pct: float = ACT_PERCENTILE) -> float:
    a = float(np.percentile(np.abs(values), pct))
    return max(a, 1e-6) / 127.0


def conv1d_s8(x: np.ndarray, layer: dict) -> np.ndarray:
    w = layer["w"].astype(np.int64)
    b = layer["bias"].astype(np.int64)
    mult = layer["mult"].astype(np.int64)
    shift = layer["shift"].astype(np.int64)
    up, s = layer["upsample"], layer["stride"]
    out_ch, k, _ = w.shape

    if up > 1:
        x = np.repeat(x, up, axis=1)
    l_up = x.shape[1]
    l_out = (l_up + s - 1) // s
    pad_l = max((l_out - 1) * s + k - l_up, 0) // 2

    acc = np.broadcast_to(b, (x.shape[0], l_out, out_ch)).copy()
    x = x.astype(np.int64)
    for t in range(l_out):
        for kk in range(k):
            pos = t * s + kk - pad_l
            if 0 <= pos < l_up:
                acc[:, t, :] += x[:, pos, :] @ w[:, kk, :].T

    p = acc * mult
    p = (p + (np.int64(1) << (shift - 1))) >> shift
    y = np.clip(p, -128, 127)
    if layer["relu"]:
        y = np.maximum(y, 0)
    return y


def quantize_input(x_norm: np.ndarray, io_scale: float) -> np.ndarray:
    xf = x_norm.astype(np.float32) * np.float32(1.0 / io_scale)
    return np.clip(round_half_away(xf), -128, 127).astype(np.int64)


def int8_forward(x_norm: np.ndarray, layers: list[dict], io_scale: float):
    x_q = quantize_input(x_norm, io_scale)
    h = x_q
    latent = None
    for i, layer in enumerate(layers):
        h = conv1d_s8(h, layer)
        if i == LATENT_LAYER_INDEX:
            latent = h.copy()
    return x_q, h, latent


def int8_rmse_c(x_q, y_q, io_scale: float, std: float) -> np.ndarray:
    d = (x_q - y_q).astype(np.float64)
    return np.sqrt(np.mean(d ** 2, axis=(1, 2))) * io_scale * std


def export_tflite(model: tf.keras.Model, calib: np.ndarray, out: Path, tag: str) -> bytes:
    def rep_ds():
        for i in range(min(400, len(calib))):
            yield [calib[i:i + 1].astype(np.float32)]

    def configure(conv):
        conv.optimizations = [tf.lite.Optimize.DEFAULT]
        conv.representative_dataset = rep_ds
        conv.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
        conv.inference_input_type = tf.int8
        conv.inference_output_type = tf.int8
        return conv

    try:
        conv = configure(tf.lite.TFLiteConverter.from_keras_model(model))
        blob = conv.convert()
    except Exception:
        sm = ARTIFACTS / f"ae_savedmodel_{tag}"
        model.export(str(sm))
        conv = configure(tf.lite.TFLiteConverter.from_saved_model(str(sm)))
        blob = conv.convert()

    out.write_bytes(blob)
    return blob


def quantize_one_model(m_meta: dict, threshold_pct: float, skip_tflite: bool):
    s = int(m_meta["slot"])
    std = float(m_meta["norm_std_c"])
    model = tf.keras.models.load_model(ARTIFACTS / f"ae_slot{s}_fp32.keras")
    calib = np.load(ARTIFACTS / f"calib_windows_slot{s}.npy")
    val = np.load(ARTIFACTS / f"val_windows_slot{s}.npy")

    tflite_bytes = 0
    if not skip_tflite:
        blob = export_tflite(model, calib, ARTIFACTS / f"ae_slot{s}_int8.tflite", f"slot{s}")
        tflite_bytes = len(blob)
        if s == 0:
            (ARTIFACTS / "ae_int8.tflite").write_bytes(blob)

    names = [n for n, *_ in LAYER_SPECS]
    probe = tf.keras.Model(model.input, [model.get_layer(n).output for n in names])
    acts = [np.asarray(a) for a in probe.predict(calib, verbose=0)]

    io_scale = max(calc_scale(calib), calc_scale(acts[-1]))
    act_scales = [calc_scale(a) for a in acts[:-1]] + [io_scale]

    layers: list[dict] = []
    s_in = io_scale
    max_act = calib.shape[1] * calib.shape[2]
    for (name, stride, up, relu), s_out in zip(LAYER_SPECS, act_scales):
        kernel, bias = model.get_layer(name).get_weights()
        k, cin, cout = kernel.shape
        w_oki = np.transpose(kernel, (2, 0, 1))
        s_w = np.maximum(np.abs(w_oki).reshape(cout, -1).max(axis=1), 1e-8) / 127.0
        w_q = np.clip(round_half_away(w_oki / s_w[:, None, None]), -127, 127).astype(np.int8)
        b_q = round_half_away(bias / (s_in * s_w)).astype(np.int64)
        b_q = np.clip(b_q, -(2 ** 31), 2 ** 31 - 1).astype(np.int32)
        mults, shifts = zip(*(quantize_multiplier(float(s_in * sw / s_out)) for sw in s_w))
        layers.append(dict(
            name=name, stride=stride, upsample=up, relu=relu,
            kernel=k, in_ch=cin, out_ch=cout,
            w=w_q, bias=b_q,
            mult=np.array(mults, dtype=np.int32),
            shift=np.array(shifts, dtype=np.int8),
            s_in=s_in, s_out=s_out, in_len=0,
        ))
        s_in = s_out

    l_cur = calib.shape[1]
    for layer in layers:
        layer["in_len"] = l_cur
        l_up = l_cur * layer["upsample"]
        l_cur = (l_up + layer["stride"] - 1) // layer["stride"]
        max_act = max(max_act, l_cur * layer["out_ch"])

    x_q, y_q, latent_q = int8_forward(val, layers, io_scale)
    rmse_int8 = int8_rmse_c(x_q, y_q, io_scale, std)
    y_f = model.predict(val, verbose=0)
    rmse_f = np.sqrt(np.mean((y_f - val) ** 2, axis=(1, 2))) * std
    thr = float(np.percentile(rmse_int8, threshold_pct))

    print(f"[int8 slot {s} - {m_meta['name']:13s}] "
          f"RMSE med: fp32={np.median(rmse_f):.4f} °C, int8(C)={np.median(rmse_int8):.4f} °C | "
          f"umbral p{threshold_pct}={thr:.4f} °C | tflite={tflite_bytes} B")

    test_vec = dict(
        x_norm=val[0, :, 0].tolist(),
        x_q=x_q[0, :, 0].tolist(),
        y_q=y_q[0, :, 0].tolist(),
        latent_q=latent_q[0].reshape(-1).tolist(),
        rmse_c=float(rmse_int8[0]),
    )

    model_json = dict(
        slot=s,
        name=m_meta["name"],
        hour_bot=int(m_meta["hour_bot"]),
        norm_mean_c=float(m_meta["norm_mean_c"]),
        norm_std_c=std,
        io_scale=float(io_scale),
        median_rmse_c_int8=float(np.median(rmse_int8)),
        anomaly_rmse_c=thr,
        max_act=int(max_act),
        layers=[
            dict(
                name=l["name"], in_len=int(l["in_len"]), in_ch=int(l["in_ch"]),
                out_ch=int(l["out_ch"]), kernel=int(l["kernel"]),
                stride=int(l["stride"]), upsample=int(l["upsample"]),
                relu=int(l["relu"]), s_in=float(l["s_in"]), s_out=float(l["s_out"]),
            )
            for l in layers
        ],
        test_vector=test_vec,
    )
    return layers, model_json, int(latent_q.shape[1] * latent_q.shape[2]), int(max_act)


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--skip-tflite", action="store_true")
    args = ap.parse_args()

    meta = json.loads((ARTIFACTS / "meta.json").read_text(encoding="utf-8"))
    threshold_pct = float(meta["threshold_pct"])

    npz: dict[str, np.ndarray] = {}
    models_out: list[dict] = []
    global_max_act = 0
    latent_size = 16

    for m_meta in meta["models"]:
        s = int(m_meta["slot"])
        layers, m_json, lat_sz, m_act = quantize_one_model(m_meta, threshold_pct, args.skip_tflite)
        latent_size = lat_sz
        global_max_act = max(global_max_act, m_act)
        models_out.append(m_json)
        for i, l in enumerate(layers):
            npz[f"m{s}_l{i}_w"] = l["w"]
            npz[f"m{s}_l{i}_b"] = l["bias"]
            npz[f"m{s}_l{i}_mult"] = l["mult"]
            npz[f"m{s}_l{i}_shift"] = l["shift"]
            # Alias slot 0 sin prefijo por compatibilidad
            if s == 0:
                npz[f"l{i}_w"] = l["w"]
                npz[f"l{i}_b"] = l["bias"]
                npz[f"l{i}_mult"] = l["mult"]
                npz[f"l{i}_shift"] = l["shift"]

    np.savez(ARTIFACTS / "ae_int8_params.npz", **npz)

    m0 = models_out[0]
    params = dict(
        window=int(meta["window"]),
        num_models=len(models_out),
        sample_period_hours=int(meta.get("sample_period_hours", 6)),
        latent_layer=LATENT_LAYER_INDEX,
        latent_size=latent_size,
        max_act=global_max_act,
        # Compatibilidad slot 0 en raíz
        norm_mean_c=m0["norm_mean_c"],
        norm_std_c=m0["norm_std_c"],
        io_scale=m0["io_scale"],
        anomaly_rmse_c=m0["anomaly_rmse_c"],
        layers=m0["layers"],
        test_vector=m0["test_vector"],
        models=models_out,
    )
    (ARTIFACTS / "ae_int8_params.json").write_text(
        json.dumps(params, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    print(f"[ok] 4 modelos cuantizados guardados en {ARTIFACTS / 'ae_int8_params.npz'}")


if __name__ == "__main__":
    main()
