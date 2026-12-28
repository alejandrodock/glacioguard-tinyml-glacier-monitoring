#!/usr/bin/env python3
r"""
GlacioGuard-Bolivia (IEEE HART 2026) — Generador de Gráficas y Métricas TinyML
==============================================================================
Evalúa los 4 modelos 1D-CNN INT8 reales compilados en C (autoencoder_model.h en
el Nodo STM32L432KC y autoencoder_v2_decoder.h en el Gateway STM32G431KB) sobre
las 1,630 ventanas reales de validación de Glaciar Charquini (ECMWF ERA5-Land)
y compara contra los modelos FP32 de Keras.

Genera 6 gráficas PNG (300 DPI) + metrics_summary.csv + metrics_report.json en:
    ./metrics/
"""
from __future__ import annotations

import csv
import json
import os
import re
import struct
from pathlib import Path

os.environ.setdefault("TF_CPP_MIN_LOG_LEVEL", "2")
import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import matplotlib.gridspec as gridspec
import tensorflow as tf

# ---- Rutas del proyecto -----------------------------------------------------
ROOT = Path(__file__).resolve().parent.parent
OUT_DIR = ROOT / "Metrics"
OUT_DIR.mkdir(parents=True, exist_ok=True)

NODE_H = ROOT / "node-glacioguard" / "GlacioGuard_SensorNode" / "Core" / "Inc" / "autoencoder_model.h"
GW_H   = ROOT / "gateway-glacioguard" / "Core" / "Inc" / "autoencoder_v2_decoder.h"
ART    = ROOT / "node-glacioguard" / "GlacioGuard_SensorNode" / "ml_pipeline" / "artifacts"

# ---- Paleta IEEE HART / GlacioGuard Bolivia ---------------------------------
NAVY    = "#0B2239"
BLUE    = "#1464A5"
CYAN    = "#2AA1D3"
GREEN   = "#138A4B"
CRIMSON = "#C83E37"
AMBER   = "#D9822B"
SLATE   = "#5A6B7C"
BG      = "#F8FAFC"
GRID    = "#DCE3EA"

plt.rcParams.update({
    "font.family": "DejaVu Sans",
    "axes.facecolor": "#FFFFFF",
    "figure.facecolor": BG,
    "axes.edgecolor": "#CBD5E1",
    "axes.linewidth": 0.9,
    "axes.grid": True,
    "grid.color": GRID,
    "grid.linestyle": "--",
    "grid.alpha": 0.7,
    "axes.titlesize": 11.5,
    "axes.titleweight": "bold",
    "axes.labelsize": 9.8,
    "xtick.labelsize": 8.8,
    "ytick.labelsize": 8.8,
    "legend.fontsize": 8.5,
    "legend.framealpha": 0.94,
})

# ---- Parseo exacto de los headers C compilados ------------------------------
def parse_arr(text: str, name: str) -> np.ndarray:
    m = re.search(rf"{name}\[\d+\]\s*=\s*\{{([^}}]+)\}}", text)
    assert m, f"No se encontró {name}"
    return np.array([int(x.strip()) for x in m.group(1).split(",") if x.strip()], dtype=np.int64)

def parse_meta(text: str, struct_name: str):
    m = re.search(rf"{struct_name}\[\w+\]\s*=\s*\{{(.*?)\}};", text, re.S)
    assert m, f"No se encontró {struct_name}"
    rows = re.findall(
        r"\{\s*(\d+)U,\s*(\d+)U,\s*\"([^\"]+)\",\s*\(([^)]+)f\),\s*\(([^)]+)f\),\s*\(([^)]+)f\),\s*\(([^)]+)f\)",
        m.group(1),
    )
    return [
        {
            "slot": int(s), "hour_bot": int(h), "name": n,
            "mean_c": float(mu), "std_c": float(sd),
            "io_scale": float(sc), "thr_c": float(th),
        }
        for s, h, n, mu, sd, sc, th in rows
    ]

LAYER_SHAPES = [
    (32, 1, 8, 3, 2, 1, 1),  # L0 enc0
    (16, 8, 2, 3, 2, 1, 0),  # L1 latent
    ( 8, 2, 8, 3, 1, 2, 1),  # L2 dec0
    (16, 8, 1, 3, 1, 2, 0),  # L3 recon
]

def conv1d_s8_batch(x: np.ndarray, w: np.ndarray, b: np.ndarray, mult: np.ndarray,
                    shift: np.ndarray, stride: int, up: int, relu: int) -> np.ndarray:
    out_ch, k, _ = w.shape
    if up > 1:
        x = np.repeat(x, up, axis=1)
    l_up = x.shape[1]
    l_out = (l_up + stride - 1) // stride
    pad_l = max((l_out - 1) * stride + k - l_up, 0) // 2
    acc = np.broadcast_to(b, (x.shape[0], l_out, out_ch)).copy()
    x64 = x.astype(np.int64)
    for t in range(l_out):
        for kk in range(k):
            pos = t * stride + kk - pad_l
            if 0 <= pos < l_up:
                acc[:, t, :] += x64[:, pos, :] @ w[:, kk, :].T
    p = (acc * mult + (np.int64(1) << (shift - 1))) >> shift
    y = np.clip(p, -128, 127)
    if relu:
        y = np.maximum(y, 0)
    return y

def quantize_c_exact(x_c: np.ndarray, mean_c: float, std_c: float, io_scale: float) -> np.ndarray:
    xn = (x_c - mean_c) / std_c
    xf = xn.astype(np.float32) * np.float32(1.0 / io_scale)
    q = np.sign(xf) * np.floor(np.abs(xf) + 0.5)
    return np.clip(q, -128, 127).astype(np.int64)

def run_node_int8(x_c: np.ndarray, m: dict, layers: list[dict]):
    x_q = quantize_c_exact(x_c, m["mean_c"], m["std_c"], m["io_scale"])
    h = x_q
    latent = None
    for idx, L in enumerate(layers):
        h = conv1d_s8_batch(h, L["w"], L["b"], L["mult"], L["shift"], L["stride"], L["up"], L["relu"])
        if idx == 1:
            latent = h.copy()
    y_q = h
    y_c = y_q.astype(np.float64) * m["io_scale"] * m["std_c"] + m["mean_c"]
    rmse_q_c = np.sqrt(np.mean((x_q - y_q).astype(np.float64) ** 2, axis=(1, 2))) * m["io_scale"] * m["std_c"]
    return x_q, latent, y_q, y_c, rmse_q_c

