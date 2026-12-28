#!/usr/bin/env python3
"""
GlacioGuard-Bolivia :: Exportador de los 4 modelos INT8 a C (autoencoder_model.h)
=================================================================================

Genera Core/Inc/autoencoder_model.h con los 4 modelos especializados para el
ciclo de 24 horas (franjas 00:00, 06:00, 12:00 y 18:00 America/La_Paz):

  * Tabla `ae_models[AE_NUM_MODELS]` (4 modelos × 4 capas Conv1D INT8).
  * Corrección de `c_float()` para garantizar literales float C11 válidos
    incluso en enteros exactos (p.ej. `-8.0f`, `6.0f` en `--placeholder`).
"""
from __future__ import annotations

import argparse
import datetime as dt
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
ARTIFACTS = HERE / "artifacts"
DEFAULT_OUT = HERE.parent / "Core" / "Inc" / "autoencoder_model.h"

REF_LAYERS = [
    dict(name="enc0",   in_len=32, in_ch=1, out_ch=8, kernel=3, stride=2, upsample=1, relu=1),
    dict(name="latent", in_len=16, in_ch=8, out_ch=2, kernel=3, stride=2, upsample=1, relu=0),
    dict(name="dec0",   in_len=8,  in_ch=2, out_ch=8, kernel=3, stride=1, upsample=2, relu=1),
    dict(name="recon",  in_len=16, in_ch=8, out_ch=1, kernel=3, stride=1, upsample=2, relu=0),
]

DEFAULT_SLOTS = [
    (0, "madrugada_00h", 0),
    (1, "amanecer_06h",  6),
    (2, "mediodia_12h",  12),
    (3, "atardecer_18h", 18),
]


def fmt_array(values, per_line: int = 12, width: int = 4) -> str:
    vals = [f"{int(v):>{width}d}" for v in values]
    lines = [", ".join(vals[i:i + per_line]) for i in range(0, len(vals), per_line)]
    return "\n    " + ",\n    ".join(lines) + "\n"


def fmt_bytes(blob: bytes, per_line: int = 16) -> str:
    lines = []
    for i in range(0, len(blob), per_line):
        lines.append(", ".join(f"0x{b:02x}" for b in blob[i:i + per_line]))
    return "\n    " + ",\n    ".join(lines) + "\n"


def c_float(v: float) -> str:
    """Emite siempre un literal float C11 válido (con punto decimal o exponente)."""
    s = f"{float(v):.8g}"
    if "." not in s and "e" not in s and "E" not in s:
        s += ".0"
    return f"({s}f)"


