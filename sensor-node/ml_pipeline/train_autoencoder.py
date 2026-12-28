#!/usr/bin/env python3
"""
GlacioGuard-Bolivia :: Entrenamiento de 4 Autoencoders 1D-CNN (ciclo 24 h)
==========================================================================

Entrena 4 modelos especializados sobre datos reales de La Paz / Glaciar Charquini
(ECMWF ERA5-Land 2020-2025, 4 tomas cada 24 horas = periodo de 6 h):

  - Modelo 0 (madrugada_00h, 00:00 BOT): enfriamiento nocturno
  - Modelo 1 (amanecer_06h,  06:00 BOT): mínimo térmico glaciar
  - Modelo 2 (mediodia_12h,  12:00 BOT): pico solar andino
  - Modelo 3 (atardecer_18h, 18:00 BOT): descenso térmico vespertino

Cada ventana mide 32 muestras (= 8 días completos a 4 muestras/día) alineadas
en fase diurna: la última muestra corresponde exactamente a la franja del modelo.

Arquitectura (idéntica al motor C en Core/Src/tinyml_autoencoder.c):
    in  [32 x 1]
    L0  Conv1D(8, k=3, s=2, same, relu)       -> [16 x 8]
    L1  Conv1D(2, k=3, s=2, same, linear)     -> [ 8 x 2]   latente (16 B)
        UpSampling1D(2)
    L2  Conv1D(8, k=3, s=1, same, relu)       -> [16 x 8]
        UpSampling1D(2)
    L3  Conv1D(1, k=3, s=1, same, linear)     -> [32 x 1]
"""
from __future__ import annotations

import argparse
import csv
import json
import os
from pathlib import Path

import numpy as np

os.environ.setdefault("TF_CPP_MIN_LOG_LEVEL", "2")
import tensorflow as tf  # noqa: E402

WINDOW = 32
NUM_SLOTS = 4
SAMPLE_PERIOD_HOURS = 6
DS18B20_LSB_C = 0.0625
SEED = 2026

SLOT_INFO = [
    (0, "madrugada_00h", 0),
    (1, "amanecer_06h",  6),
    (2, "mediodia_12h",  12),
    (3, "atardecer_18h", 18),
]

HERE = Path(__file__).resolve().parent
ARTIFACTS = HERE / "artifacts"


