#!/usr/bin/env python3
"""Comprobaciones reproducibles contra el contrato de PCB rev I / rev K.

Verifica mapa de pines, ADC (640.5 ciclos + descarte VBAT + B3950), protección
solar frío/calor (0-45 °C), Stop 2 real (LPR=0), DIO0/1 sin pull, banda RF
915-928 MHz, decodificador estricto, coherencia de los 4 modelos TinyML INT8
con datos reales de La Paz y compilación de --placeholder.
"""
from __future__ import annotations

import argparse
import ast
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def macros(rel):
    source = re.sub(r"/\*.*?\*/", "", read(rel), flags=re.S)
    return dict(re.findall(r"^#define\s+(\w+)\s+([^\n]+)", source, re.M))


def number(value):
    return float(value.strip().strip("()").rstrip("fFULul"))


def module(name, rel):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cc", help="Ruta de arm-none-eabi-gcc")
    ap.add_argument("--json", type=Path, help="Guardar evidencia JSON")
    args = ap.parse_args()
    checks = []
    diagnostics = {}

    def check(name, ok, detail):
        checks.append(dict(name=name, passed=bool(ok), detail=detail))

    # 1) Pines PCB rev K (sin alterar NUCLEO-L432KC)
    pinmap = {
        "LORA_NSS": ("GPIOB", 0), "LORA_RST": ("GPIOA", 12),
        "LORA_DIO0": ("GPIOA", 8), "LORA_DIO1": ("GPIOA", 9),
        "SOLAR_OFF": ("GPIOA", 10), "VDD_SENS": ("GPIOA", 3),
        "OW": ("GPIOA", 4), "NTC_SENSE": ("GPIOB", 1),
        "VBAT_SENSE": ("GPIOA", 1), "VSOL_SENSE": ("GPIOA", 0),
        "DBG_TX": ("GPIOA", 2), "DBG_RX": ("GPIOA", 15),
        "LED_LD3": ("GPIOB", 3),
    }
    p = macros("Core/Inc/pinout_config.h")
    for name, (port, pin) in pinmap.items():
        actual = (p.get(name + ("_GPIO_PORT" if name == "OW" else "_PORT"), "").strip(),
                  p.get(name + "_PIN", "").strip())
        check("pin_" + name, actual == (port, f"GPIO_PIN_{pin}"), list(actual))
    expected = dict(LORA_SPI_INSTANCE="SPI1", LORA_SPI_AF="GPIO_AF5_SPI1",
                    LORA_SPI_PORT="GPIOA", LORA_SCK_PIN="GPIO_PIN_5",
                    LORA_MISO_PIN="GPIO_PIN_6", LORA_MOSI_PIN="GPIO_PIN_7",
                    LORA_DIO_IRQn="EXTI9_5_IRQn", NTC_SENSE_ADC_CH="ADC_CHANNEL_16",
                    VBAT_SENSE_ADC_CH="ADC_CHANNEL_6", VSOL_SENSE_ADC_CH="ADC_CHANNEL_5",
                    DBG_UART_INSTANCE="USART2", DBG_TX_AF="GPIO_AF7_USART2",
                    DBG_RX_AF="GPIO_AF3_USART2")
    for name, value in expected.items():
        check(name, p.get(name, "").strip() == value, p.get(name))
    for name, pins in [("GPIOA_FORCE_ANALOG_PINS", {11}),
                       ("GPIOB_FORCE_ANALOG_PINS", {4, 5, 6, 7}),
                       ("GPIOA_RESERVED_PINS", {13, 14})]:
        actual = set(map(int, re.findall(r"GPIO_PIN_(\d+)", p[name])))
        check(name, actual == pins, sorted(actual))

    # 2) ADC, divisores, 640.5 ciclos, descarte VBAT y B3950
    a = macros("Core/Inc/adc_monitor.h")
    for name, expected_value in [("ADC_VBAT_R_TOP_OHM", 1e7), ("ADC_VBAT_R_BOT_OHM", 1e7),
                                  ("ADC_VSOL_R_TOP_OHM", 1e6), ("ADC_VSOL_R_BOT_OHM", 470000),
                                  ("NTC_R_FIXED_OHM", 10000), ("NTC_ON_LOW_SIDE", 1),
                                  ("NTC_BETA_K", 3950)]:
        check(name, number(a[name]) == expected_value, number(a[name]))
    adc = read("Core/Src/adc_monitor.c")
    for signal in ("VBAT", "VSOL", "NTC"):
        match = re.search(r"adc_read_\w+\(" + signal + r"_SENSE_ADC_CH,\s*(\w+)", adc)
        sampling = match.group(1) if match else None
        check("sampling_" + signal + "_640_5", sampling == "ADC_SAMPLETIME_640CYCLES_5", sampling)
    vref_sampling = re.findall(r"adc_read_\w+\(ADC_CHANNEL_VREFINT,\s*(\w+)", adc)
    check("sampling_VREFINT_640_5", bool(vref_sampling) and
          all(s == "ADC_SAMPLETIME_640CYCLES_5" for s in vref_sampling), vref_sampling)
    check("vbat_discard_first", "adc_read_discard_first(VBAT_SENSE_ADC_CH" in adc, "descarte 1.ª lectura")
    check("ntc_uses_beta3950", "ADC_Monitor_NtcBeta3950" in adc, "ecuación B3950")

    # 3) Protección solar frío/calor, Stop 2 real (LPR=0) y DIO sin pull
    pm_h = macros("Core/Inc/power_manager.h")
    check("solar_cold_threshold", number(pm_h["SOLAR_TBAT_COLD_CUT_cC"]) == 0, pm_h.get("SOLAR_TBAT_COLD_CUT_cC"))
    check("solar_hot_threshold", number(pm_h["SOLAR_TBAT_HOT_CUT_cC"]) == 4500, pm_h.get("SOLAR_TBAT_HOT_CUT_cC"))
    sysclk = read("Core/Src/system_clock.c")
    check("stop2_clears_lpr", "HAL_PWREx_DisableLowPowerRunMode()" in sysclk.split("stop2_sleep_until_rtc")[1], "LPR=0 antes de Stop 2")
    lora_c = read("Core/Src/lora_sx1276.c")
    dio_block = re.search(r"GPIO_MODE_IT_RISING.*?LORA_DIO1_PIN", lora_c, flags=re.S)
    check("lora_dio_nopull", bool(dio_block) and "GPIO_NOPULL" in dio_block.group(0) and "GPIO_PULLDOWN" not in dio_block.group(0), "DIO0/DIO1 sin pull")
    check("lora_lp_gpio", "LoRa_EnterLowPowerGPIO" in lora_c and "LoRa_ExitLowPowerGPIO" in lora_c, "GPIO analógico en Stop 2")

    # 4) Banda RF 915-928 MHz y máximo alcance
    radio = macros("Core/Inc/lora_sx1276.h")
    check("RF_minimum_915MHz", number(radio["LORA_FREQ_MIN_HZ"]) == 915000000, number(radio["LORA_FREQ_MIN_HZ"]))
    check("RF_default_915MHz", number(radio["LORA_FREQUENCY_HZ"]) == 915000000, number(radio["LORA_FREQUENCY_HZ"]))

    # 5) Decodificador v2 estricto
    decoder = module("audit_gateway_decoder", "tools/gateway_decoder.py")
    base = decoder.HDR.pack(0x20, 1, 7, -1250, -1243, 210, 3301, 3987, 5120, -350, 1)
    decoded = decoder.decode(base)
    check("frame_v2", decoded["temp_c"] == -12.5 and decoded["vbat_v"] == 3.987 and decoded["solar_off"], decoded)
    latent = bytes([0x29]) + base[1:] + bytes(range(16))
    check("frame_latent", decoder.decode(latent)["latent_int8"] == list(range(16)), "36 bytes")
    bad_frames = {"short": base[:19], "wrong_version": bytes([0x10]) + base[1:],
                  "missing_latent": bytes([0x28]) + base[1:]}
    for name, frame in bad_frames.items():
        try:
            decoder.decode(frame)
            rejected = False
        except ValueError:
            rejected = True
        check("frame_reject_" + name, rejected, len(frame))
    invalid = decoder.HDR.pack(0x22, 1, 8, -32768, -32768, 65535, 0, 0, 0, -32768, 20)
    decoded = decoder.decode(invalid)
    check("frame_sentinels", decoded["temp_c"] is None and decoded["rmse_c"] is None
          and decoded["tbat_c"] is None and decoded["adc_error"], decoded)
    try:
        decoder.decode(base + b"\0")
        rejected = False
    except ValueError:
        rejected = True
    check("frame_reject_trailing_bytes", rejected, "21 bytes sin flag LATENT")

    # 6) Verificación de los 4 modelos TinyML INT8 (La Paz / Charquini)
    import numpy as np
    export = module("audit_model_exporter", "ml_pipeline/tflite_to_c_array.py")
    params, arrays, _ = export.load_trained(False)
    header = read("Core/Inc/autoencoder_model.h")
    check("num_models_4", int(number(macros("Core/Inc/autoencoder_model.h")["AE_NUM_MODELS"])) == 4, len(params["models"]))

    tree = ast.parse(read("ml_pipeline/quantize_tflite.py"))
    names = {"round_half_away", "conv1d_s8", "quantize_input", "int8_forward", "int8_rmse_c"}
    subset = ast.Module(body=[n for n in tree.body if isinstance(n, ast.FunctionDef)
                              and n.name in names], type_ignores=[])
    ns = {"np": np, "LATENT_LAYER_INDEX": params["latent_layer"]}
    exec(compile(subset, "quantize_tflite.py", "exec"), ns)
    npz = np.load(ROOT / "ml_pipeline/artifacts/ae_int8_params.npz")
    percentile = json.loads(read("ml_pipeline/artifacts/meta.json"))["threshold_pct"]

    model_diags = []
    for m in params["models"]:
        s = int(m["slot"])
        layers = []
        for i, layer in enumerate(m["layers"]):
            for suffix in ("w", "b", "mult", "shift"):
                key = f"m{s}_l{i}_{suffix}"
                c_name = "ae_" + key
                match = re.search(r"\b" + c_name + r"\[\d+\]\s*=\s*\{([^}]+)\}", header)
                actual = list(map(int, re.findall(r"-?\d+", match.group(1)))) if match else []
                check("model_" + key, actual == arrays[key], f"{len(actual)} valores")
            layers.append(dict(layer, w=npz[f"m{s}_l{i}_w"], bias=npz[f"m{s}_l{i}_b"],
                               mult=npz[f"m{s}_l{i}_mult"], shift=npz[f"m{s}_l{i}_shift"]))

        vec = m["test_vector"]
        x = np.array(vec["x_norm"], dtype=np.float32).reshape(1, -1, 1)
        xq, yq, zq = ns["int8_forward"](x, layers, m["io_scale"])
        for name, actual in [("x_q", xq), ("y_q", yq), ("latent_q", zq)]:
            check(f"numpy_m{s}_test_{name}", actual.flatten().tolist() == vec[name], m["name"])

        val = np.load(ROOT / f"ml_pipeline/artifacts/val_windows_slot{s}.npy")
        xq, yq, _ = ns["int8_forward"](val, layers, m["io_scale"])
        errors = ns["int8_rmse_c"](xq, yq, m["io_scale"], m["norm_std_c"])
        thr = float(np.percentile(errors, percentile))
        check(f"numpy_m{s}_threshold", math.isclose(thr, m["anomaly_rmse_c"], rel_tol=1e-6), thr)
        model_diags.append(dict(slot=s, name=m["name"], windows=len(val),
                                median_rmse_c=float(np.median(errors)), threshold_c=thr))
    diagnostics["models_validation"] = model_diags

    # 7) Compilación RF y --placeholder con GCC ARM
    if args.cc:
        includes = ["Core/Inc", "Drivers/STM32L4xx_HAL_Driver/Inc",
                    "Drivers/CMSIS/Device/ST/STM32L4xx/Include", "Drivers/CMSIS/Core/Include"]
        command = [args.cc, "-mcpu=cortex-m4", "-mthumb", "-mfpu=fpv4-sp-d16", "-mfloat-abi=hard",
                   "-std=c11", "-fsyntax-only", "-x", "c", "-DUSE_HAL_DRIVER", "-DSTM32L432xx"]
        for inc in includes:
            command += ["-I", str(ROOT / inc)]
        for hz, should_pass in [(902000000, False), (915000000, True), (928000000, True), (930000000, False)]:
            result = subprocess.run(command + [f"-DLORA_FREQUENCY_HZ={hz}UL", "-"],
                                    input='#include "lora_sx1276.h"\n', text=True, capture_output=True)
            check(f"compile_RF_{hz}", (result.returncode == 0) == should_pass,
                  dict(accepted=result.returncode == 0, expected_accepted=should_pass))
        with tempfile.TemporaryDirectory(prefix="gg_rev_k_") as folder:
            pp, pa = export.make_placeholder()
            path = Path(folder) / "placeholder.h"
            path.write_text(export.render_header(pp, pa, True, None), encoding="utf-8")
            source = '#include "placeholder.h"\nfloat mean = AE_NORM_MEAN_C;\nfloat std = AE_NORM_STD_C;\n'
            result = subprocess.run(command + ["-I", folder, "-"], input=source, text=True, capture_output=True)
            check("placeholder_compiles", result.returncode == 0, result.stderr)

    sources = list((ROOT / "Core").rglob("*")) + list((ROOT / "scripts").glob("*.ps1"))
    sources += list((ROOT / "ml_pipeline").glob("*.py")) + list((ROOT / "tools").glob("*.py"))
    sources += [ROOT / "CMakeLists.txt", ROOT / "CMakePresets.json", ROOT / "STM32L432KCUX_FLASH.ld",
                ROOT / "cmake/gcc-arm-none-eabi.cmake"]
    hashes = {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
              for p in sorted(sources) if p.is_file()}
    report = dict(scope="Auditoría automatizada PCB rev K + 4 modelos La Paz",
                  checked=len(checks), passed=sum(c["passed"] for c in checks),
                  failed=sum(not c["passed"] for c in checks), checks=checks,
                  diagnostics=diagnostics, source_sha256=hashes)
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(json.dumps({k: report[k] for k in ("checked", "passed", "failed")}, indent=2))
    for c in checks:
        if not c["passed"]:
            print("FAIL:", c["name"], "->", c["detail"])
    return 1 if report["failed"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