def render_header(p: dict, arrays: dict, placeholder: bool,
                  tflite_blob: bytes | None) -> str:
    stamp = dt.datetime.now().strftime("%Y-%m-%d %H:%M")
    version = int(dt.datetime.now().strftime("%y%j")) & 0xFFFF if not placeholder else 0
    models = p["models"]
    m0 = models[0]

    out = []
    w = out.append

    w("/**\n")
    w(" ******************************************************************************\n")
    w(" * @file    autoencoder_model.h\n")
    w(" * @brief   4 modelos INT8 del Autoencoder 1D-CNN para ciclo 24 h (La Paz).\n")
    w(f" *          AUTO-GENERADO por ml_pipeline/tflite_to_c_array.py ({stamp}).\n")
    w(" *          NO EDITAR A MANO.\n")
    if placeholder:
        w(" *\n *   >>> PLACEHOLDER: pesos nulos, detección de anomalías desactivada <<<\n")
    w(" ******************************************************************************\n")
    w(" */\n")
    w("#ifndef GG_AUTOENCODER_MODEL_H\n#define GG_AUTOENCODER_MODEL_H\n\n")
    w("#include <stdint.h>\n\n")
    w(f"#define AE_MODEL_IS_PLACEHOLDER   {1 if placeholder else 0}\n")
    w(f"#define AE_MODEL_VERSION          0x{version:04X}U\n")
    w(f"#define AE_NUM_MODELS             {len(models)}U\n\n")
    w(f"#define AE_INPUT_LEN              {p['window']}U\n")
    w(f"#define AE_NUM_LAYERS             {len(m0['layers'])}U\n")
    w(f"#define AE_LATENT_LAYER           {p['latent_layer']}U\n")
    w(f"#define AE_LATENT_SIZE            {p['latent_size']}U\n")
    w(f"#define AE_MAX_ACT                {p['max_act']}U\n\n")

    # Macros por defecto (slot 0) por compatibilidad
    w(f"#define AE_NORM_MEAN_C            {c_float(m0['norm_mean_c'])}\n")
    w(f"#define AE_NORM_STD_C             {c_float(m0['norm_std_c'])}\n")
    w(f"#define AE_IO_SCALE               {c_float(m0['io_scale'])}\n")
    w(f"#define AE_ANOMALY_RMSE_C         {c_float(m0['anomaly_rmse_c'])}\n\n")

    w("typedef struct {\n"
      "    uint16_t       in_len;\n"
      "    uint8_t        in_ch;\n"
      "    uint8_t        out_ch;\n"
      "    uint8_t        kernel;\n"
      "    uint8_t        stride;\n"
      "    uint8_t        upsample;\n"
      "    uint8_t        relu;\n"
      "    const int8_t  *w;      /* [out_ch][kernel][in_ch] */\n"
      "    const int32_t *bias;   /* [out_ch]                */\n"
      "    const int32_t *mult;   /* [out_ch] Q31            */\n"
      "    const int8_t  *shift;  /* [out_ch]                */\n"
      "} ae_layer_t;\n\n")

    w("typedef struct {\n"
      "    uint8_t           slot;\n"
      "    uint8_t           hour_bot;\n"
      "    const char       *name;\n"
      "    float             norm_mean_c;\n"
      "    float             norm_std_c;\n"
      "    float             io_scale;\n"
      "    float             anomaly_rmse_c;\n"
      "    const ae_layer_t *layers;\n"
      "} ae_model_t;\n\n")

    for m in models:
        s = int(m["slot"])
        w(f"/* ==========================================================================\n")
        w(f" *  Modelo {s}: {m['name']} ({m['hour_bot']:02d}:00 BOT) | "
          f"mean={m['norm_mean_c']:+.3f} C, std={m['norm_std_c']:.3f} C, "
          f"thr={m['anomaly_rmse_c']:.4f} C\n")
        w(f" * ========================================================================== */\n")
        for i, L in enumerate(m["layers"]):
            prefix = f"ae_m{s}_l{i}"
            wv = arrays[f"m{s}_l{i}_w"]
            bv = arrays[f"m{s}_l{i}_b"]
            mv = arrays[f"m{s}_l{i}_mult"]
            sv = arrays[f"m{s}_l{i}_shift"]
            w(f"static const int8_t  {prefix}_w[{len(wv)}] = {{{fmt_array(wv)}}};\n")
            w(f"static const int32_t {prefix}_b[{len(bv)}] = {{{fmt_array(bv, 6, 11)}}};\n")
            w(f"static const int32_t {prefix}_mult[{len(mv)}] = {{{fmt_array(mv, 6, 11)}}};\n")
            w(f"static const int8_t  {prefix}_shift[{len(sv)}] = {{{fmt_array(sv, 12, 3)}}};\n")
        w(f"static const ae_layer_t ae_m{s}_layers[AE_NUM_LAYERS] = {{\n")
        for i, L in enumerate(m["layers"]):
            prefix = f"ae_m{s}_l{i}"
            w(f"    {{ {L['in_len']}U, {L['in_ch']}U, {L['out_ch']}U, {L['kernel']}U, "
              f"{L['stride']}U, {L['upsample']}U, {L['relu']}U, "
              f"{prefix}_w, {prefix}_b, {prefix}_mult, {prefix}_shift }},\n")
        w("};\n\n")

    w("static const ae_model_t ae_models[AE_NUM_MODELS] = {\n")
    for m in models:
        s = int(m["slot"])
        w(f"    {{ {s}U, {int(m['hour_bot'])}U, \"{m['name']}\", "
          f"{c_float(m['norm_mean_c'])}, {c_float(m['norm_std_c'])}, "
          f"{c_float(m['io_scale'])}, {c_float(m['anomaly_rmse_c'])}, "
          f"ae_m{s}_layers }},\n")
    w("};\n\n")

    if tflite_blob is not None:
        w("/* Flatbuffer TFLite INT8 (slot 0, solo si se compila con TFLM). */\n")
        w("#if defined(GG_USE_TFLM)\n")
        w(f"#define AE_TFLITE_MODEL_LEN {len(tflite_blob)}U\n")
        w("static const uint8_t g_ae_tflite_model[AE_TFLITE_MODEL_LEN] "
          "__attribute__((aligned(16))) = {")
        w(fmt_bytes(tflite_blob))
        w("};\n#endif /* GG_USE_TFLM */\n\n")

    w("#endif /* GG_AUTOENCODER_MODEL_H */\n")
    return "".join(out)