def load_6h_series(csv_path: Path) -> tuple[np.ndarray, np.ndarray]:
    """Carga timestamp,temp_c[,slot] desde el dataset real de La Paz / Charquini."""
    if not csv_path.exists():
        raise SystemExit(
            f"No existe {csv_path}. Ejecute primero: python fetch_lapaz_data.py"
        )
    temps: list[float] = []
    slots: list[int] = []
    with csv_path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            tc = float(row["temp_c"])
            if not np.isfinite(tc):
                continue
            if "slot" in row and row["slot"] != "":
                s = int(row["slot"]) % NUM_SLOTS
            else:
                ts = row.get("timestamp", "")
                hour = int(ts[11:13]) if len(ts) >= 13 else (len(temps) * SAMPLE_PERIOD_HOURS) % 24
                s = (hour // SAMPLE_PERIOD_HOURS) % NUM_SLOTS
            temps.append(tc)
            slots.append(s)

    t_arr = np.asarray(temps, dtype=np.float32)
    s_arr = np.asarray(slots, dtype=np.int32)
    if t_arr.size < WINDOW * 10:
        raise SystemExit(f"Dataset insuficiente ({t_arr.size} muestras). Ejecute fetch_lapaz_data.py.")
    print(f"[data] {csv_path.name}: {t_arr.size} muestras reales de La Paz / Charquini "
          f"(~{t_arr.size / 4.0:.0f} días)")
    return t_arr, s_arr


def make_slot_windows(temps: np.ndarray, slots: np.ndarray,
                      target_slot: int, window: int = WINDOW) -> np.ndarray:
    """Serie diaria de la franja `target_slot` (una muestra/día a esa hora):
    ventanas de 32 días consecutivos en 00h, 06h, 12h o 18h BOT."""
    slot_series = temps[slots == target_slot]
    if slot_series.size < window:
        return np.empty((0, window), dtype=np.float32)
    idx = np.arange(0, slot_series.size - window + 1)
    return np.stack([slot_series[i:i + window] for i in idx]).astype(np.float32)


def corrupt(clean_c: np.ndarray, rng: np.random.Generator) -> np.ndarray:
    """Ruido realista del DS18B20 + bus 1-Wire (en °C)."""
    x = clean_c + rng.normal(0.0, 0.05, clean_c.shape)
    spikes = rng.random(clean_c.shape) < 0.004
    x = np.where(spikes, x + rng.normal(0.0, 1.5, clean_c.shape), x)
    x = np.round(x / DS18B20_LSB_C) * DS18B20_LSB_C
    return x.astype(np.float32)


def build_autoencoder(window: int = WINDOW, name: str = "glacioguard_ae1d") -> tf.keras.Model:
    L = tf.keras.layers
    inp = L.Input(shape=(window, 1), name="temp_window")
    x = L.Conv1D(8, 3, strides=2, padding="same", activation="relu", name="enc0")(inp)
    z = L.Conv1D(2, 3, strides=2, padding="same", activation=None, name="latent")(x)
    x = L.UpSampling1D(2, name="up0")(z)
    x = L.Conv1D(8, 3, strides=1, padding="same", activation="relu", name="dec0")(x)
    x = L.UpSampling1D(2, name="up1")(x)
    out = L.Conv1D(1, 3, strides=1, padding="same", activation=None, name="recon")(x)
    return tf.keras.Model(inp, out, name=name)


def window_rmse_c(a_norm: np.ndarray, b_norm: np.ndarray, std: float) -> np.ndarray:
    return np.sqrt(np.mean((a_norm - b_norm) ** 2, axis=(1, 2))) * std


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--csv", type=Path,
                    default=HERE / "dataset" / "glacier_temperature.csv")
    ap.add_argument("--epochs", type=int, default=100)
    ap.add_argument("--batch", type=int, default=64)
    ap.add_argument("--lr", type=float, default=3e-3)
    ap.add_argument("--threshold-pct", type=float, default=99.5)
    args = ap.parse_args()

    rng = np.random.default_rng(SEED)
    ARTIFACTS.mkdir(parents=True, exist_ok=True)

    temps, slots = load_6h_series(args.csv)

    # Split temporal estricto 80/20 (sin fuga temporal entre train y validación)
    split = int(temps.size * 0.8)
    train_t, train_s = temps[:split], slots[:split]
    val_t, val_s = temps[split:], slots[split:]

    models_meta = []

    for slot_id, slot_name, hour_bot in SLOT_INFO:
        print(f"\n================ Modelo {slot_id}/3: {slot_name} ({hour_bot:02d}:00 BOT) ================")
        tf.keras.utils.set_random_seed(SEED + slot_id)

        w_train = make_slot_windows(train_t, train_s, slot_id, WINDOW)
        w_val = make_slot_windows(val_t, val_s, slot_id, WINDOW)
        mean = float(w_train.mean())
        std = float(w_train.std() + 1e-6)
        print(f"[slot {slot_id}] train={len(w_train)} ventanas, val={len(w_val)} ventanas | "
              f"mean={mean:+.3f} °C, std={std:.3f} °C")

        # 4 copias con ruido distinto para regularizar denoising en 1700+ ventanas reales
        w_train_rep = np.concatenate([w_train] * 4, axis=0)
        x_train = ((corrupt(w_train_rep, rng) - mean) / std)[..., None]
        y_train = ((w_train_rep - mean) / std)[..., None]
        x_val = ((corrupt(w_val, rng) - mean) / std)[..., None]
        y_val = ((w_val - mean) / std)[..., None]

        model = build_autoencoder(WINDOW, name=f"gg_ae_slot{slot_id}")
        model.compile(optimizer=tf.keras.optimizers.Adam(args.lr), loss="mse")

        cbs = [
            tf.keras.callbacks.EarlyStopping(monitor="val_loss", patience=18,
                                             restore_best_weights=True),
            tf.keras.callbacks.ReduceLROnPlateau(monitor="val_loss", factor=0.5,
                                                 patience=7, min_lr=1e-5),
        ]
        model.fit(x_train, y_train, validation_data=(x_val, y_val),
                  epochs=args.epochs, batch_size=args.batch, shuffle=True,
                  callbacks=cbs, verbose=0)

        recon_clean = model.predict(y_val, verbose=0)
        rmse_c = window_rmse_c(y_val, recon_clean, std)
        thr = float(np.percentile(rmse_c, args.threshold_pct))
        recon_noisy = model.predict(x_val, verbose=0)
        denoise_gain = float(
            np.sqrt(np.mean((x_val - y_val) ** 2)) /
            np.sqrt(np.mean((recon_noisy - y_val) ** 2))
        )
        print(f"[slot {slot_id}] RMSE val (fp32): median={np.median(rmse_c):.4f} °C  "
              f"p{args.threshold_pct}={thr:.4f} °C  denoise=x{denoise_gain:.2f}")

        model.save(ARTIFACTS / f"ae_slot{slot_id}_fp32.keras")
        if slot_id == 0:
            model.save(ARTIFACTS / "ae_fp32.keras")

        calib_idx = rng.choice(len(x_train), size=min(1500, len(x_train)), replace=False)
        np.save(ARTIFACTS / f"calib_windows_slot{slot_id}.npy", x_train[calib_idx].astype(np.float32))
        np.save(ARTIFACTS / f"val_windows_slot{slot_id}.npy", y_val.astype(np.float32))
        if slot_id == 0:
            np.save(ARTIFACTS / "calib_windows.npy", x_train[calib_idx].astype(np.float32))
            np.save(ARTIFACTS / "val_windows.npy", y_val.astype(np.float32))

        models_meta.append({
            "slot": slot_id,
            "name": slot_name,
            "hour_bot": hour_bot,
            "train_windows": int(len(w_train)),
            "val_windows": int(len(w_val)),
            "norm_mean_c": mean,
            "norm_std_c": std,
            "median_rmse_c_float": float(np.median(rmse_c)),
            "anomaly_rmse_c_float": thr,
            "denoise_gain": denoise_gain,
        })

    meta = {
        "source_dataset": args.csv.name,
        "location": "Glaciar Charquini / Cordillera Real, La Paz, Bolivia (ECMWF ERA5-Land 2020-2025)",
        "window": WINDOW,
        "num_models": NUM_SLOTS,
        "sample_period_hours": SAMPLE_PERIOD_HOURS,
        "sample_period_min": SAMPLE_PERIOD_HOURS * 60,
        "threshold_pct": args.threshold_pct,
        "latent_layer": "latent",
        "latent_size": 16,
        # Campos top-level (slot 0) por compatibilidad con herramientas previas
        "norm_mean_c": models_meta[0]["norm_mean_c"],
        "norm_std_c": models_meta[0]["norm_std_c"],
        "anomaly_rmse_c_float": models_meta[0]["anomaly_rmse_c_float"],
        "models": models_meta,
    }
    (ARTIFACTS / "meta.json").write_text(json.dumps(meta, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"\n[ok] 4 modelos entrenados con datos reales de La Paz guardados en {ARTIFACTS}")


if __name__ == "__main__":
    main()