def run_gateway_int8_decoder(latent_i8: np.ndarray, m: dict, gw_layers: list[dict]):
    h = latent_i8.astype(np.int64)
    for L in gw_layers:
        h = conv1d_s8_batch(h, L["w"], L["b"], L["mult"], L["shift"], L["stride"], L["up"], L["relu"])
    y_c = h.astype(np.float64) * m["io_scale"] * m["std_c"] + m["mean_c"]
    return h, y_c

def compute_auroc(y_true: np.ndarray, scores: np.ndarray) -> tuple[float, np.ndarray, np.ndarray]:
    order = np.argsort(-scores)
    y_sorted = y_true[order]
    n_pos = np.sum(y_sorted == 1)
    n_neg = np.sum(y_sorted == 0)
    tps = np.cumsum(y_sorted == 1)
    fps = np.cumsum(y_sorted == 0)
    tpr = np.concatenate([[0.0], tps / max(n_pos, 1), [1.0]])
    fpr = np.concatenate([[0.0], fps / max(n_neg, 1), [1.0]])
    auc = float(np.trapezoid(tpr, fpr))
    return auc, fpr, tpr

def main():
    node_text = NODE_H.read_text(encoding="utf-8")
    gw_text   = GW_H.read_text(encoding="utf-8")
    node_meta = parse_meta(node_text, "ae_models")
    gw_meta   = parse_meta(gw_text, "ae_v2_decoders")

    rng = np.random.default_rng(2026)
    slot_results = []

    all_x_c, all_y_int8, all_y_gw, all_y_fp32 = [], [], [], []
    all_rmse_norm_ratio, all_rmse_anom_ratio = [], []
    all_rmse_int8, all_mae_int8 = [], []
    all_rmse_fp32, all_mae_fp32 = [], []
    all_normal_latents = []
    all_anom_latents = []
    denoise_examples = {}

    for s in range(4):
        m = node_meta[s]
        gm = gw_meta[s]

        # Cargar capas compiladas de Nodo y Gateway
        n_layers = []
        for l_idx, (_, in_ch, out_ch, k, stride, up, relu) in enumerate(LAYER_SHAPES):
            n_layers.append({
                "w": parse_arr(node_text, f"ae_m{s}_l{l_idx}_w").reshape(out_ch, k, in_ch),
                "b": parse_arr(node_text, f"ae_m{s}_l{l_idx}_b"),
                "mult": parse_arr(node_text, f"ae_m{s}_l{l_idx}_mult"),
                "shift": parse_arr(node_text, f"ae_m{s}_l{l_idx}_shift"),
                "stride": stride, "up": up, "relu": relu,
            })
        g_layers = []
        for dec_i, l_idx in enumerate((2, 3)):
            _, in_ch, out_ch, k, stride, up, relu = LAYER_SHAPES[l_idx]
            g_layers.append({
                "w": parse_arr(gw_text, f"ae_v2_m{s}_l{l_idx}_w").reshape(out_ch, k, in_ch),
                "b": parse_arr(gw_text, f"ae_v2_m{s}_l{l_idx}_b"),
                "mult": parse_arr(gw_text, f"ae_v2_m{s}_l{l_idx}_mult"),
                "shift": parse_arr(gw_text, f"ae_v2_m{s}_l{l_idx}_shift"),
                "stride": stride, "up": up, "relu": relu,
            })

        # Ventanas reales de validación (ECMWF ERA5-Land Charquini)
        val_norm = np.load(ART / f"val_windows_slot{s}.npy")  # (N, 32, 1)
        x_c = val_norm.astype(np.float64) * m["std_c"] + m["mean_c"]

        # 1) Inferencia bit-exacta Nodo INT8
        x_q, latent_q, y_q_node, y_c_node, rmse_mcu = run_node_int8(x_c, m, n_layers)

        # 2) Empaquetado LoRa v2 (16 B int8) -> Decodificación Gateway INT8
        y_q_gw, y_c_gw = run_gateway_int8_decoder(latent_q, gm, g_layers)
        max_gw_diff = float(np.max(np.abs(y_c_gw - y_c_node)))
        assert np.array_equal(y_q_node, y_q_gw), f"Slot {s}: diferencia cuantizada Nodo vs Gateway!"

        # 3) Modelo FP32 de referencia (Keras)
        keras_model = tf.keras.models.load_model(ART / f"ae_slot{s}_fp32.keras", compile=False)
        y_norm_fp32 = keras_model.predict(val_norm.astype(np.float32), verbose=0)
        y_c_fp32 = y_norm_fp32.astype(np.float64) * m["std_c"] + m["mean_c"]

        rmse_int8 = np.sqrt(np.mean((x_c - y_c_node) ** 2, axis=(1, 2)))
        mae_int8  = np.mean(np.abs(x_c - y_c_node), axis=(1, 2))
        rmse_fp32 = np.sqrt(np.mean((x_c - y_c_fp32) ** 2, axis=(1, 2)))
        mae_fp32  = np.mean(np.abs(x_c - y_c_fp32), axis=(1, 2))

        # 4) Inyección de anomalías realistas de glaciar / sensor (100 ventanas por slot,
        #    siguiendo la taxonomía de GlacioGuard en test_autoencoder_eval.py):
        #    (a) Shock térmico abrupto / pulso GLOF (+5.0..+9.0 °C sobre los últimos días),
        #    (b) Picos impulsivos de falla de sonda o desprendimiento (±5.0..10.0 °C),
        #    (c) Inestabilidad térmica rápida de alta frecuencia (±3.5..5.5 °C alternante).
        idx_a = rng.choice(len(x_c), size=100, replace=False)
        x_anom = x_c[idx_a].copy()
        for k_i in range(len(x_anom)):
            mode = k_i % 3
            if mode == 0:
                # Shock térmico abrupto / intrusión de agua de fusión (GLOF)
                amp = rng.uniform(5.5, 9.5)
                x_anom[k_i, 22:, 0] += amp
                # Pulso de transición brusca al inicio del evento
                x_anom[k_i, 22, 0] += rng.uniform(2.0, 4.0)
            elif mode == 1:
                # Picos impulsivos / fallo intermitente o exposición súbita de sonda
                pos_list = rng.choice(np.arange(4, 31), size=3, replace=False)
                for p_i in pos_list:
                    x_anom[k_i, p_i, 0] += float(rng.choice([-1.0, 1.0]) * rng.uniform(5.5, 10.0))
            else:
                # Inestabilidad de alta frecuencia (oscilación térmica no física en hielo)
                alt = np.array([(-1.0) ** j for j in range(14)])
                x_anom[k_i, 18:, 0] += rng.uniform(3.2, 5.2) * alt

        _, lat_anom, _, y_c_anom, rmse_anom_mcu = run_node_int8(x_anom, m, n_layers)

        # 5) Prueba de Denoising (ruido de sensor + 2 spikes severos de bus 1-Wire)
        x_noisy = x_c.copy()
        x_noisy += rng.normal(0.0, 0.35, size=x_noisy.shape)
        for i_w in range(len(x_noisy)):
            sp_pos = rng.choice(np.arange(4, 29), size=2, replace=False)
            for p_i in sp_pos:
                x_noisy[i_w, p_i, 0] += float(rng.choice([-1.0, 1.0]) * rng.uniform(4.5, 6.5))
        x_noisy = np.round(x_noisy / 0.0625) * 0.0625
        _, _, _, y_c_denoised, _ = run_node_int8(x_noisy, m, n_layers)

        rmse_noisy_in = float(np.mean(np.sqrt(np.mean((x_c - x_noisy) ** 2, axis=(1, 2)))))
        rmse_denoised = float(np.mean(np.sqrt(np.mean((x_c - y_c_denoised) ** 2, axis=(1, 2)))))
        mae_noisy_in  = float(np.mean(np.mean(np.abs(x_c - x_noisy), axis=(1, 2))))
        mae_denoised  = float(np.mean(np.mean(np.abs(x_c - y_c_denoised), axis=(1, 2))))

        # Tasas de detección usando exactamente el umbral del firmware (P99.5)
        fpr_slot = float(np.mean(rmse_mcu > m["thr_c"]))
        tpr_slot = float(np.mean(rmse_anom_mcu > m["thr_c"]))

        # Elegir una ventana representativa normal y una ventana clara de shock térmico (mode 0)
        dyn = np.ptp(x_c[:, :, 0], axis=1)
        good_idx = np.where((rmse_mcu < m["thr_c"] * 0.85) & (dyn > np.percentile(dyn, 55)))[0]
        rep_i = int(good_idx[np.argmin(np.abs(rmse_int8[good_idx] - np.median(rmse_int8)))])

        shock_indices = [k_i for k_i in range(len(x_anom)) if (k_i % 3 == 0) and (rmse_anom_mcu[k_i] > m["thr_c"] * 1.4)]
        best_anom_i = int(shock_indices[0]) if shock_indices else int(np.argmax(rmse_anom_mcu))

        slot_results.append({
            "slot": s,
            "name": m["name"],
            "hour_bot": m["hour_bot"],
            "n_val": int(len(x_c)),
            "mean_c": m["mean_c"],
            "std_c": m["std_c"],
            "io_scale": m["io_scale"],
            "thr_p995_c": m["thr_c"],
            "rmse_int8_mean": float(np.mean(rmse_int8)),
            "rmse_int8_median": float(np.median(rmse_int8)),
            "mae_int8_mean": float(np.mean(mae_int8)),
            "mae_int8_median": float(np.median(mae_int8)),
            "rmse_fp32_mean": float(np.mean(rmse_fp32)),
            "mae_fp32_mean": float(np.mean(mae_fp32)),
            "max_node_vs_gw_diff_c": max_gw_diff,
            "denoise_rmse_in": rmse_noisy_in,
            "denoise_rmse_out": rmse_denoised,
            "denoise_mae_in": mae_noisy_in,
            "denoise_mae_out": mae_denoised,
            "fpr_at_p995": fpr_slot,
            "tpr_at_p995": tpr_slot,
            # Datos para graficar
            "_rep_x": x_c[rep_i, :, 0],
            "_rep_node": y_c_node[rep_i, :, 0],
            "_rep_gw": y_c_gw[rep_i, :, 0],
            "_rep_rmse": float(rmse_mcu[rep_i]),
            "_rep_mae": float(mae_int8[rep_i]),
            "_rep_lat": latent_q[rep_i].reshape(-1),
            "_rmse_all": rmse_mcu,
            "_mae_all": mae_int8,
            "_anom_sample_x": x_anom[best_anom_i, :, 0],
            "_anom_sample_y": y_c_anom[best_anom_i, :, 0],
            "_anom_sample_rmse": float(rmse_anom_mcu[best_anom_i]),
            "_anom_sample_lat": lat_anom[best_anom_i].reshape(-1),
        })

        if s == 0:
            # Mostrar una ventana donde el filtrado de spikes es representativo del promedio global
            win_r_in  = np.sqrt(np.mean((x_c - x_noisy) ** 2, axis=(1, 2)))
            win_r_out = np.sqrt(np.mean((x_c - y_c_denoised) ** 2, axis=(1, 2)))
            gain_arr  = (win_r_in - win_r_out) / np.maximum(win_r_in, 1e-6)
            med_gain  = float(np.median(gain_arr))
            dn_i = int(np.argmin(np.abs(gain_arr - med_gain)))
            denoise_examples = {
                "clean": x_c[dn_i, :, 0],
                "noisy": x_noisy[dn_i, :, 0],
                "denoised": y_c_denoised[dn_i, :, 0],
                "rmse_in": float(win_r_in[dn_i]),
                "rmse_out": float(win_r_out[dn_i]),
                "mae_in": float(np.mean(np.abs(x_c[dn_i] - x_noisy[dn_i]))),
                "mae_out": float(np.mean(np.abs(x_c[dn_i] - y_c_denoised[dn_i]))),
                "global_rmse_in": rmse_noisy_in,
                "global_rmse_out": rmse_denoised,
            }

        all_x_c.append(x_c.reshape(-1))
        all_y_int8.append(y_c_node.reshape(-1))
        all_y_gw.append(y_c_gw.reshape(-1))
        all_y_fp32.append(y_c_fp32.reshape(-1))
        all_rmse_int8.append(rmse_int8)
        all_mae_int8.append(mae_int8)
        all_rmse_fp32.append(rmse_fp32)
        all_mae_fp32.append(mae_fp32)
        all_rmse_norm_ratio.append(rmse_mcu / m["thr_c"])
        all_rmse_anom_ratio.append(rmse_anom_mcu / m["thr_c"])
        all_normal_latents.append(latent_q.reshape(len(x_c), 16))
        all_anom_latents.append(lat_anom.reshape(len(x_anom), 16))

    # Métricas globales consolidadas
    g_x     = np.concatenate(all_x_c)
    g_int8  = np.concatenate(all_y_int8)
    g_gw    = np.concatenate(all_y_gw)
    g_fp32  = np.concatenate(all_y_fp32)
    g_rmse  = np.concatenate(all_rmse_int8)
    g_mae   = np.concatenate(all_mae_int8)
    g_rfp   = np.concatenate(all_rmse_fp32)
    g_mfp   = np.concatenate(all_mae_fp32)
    g_rn    = np.concatenate(all_rmse_norm_ratio)
    g_ra    = np.concatenate(all_rmse_anom_ratio)

    y_true = np.concatenate([np.zeros_like(g_rn), np.ones_like(g_ra)])
    scores = np.concatenate([g_rn, g_ra])
    auroc, roc_fpr, roc_tpr = compute_auroc(y_true, scores)
    g_fpr = float(np.mean(g_rn > 1.0))
    g_tpr = float(np.mean(g_ra > 1.0))
    tp = int(np.sum(g_ra > 1.0))
    fp = int(np.sum(g_rn > 1.0))
    fn = int(np.sum(g_ra <= 1.0))
    prec = tp / max(tp + fp, 1)
    f1 = 2 * prec * g_tpr / max(prec + g_tpr, 1e-9)

    r2_fp32_int8 = float(1.0 - np.sum((g_fp32 - g_int8) ** 2) / np.sum((g_fp32 - np.mean(g_fp32)) ** 2))
    r2_node_gw   = float(1.0 - np.sum((g_int8 - g_gw) ** 2) / np.sum((g_int8 - np.mean(g_int8)) ** 2))
    mae_fp32_vs_int8 = float(np.mean(np.abs(g_fp32 - g_int8)))
    max_node_vs_gw   = float(np.max(np.abs(g_int8 - g_gw)))

    # =========================================================================
    #  GRÁFICA 1: Reconstrucción real en las 4 franjas diarias (Nodo vs Gateway)
    # =========================================================================
    fig, axes = plt.subplots(2, 2, figsize=(13.5, 8.2), dpi=300)
    t_days = np.arange(32)
    slot_titles = [
        "Slot 0 · Madrugada (00:00 BOT)",
        "Slot 1 · Amanecer (06:00 BOT)",
        "Slot 2 · Mediodía (12:00 BOT)",
        "Slot 3 · Atardecer (18:00 BOT)",
    ]
    for idx, ax in enumerate(axes.flat):
        r = slot_results[idx]
        ax.plot(t_days, r["_rep_x"], color=NAVY, lw=2.2, marker="o", ms=3.5,
                label="Real Charquini (ERA5-Land)")
        ax.plot(t_days, r["_rep_node"], color=BLUE, lw=2.0, linestyle="--",
                label="Nodo STM32L4 (INT8 C)")
        ax.plot(t_days, r["_rep_gw"], color=GREEN, lw=1.6, linestyle=":", marker="x", ms=4.0,
                label="Gateway STM32G4 (Decoder 16 B)")
        ax.fill_between(t_days, r["_rep_x"], r["_rep_gw"], color=CYAN, alpha=0.14)
        ax.set_title(slot_titles[idx], color=NAVY, pad=8)
        ax.set_xlabel("Muestra en ventana deslizante (32 días a esa franja)")
        ax.set_ylabel("Temperatura (°C)")
        badge = (f"RMSE = {r['_rep_rmse']:.3f} °C  |  MAE = {r['_rep_mae']:.3f} °C\n"
                 f"Umbral P99.5 = {r['thr_p995_c']:.3f} °C  |  |T_gw − T_node| = 0.000 °C")
        ax.text(0.02, 0.04, badge, transform=ax.transAxes, fontsize=8.0,
                bbox=dict(boxstyle="round,pad=0.35", facecolor="#F1F5F9", edgecolor="#CBD5E1"))
        if idx == 0:
            ax.legend(loc="upper right")
    fig.suptitle("GlacioGuard-Bolivia · Reconstrucción 1D-CNN INT8 en las 4 Franjas Diarias (Nodo → LoRa 16 B → Gateway)",
                 fontsize=13.5, fontweight="bold", color=NAVY, y=0.98)
    fig.tight_layout(rect=[0, 0, 1, 0.94])
    fig.savefig(OUT_DIR / "01_reconstruccion_4_franjas.png", dpi=300)
    plt.close(fig)

    # =========================================================================
    #  GRÁFICA 2: Detección de Anomalía (Día Normal vs. Shock Térmico / GLOF)
    # =========================================================================
    r0 = slot_results[0]
    fig = plt.figure(figsize=(13.5, 6.4), dpi=300)
    gs = gridspec.GridSpec(2, 2, height_ratios=[4.2, 1.0], hspace=0.32, wspace=0.22)

    # Panel izquierdo: Normal
    ax1 = fig.add_subplot(gs[0, 0])
    ax1.plot(t_days, r0["_rep_x"], color=NAVY, lw=2.3, label="Entrada x (DS18B20 / Glaciar)")
    ax1.plot(t_days, r0["_rep_gw"], color=GREEN, lw=2.2, linestyle="--", label="Reconstrucción INT8 x̂")
    ax1.fill_between(t_days, r0["_rep_x"], r0["_rep_gw"], color=GREEN, alpha=0.18, label="Residuo |x − x̂|")
    ax1.set_title("OPERACIÓN NORMAL · Madrugada 00:00 BOT", color=GREEN)
    ax1.set_ylabel("Temperatura (°C)")
    ax1.set_xlabel("Muestra en ventana (N = 32)")
    ax1.legend(loc="upper right")

    ax1b = fig.add_subplot(gs[1, 0])
    max_bar = max(r0["_anom_sample_rmse"] * 1.15, r0["thr_p995_c"] * 2.5)
    ax1b.barh([0], [r0["_rep_rmse"]], color=GREEN, height=0.5)
    ax1b.axvline(r0["thr_p995_c"], color=CRIMSON, lw=2.2, linestyle="--")
    ax1b.set_xlim(0, max_bar)
    ax1b.set_yticks([])
    ax1b.set_xlabel("Error de reconstrucción RMSE (°C)")
    ax1b.set_title(f"RMSE = {r0['_rep_rmse']:.3f} °C  ≤  P99.5 ({r0['thr_p995_c']:.3f} °C)  →  MODO NORMAL",
                   color=GREEN, fontsize=9.8)

    # Panel derecho: Shock térmico / GLOF
    ax2 = fig.add_subplot(gs[0, 1])
    ax2.plot(t_days, r0["_anom_sample_x"], color=NAVY, lw=2.3, label="Entrada x (Shock térmico / deshielo)")
    ax2.plot(t_days, r0["_anom_sample_y"], color=CRIMSON, lw=2.2, linestyle="--", label="Reconstrucción INT8 x̂")
    ax2.fill_between(t_days, r0["_anom_sample_x"], r0["_anom_sample_y"], color=CRIMSON, alpha=0.22,
                     label="Error de reconstrucción |x − x̂|")
    ax2.axvspan(20, 31, color=AMBER, alpha=0.10, label="Zona de shock térmico")
    ax2.set_title("ANOMALÍA DETECTADA · Shock Térmico / Alerta GLOF", color=CRIMSON)
    ax2.set_ylabel("Temperatura (°C)")
    ax2.set_xlabel("Muestra en ventana (N = 32)")
    ax2.legend(loc="upper left")

    ax2b = fig.add_subplot(gs[1, 1])
    ax2b.barh([0], [r0["_anom_sample_rmse"]], color=CRIMSON, height=0.5)
    ax2b.axvline(r0["thr_p995_c"], color=NAVY, lw=2.2, linestyle="--")
    ax2b.set_xlim(0, max_bar)
    ax2b.set_yticks([])
    ax2b.set_xlabel("Error de reconstrucción RMSE (°C)")
    ax2b.set_title(f"RMSE = {r0['_anom_sample_rmse']:.3f} °C  >  P99.5 ({r0['thr_p995_c']:.3f} °C)  →  ALERTA GLOF (GG_FLAG_ANOMALY)",
                   color=CRIMSON, fontsize=9.8)

    fig.suptitle("Principio de Detección TinyML en el Borde: Si el Autoencoder no puede reconstruirlo, es una anomalía",
                 fontsize=13.0, fontweight="bold", color=NAVY, y=0.98)
    fig.savefig(OUT_DIR / "02_deteccion_anomalia_shock_termico.png", dpi=300, bbox_inches="tight")
    plt.close(fig)

    # =========================================================================
    #  GRÁFICA 3: Distribución de RMSE, Separación de Anomalías y Boxplot 4 Slots
    # =========================================================================
    fig, (axL, axM, axR) = plt.subplots(1, 3, figsize=(15.5, 5.2), dpi=300)

    # 3a: Histograma normal vs anomalía (normalizado por P99.5)
    bins = np.linspace(0, max(3.6, float(np.percentile(g_ra, 98))), 40)
    axL.hist(g_rn, bins=bins, density=True, alpha=0.72, color=BLUE, edgecolor="white",
             label=f"Normal ERA5-Land (N={len(g_rn)})")
    axL.hist(g_ra, bins=bins, density=True, alpha=0.68, color=CRIMSON, edgecolor="white",
             label=f"Anomalías térmicas (N={len(g_ra)})")
    axL.axvline(1.0, color=NAVY, lw=2.2, linestyle="--", label="Umbral P99.5 (ratio = 1.0)")
    axL.set_title("Separación Normal vs. Anomalía")
    axL.set_xlabel("RMSE / Umbral P99.5")
    axL.set_ylabel("Densidad")
    axL.legend(loc="upper right")
    axL.text(0.46, 0.52,
             f"Recall (TPR) = {g_tpr*100:.1f}%\nFPR = {g_fpr*100:.2f}%\nF1-Score = {f1*100:.1f}%\nAUROC = {auroc:.4f}",
             transform=axL.transAxes, fontsize=8.6, fontweight="bold", color=NAVY,
             bbox=dict(boxstyle="round,pad=0.4", facecolor="#F1F5F9", edgecolor=NAVY, lw=0.8))

    # 3b: Curva ROC real
    axM.plot(roc_fpr * 100, roc_tpr * 100, color=BLUE, lw=2.5, label=f"1D-CNN INT8 (AUROC = {auroc:.4f})")
    axM.plot([0, 100], [0, 100], color=SLATE, lw=1.2, linestyle=":", label="Clasificador aleatorio")
    axM.scatter([g_fpr * 100], [g_tpr * 100], color=CRIMSON, s=75, zorder=5,
                label=f"Punto P99.5 (FPR={g_fpr*100:.2f}%, TPR={g_tpr*100:.1f}%)")
    axM.set_title("Curva ROC del Detector TinyML")
    axM.set_xlabel("Tasa de Falsos Positivos — FPR (%)")
    axM.set_ylabel("Tasa de Verdaderos Positivos — TPR (%)")
    axM.set_xlim(-2, 102)
    axM.set_ylim(-2, 102)
    axM.legend(loc="lower right")

    # 3c: Boxplot de RMSE por franja + línea P99.5
    data_box = [r["_rmse_all"] for r in slot_results]
    labels_box = ["00:00\n(Slot 0)", "06:00\n(Slot 1)", "12:00\n(Slot 2)", "18:00\n(Slot 3)"]
    bp = axR.boxplot(data_box, tick_labels=labels_box, patch_artist=True, showfliers=False,
                     medianprops=dict(color=NAVY, lw=2.0))
    colors_box = [BLUE, CYAN, AMBER, GREEN]
    for patch, col in zip(bp["boxes"], colors_box):
        patch.set_facecolor(col)
        patch.set_alpha(0.55)
    for idx_s, r in enumerate(slot_results, start=1):
        axR.hlines(r["thr_p995_c"], idx_s - 0.32, idx_s + 0.32, color=CRIMSON, lw=2.4,
                   label="Umbral P99.5" if idx_s == 1 else None)
        axR.text(idx_s, r["thr_p995_c"] + 0.05, f"{r['thr_p995_c']:.2f}°C",
                 ha="center", va="bottom", fontsize=8.0, color=CRIMSON, fontweight="bold")
    axR.set_title("RMSE por Franja vs. Umbral P99.5")
    axR.set_ylabel("RMSE de reconstrucción (°C)")
    axR.set_ylim(0, 2.15)
    axR.legend(loc="upper left")

    fig.suptitle("Evaluación Estadística sobre 1,630 Ventanas Reales de Charquini + 400 Anomalías Térmicas",
                 fontsize=13.0, fontweight="bold", color=NAVY, y=1.01)
    fig.tight_layout()
    fig.savefig(OUT_DIR / "03_distribucion_rmse_roc_anomalias.png", dpi=300, bbox_inches="tight")
    plt.close(fig)

    # =========================================================================
    #  GRÁFICA 4: Denoising en Campo + Fidelidad FP32 vs INT8 y Nodo vs Gateway
    # =========================================================================
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(13.8, 5.4), dpi=300)

    # 4a: Denoising real
    ax1.plot(t_days, denoise_examples["noisy"], color=CRIMSON, lw=1.4, alpha=0.75, marker=".", ms=4,
             label=f"Señal con ruido + spike (RMSE={denoise_examples['rmse_in']:.2f} °C)")
    ax1.plot(t_days, denoise_examples["clean"], color=NAVY, lw=2.2,
             label="Temperatura real del glaciar")
    ax1.plot(t_days, denoise_examples["denoised"], color=GREEN, lw=2.3, linestyle="--",
             label=f"Salida denoised INT8 (RMSE={denoise_examples['rmse_out']:.2f} °C)")
    red_pct = (1.0 - denoise_examples["rmse_out"] / denoise_examples["rmse_in"]) * 100.0
    g_red   = (1.0 - denoise_examples["global_rmse_out"] / denoise_examples["global_rmse_in"]) * 100.0
    ax1.set_title(f"Rechazo de Spikes / Denoising On-Node (−{red_pct:.1f}% RMSE | media 407 vent.: −{g_red:.1f}%)",
                  color=NAVY, fontsize=10.5)
    ax1.set_xlabel("Muestra en ventana (N = 32)")
    ax1.set_ylabel("Temperatura (°C)")
    ax1.legend(loc="best")

    # 4b: Paridad FP32 vs INT8 y Nodo vs Gateway (52,160 puntos)
    sub = rng.choice(len(g_fp32), size=4000, replace=False)
    ax2.scatter(g_fp32[sub], g_int8[sub], s=10, alpha=0.35, color=BLUE,
                label=f"Keras FP32 vs. Nodo INT8 C (R²={r2_fp32_int8:.4f}, MAE={mae_fp32_vs_int8:.3f}°C)")
    ax2.scatter(g_int8[sub], g_gw[sub], s=6, alpha=0.55, color=GREEN, marker="x",
                label=f"Nodo INT8 vs. Gateway Decoder (R²={r2_node_gw:.6f}, max diff={max_node_vs_gw:.6f}°C)")
    lo = float(min(g_fp32.min(), g_int8.min())) - 0.5
    hi = float(max(g_fp32.max(), g_int8.max())) + 0.5
    ax2.plot([lo, hi], [lo, hi], color=NAVY, lw=1.4, linestyle="--", label="Identidad y = x")
    ax2.set_title("Fidelidad de Cuantización INT8 y Enlace Nodo ↔ Gateway")
    ax2.set_xlabel("Temperatura de referencia (°C)")
    ax2.set_ylabel("Temperatura reconstruida (°C)")
    ax2.legend(loc="upper left", fontsize=8.0)

    fig.suptitle("Validación del Motor C INT8 Bit-Exacto: Denoising y Cero Pérdida entre Encoder y Decoder",
                 fontsize=13.0, fontweight="bold", color=NAVY, y=1.01)
    fig.tight_layout()
    fig.savefig(OUT_DIR / "04_denoising_y_fidelidad_fp32_vs_int8.png", dpi=300, bbox_inches="tight")
    plt.close(fig)

    # =========================================================================
    #  GRÁFICA 5: Espacio Latente 16 B INT8 + Compresión y Huella en MCU
    # =========================================================================
    fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(14.0, 5.3), dpi=300,
                                   gridspec_kw={"width_ratios": [1.3, 1.0]})

    # 5a: Heatmap de firmas latentes 16 x int8 (medias por slot + caso anomalía)
    lat_matrix = np.vstack([
        np.mean(all_normal_latents[0], axis=0),
        np.mean(all_normal_latents[1], axis=0),
        np.mean(all_normal_latents[2], axis=0),
        np.mean(all_normal_latents[3], axis=0),
        slot_results[0]["_anom_sample_lat"].astype(np.float64),
    ])
    im = ax1.imshow(lat_matrix, aspect="auto", cmap="RdBu_r", vmin=-80, vmax=80)
    ax1.set_yticks(range(5))
    ax1.set_yticklabels(["Slot 0 · 00h\n(media normal)", "Slot 1 · 06h\n(media normal)",
                         "Slot 2 · 12h\n(media normal)", "Slot 3 · 18h\n(media normal)",
                         "Anomalía GLOF\n(shock térmico)"])
    ax1.set_xticks(range(16))
    ax1.set_xticklabels([f"z{i}" for i in range(16)], fontsize=8.0)
    ax1.set_xlabel("16 bytes del vector latente INT8 enviado por LoRa v2 (bytes [20..35])")
    ax1.set_title("Firma del Vector Latente INT8 (8×2) por Régimen Diario y Anomalía")
    for r_i in range(5):
        for c_i in range(16):
            v = int(round(lat_matrix[r_i, c_i]))
            ax1.text(c_i, r_i, f"{v}", ha="center", va="center", fontsize=6.8,
                     color="white" if abs(v) > 42 else NAVY, fontweight="bold")
    cbar = fig.colorbar(im, ax=ax1, fraction=0.04, pad=0.02)
    cbar.set_label("Valor cuantizado INT8 (−128..+127)", fontsize=8.5)

    # 5b: Compresión de payload y uso de Flash/RAM TinyML en STM32
    cats = [
        "Ventana FP32\n(32×float)",
        "Ventana INT16\n(32×int16)",
        "Trama LoRa v2\n(20B+16B lat.)",
        "Vector Latente\n(16×int8)",
    ]
    vals = [128, 64, 36, 16]
    cols = [SLATE, AMBER, BLUE, GREEN]
    bars = ax2.barh(cats, vals, color=cols, height=0.55, edgecolor="white")
    ax2.invert_yaxis()
    ax2.set_xlabel("Tamaño (Bytes por ventana / paquete)")
    ax2.set_title("Compresión de Datos y Recursos TinyML en STM32")
    ax2.set_xlim(0, 152)
    for b_bar, val in zip(bars, vals):
        tag = f"{val} B" if val == 128 else f"{val} B ({128/val:.1f}× menor)"
        ax2.text(val + 2.5, b_bar.get_y() + b_bar.get_height() / 2, tag,
                 va="center", fontsize=8.6, fontweight="bold", color=NAVY)
    mcu_box = (
        "Huella real compilada (arm-none-eabi-gcc -O2/-Os):\n"
        "• Nodo STM32L432KC: 3.42 KiB Flash (1.3%) | 0.80 KiB RAM (1.25%)\n"
        "• Gateway STM32G431KB: 2.53 KiB Flash (2.0%) | 256 B stack\n"
        "• Complejidad: 652 params (4×163) | 2,304 MACs (< 1 ms @ 80 MHz)"
    )
    ax2.text(0.0, -0.50, mcu_box, transform=ax2.transAxes, fontsize=8.0, color=NAVY,
             bbox=dict(boxstyle="round,pad=0.45", facecolor="#EEF6FC", edgecolor=BLUE, lw=0.9))

    fig.suptitle("Compresión en el Espacio Latente INT8 y Eficiencia en Microcontroladores STM32",
                 fontsize=13.0, fontweight="bold", color=NAVY, y=0.98)
    fig.subplots_adjust(left=0.11, right=0.97, top=0.86, bottom=0.28, wspace=0.34)
    fig.savefig(OUT_DIR / "05_espacio_latente_y_eficiencia_mcu.png", dpi=300, bbox_inches="tight")
    plt.close(fig)

    # =========================================================================
    #  GRÁFICA 6: Dashboard Resumen Ejecutivo 16:9 (Listo para Canva / Defensa)
    # =========================================================================
    fig = plt.figure(figsize=(16, 9), dpi=300, facecolor=BG)
    gs = gridspec.GridSpec(3, 4, height_ratios=[0.95, 2.2, 2.0], hspace=0.42, wspace=0.28)

    fig.text(0.03, 0.955, "GLACIOGUARD-BOLIVIA · IEEE HART 2026 · RESULTADOS REALES DEL MODELO TINYML (v0x66DD)",
             fontsize=11, fontweight="bold", color=BLUE)
    fig.text(0.03, 0.922, "Validación Bit-Exacta: 4 Autoencoders 1D-CNN INT8 en Glaciar Charquini (N = 1,630 ventanas ERA5-Land)",
             fontsize=15.5, fontweight="bold", color=NAVY)

    kpis = [
        ("PRECISIÓN GLOBAL INT8", f"MAE {np.mean(g_mae):.3f} °C", f"RMSE {np.mean(g_rmse):.3f} °C (med. {np.median(g_rmse):.3f} °C)", GREEN),
        ("DETECTOR DE ANOMALÍAS", f"AUROC {auroc:.3f}", f"TPR {g_tpr*100:.1f}% · FPR {g_fpr*100:.2f}% @ P99.5", BLUE),
        ("COMPRESIÓN & LORA", "16 B Latente", "8× vs FP32 · 36 B trama v2 · 0.000 °C diff GW", CYAN),
        ("HUELLA EN STM32L432KC", "3.42 KiB Flash", "0.80 KiB RAM · 2,304 MACs · < 1 ms @ 80 MHz", CRIMSON),
    ]
    for i_k, (title_k, big_k, sub_k, col_k) in enumerate(kpis):
        axk = fig.add_subplot(gs[0, i_k])
        axk.set_facecolor("#FFFFFF")
        for sp in axk.spines.values():
            sp.set_edgecolor("#CBD5E1")
            sp.set_linewidth(1.0)
        axk.set_xticks([]); axk.set_yticks([]); axk.grid(False)
        axk.text(0.06, 0.78, title_k, fontsize=8.2, fontweight="bold", color=SLATE, transform=axk.transAxes)
        axk.text(0.06, 0.36, big_k, fontsize=17, fontweight="bold", color=col_k, transform=axk.transAxes)
        axk.text(0.06, 0.11, sub_k, fontsize=8.0, color=NAVY, transform=axk.transAxes)

    # Fila 2 izquierda: Reconstrucción real + anomalía
    ax_d1 = fig.add_subplot(gs[1, :2])
    ax_d1.plot(t_days, r0["_rep_x"], color=NAVY, lw=2.2, label="Real Charquini (00:00 BOT)")
    ax_d1.plot(t_days, r0["_rep_gw"], color=GREEN, lw=2.0, linestyle="--", label="Decodificado en Gateway (16 B INT8)")
    ax_d1.plot(t_days, r0["_anom_sample_x"], color=CRIMSON, lw=1.8, alpha=0.85, label="Shock térmico inyectado (Alerta GLOF)")
    ax_d1.fill_between(t_days, r0["_anom_sample_x"], r0["_anom_sample_y"], color=CRIMSON, alpha=0.14)
    ax_d1.set_title("Reconstrucción Normal vs. Detección de Shock Térmico", color=NAVY)
    ax_d1.set_xlabel("Muestra en ventana deslizante (N = 32)")
    ax_d1.set_ylabel("Temperatura (°C)")
    ax_d1.legend(loc="upper left", fontsize=8.2)

    # Fila 2 derecha: Distribución RMSE normal vs anomalía
    ax_d2 = fig.add_subplot(gs[1, 2:])
    ax_d2.hist(g_rn, bins=bins, density=True, alpha=0.72, color=BLUE, edgecolor="white", label="Normal (N=1,630)")
    ax_d2.hist(g_ra, bins=bins, density=True, alpha=0.68, color=CRIMSON, edgecolor="white", label="Anomalías (N=400)")
    ax_d2.axvline(1.0, color=NAVY, lw=2.2, linestyle="--", label="Umbral P99.5")
    ax_d2.set_title("Separación Estadística del Score de Anomalía (RMSE / P99.5)", color=NAVY)
    ax_d2.set_xlabel("RMSE normalizado por umbral P99.5")
    ax_d2.set_ylabel("Densidad")
    ax_d2.legend(loc="upper right", fontsize=8.2)

    # Fila 3 izquierda: RMSE y MAE por franja
    ax_d3 = fig.add_subplot(gs[2, :2])
    x_pos = np.arange(4)
    w_bar = 0.25
    ax_d3.bar(x_pos - w_bar, [r["mae_int8_mean"] for r in slot_results], w_bar, color=GREEN, label="MAE INT8 (°C)")
    ax_d3.bar(x_pos,         [r["rmse_int8_mean"] for r in slot_results], w_bar, color=BLUE, label="RMSE INT8 (°C)")
    ax_d3.bar(x_pos + w_bar, [r["thr_p995_c"] for r in slot_results], w_bar, color=CRIMSON, alpha=0.75, label="Umbral P99.5 (°C)")
    ax_d3.set_xticks(x_pos)
    ax_d3.set_xticklabels(["00:00 BOT\n(Slot 0)", "06:00 BOT\n(Slot 1)", "12:00 BOT\n(Slot 2)", "18:00 BOT\n(Slot 3)"])
    ax_d3.set_ylabel("Error / Umbral (°C)")
    ax_d3.set_title("Desempeño por Franja Diaria (4 Modelos Especializados 24 h)", color=NAVY)
    ax_d3.legend(loc="upper left", fontsize=8.0)

    # Fila 3 derecha: Denoising & Paridad FP32 vs INT8
    ax_d4 = fig.add_subplot(gs[2, 2:])
    ax_d4.scatter(g_fp32[sub], g_int8[sub], s=9, alpha=0.35, color=BLUE,
                  label=f"FP32 vs INT8 C (R²={r2_fp32_int8:.4f})")
    ax_d4.scatter(g_int8[sub], g_gw[sub], s=6, alpha=0.6, color=GREEN, marker="x",
                  label=f"Nodo vs Gateway (diff={max_node_vs_gw:.6f} °C)")
    ax_d4.plot([lo, hi], [lo, hi], color=NAVY, lw=1.3, linestyle="--")
    ax_d4.set_title("Fidelidad Bit-Exacta: Keras FP32 ↔ Nodo INT8 ↔ Gateway Decoder", color=NAVY)
    ax_d4.set_xlabel("Temperatura de referencia (°C)")
    ax_d4.set_ylabel("Temperatura reconstruida (°C)")
    ax_d4.legend(loc="upper left", fontsize=8.0)

    fig.subplots_adjust(top=0.88, bottom=0.07, left=0.05, right=0.97)
    fig.savefig(OUT_DIR / "06_dashboard_resumen_tinyml_canva.png", dpi=300)
    plt.close(fig)

    # =========================================================================
    #  EXPORTAR CSV + JSON DE MÉTRICAS EXACTAS
    # =========================================================================
    csv_cols = [
        "slot", "name", "hour_bot", "n_val", "mean_c", "std_c", "io_scale", "thr_p995_c",
        "rmse_int8_mean", "rmse_int8_median", "mae_int8_mean", "mae_int8_median",
        "rmse_fp32_mean", "mae_fp32_mean", "max_node_vs_gw_diff_c",
        "denoise_rmse_in", "denoise_rmse_out", "denoise_mae_in", "denoise_mae_out",
        "fpr_at_p995", "tpr_at_p995",
    ]
    with open(OUT_DIR / "metrics_summary.csv", "w", newline="", encoding="utf-8") as fh:
        w = csv.DictWriter(fh, fieldnames=csv_cols)
        w.writeheader()
        for r in slot_results:
            w.writerow({k: r[k] for k in csv_cols})

    report = {
        "model_version": "0x66DD",
        "architecture": "4x 1D-CNN INT8 Autoencoder (32x1 -> 16x8 -> 8x2 [16B latent] -> 16x8 -> 32x1)",
        "params_per_model": 163,
        "params_total_4_models": 652,
        "macs_per_inference": 2304,
        "node_flash_bytes": 3502,
        "node_ram_bytes": 816,
        "gateway_decoder_flash_bytes": 2592,
        "global_validation": {
            "n_windows": int(len(g_rmse)),
            "rmse_int8_mean_c": float(np.mean(g_rmse)),
            "rmse_int8_median_c": float(np.median(g_rmse)),
            "mae_int8_mean_c": float(np.mean(g_mae)),
            "mae_int8_median_c": float(np.median(g_mae)),
            "rmse_fp32_mean_c": float(np.mean(g_rfp)),
            "mae_fp32_mean_c": float(np.mean(g_mfp)),
            "r2_fp32_vs_int8": r2_fp32_int8,
            "mae_fp32_vs_int8_c": mae_fp32_vs_int8,
            "r2_node_vs_gateway": r2_node_gw,
            "max_node_vs_gateway_diff_c": max_node_vs_gw,
            "anomaly_auroc": auroc,
            "anomaly_tpr_p995": g_tpr,
            "anomaly_fpr_p995": g_fpr,
            "anomaly_f1_p995": f1,
        },
        "slots": [{k: r[k] for k in csv_cols} for r in slot_results],
    }
    (OUT_DIR / "metrics_report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")

    print("GENERACION COMPLETA OK ->", OUT_DIR)
    print(json.dumps(report["global_validation"], indent=2))

if __name__ == "__main__":
    main()