def load_trained(embed_tflite: bool):
    import numpy as np

    p = json.loads((ARTIFACTS / "ae_int8_params.json").read_text(encoding="utf-8"))
    npz = np.load(ARTIFACTS / "ae_int8_params.npz")
    arrays = {k: npz[k].reshape(-1).tolist() for k in npz.files}

    for m in p["models"]:
        s = int(m["slot"])
        for i, (L, R) in enumerate(zip(m["layers"], REF_LAYERS)):
            for key in ("in_ch", "out_ch", "kernel", "stride", "upsample", "relu"):
                if L[key] != R[key]:
                    raise SystemExit(f"Modelo {s} capa {i}: {key}={L[key]} != {R[key]}")
            if len(arrays[f"m{s}_l{i}_w"]) != L["out_ch"] * L["kernel"] * L["in_ch"]:
                raise SystemExit(f"Modelo {s} capa {i}: tamaño de pesos inconsistente")
            if min(arrays[f"m{s}_l{i}_shift"]) < 1 or max(arrays[f"m{s}_l{i}_shift"]) > 62:
                raise SystemExit(f"Modelo {s} capa {i}: shift fuera de [1, 62]")

    blob = (ARTIFACTS / "ae_int8.tflite").read_bytes() if embed_tflite else None
    return p, arrays, blob


def make_placeholder():
    arrays = {}
    models = []
    for s, name, hour_bot in DEFAULT_SLOTS:
        layers = [dict(L) for L in REF_LAYERS]
        for i, L in enumerate(layers):
            n_w = L["out_ch"] * L["kernel"] * L["in_ch"]
            arrays[f"m{s}_l{i}_w"] = [0] * n_w
            arrays[f"m{s}_l{i}_b"] = [0] * L["out_ch"]
            arrays[f"m{s}_l{i}_mult"] = [1 << 30] * L["out_ch"]
            arrays[f"m{s}_l{i}_shift"] = [31] * L["out_ch"]
        models.append(dict(
            slot=s, name=name, hour_bot=hour_bot,
            norm_mean_c=-8.0, norm_std_c=6.0, io_scale=0.03125,
            anomaly_rmse_c=0.5, layers=layers,
        ))
    p = dict(window=32, num_models=4, latent_layer=1, latent_size=16,
             max_act=128, models=models)
    return p, arrays


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--embed-tflite", action="store_true")
    ap.add_argument("--placeholder", action="store_true")
    args = ap.parse_args()

    if args.placeholder:
        p, arrays = make_placeholder()
        blob = None
    else:
        p, arrays, blob = load_trained(args.embed_tflite)

    text = render_header(p, arrays, args.placeholder, blob)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(text, encoding="utf-8")

    n_params = sum(
        len(arrays[f"m{m['slot']}_l{i}_w"]) + len(arrays[f"m{m['slot']}_l{i}_b"])
        for m in p["models"] for i in range(len(m["layers"]))
    )
    flash = sum(
        len(arrays[f"m{m['slot']}_l{i}_w"]) + 4 * len(arrays[f"m{m['slot']}_l{i}_b"]) +
        4 * len(arrays[f"m{m['slot']}_l{i}_mult"]) + len(arrays[f"m{m['slot']}_l{i}_shift"])
        for m in p["models"] for i in range(len(m["layers"]))
    )
    print(f"[ok] {args.out}  ({len(p['models'])} modelos, {n_params} parámetros totales, "
          f"~{flash} B de Flash)")


if __name__ == "__main__":
    main()
