# GlacioGuard — Autonomous TinyML Glacier Thermal Monitoring System

[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
[![MCU: STM32L4 / STM32G4](https://img.shields.io/badge/MCU-STM32L432KC%20%2F%20STM32G431KB-03234B.svg)](https://www.st.com/)
[![Radio: LoRa SX1276 915MHz](https://img.shields.io/badge/LoRa-SX1276%20915%20MHz-green.svg)](https://www.semtech.com/)
[![TinyML: TFLite INT8](https://img.shields.io/badge/TinyML-1D--CNN%20INT8-orange.svg)](https://www.tensorflow.org/lite/microcontrollers)

**GlacioGuard** is an autonomous, ultra-low-power Edge AI and long-range LoRa telemetry platform engineered for continuous thermal monitoring and anomaly detection on high-altitude Andean glaciers (Charquini & Chacaltaya, La Paz, Bolivia; ~5,000 m a.s.l.), developed for **IEEE HART 2026**.

---

## TinyML & Thermal Evaluation Gallery

Generated directly from real **ECMWF ERA5-Land (2020–2025)** and **NASA POWER** high-altitude temperature series using [`metrics/generate_metrics.py`](metrics/generate_metrics.py):

| 4-Slot Diurnal Temperature Reconstruction | Thermal Shock Anomaly Detection |
| :---: | :---: |
| ![4-Slot Reconstruction](metrics/01_reconstruccion_4_franjas.png) | ![Thermal Shock Detection](metrics/02_deteccion_anomalia_shock_termico.png) |

| RMSE Distribution & ROC Curves | FP32 vs. INT8 Quantization Fidelity |
| :---: | :---: |
| ![RMSE & ROC](metrics/03_distribucion_rmse_roc_anomalias.png) | ![FP32 vs INT8](metrics/04_denoising_y_fidelidad_fp32_vs_int8.png) |

| Latent Space & MCU Efficiency | TinyML Summary Dashboard |
| :---: | :---: |
| ![Latent Space & MCU](metrics/05_espacio_latente_y_eficiencia_mcu.png) | ![TinyML Dashboard](metrics/06_dashboard_resumen_tinyml_canva.png) |

---

## System Architecture

```mermaid
flowchart LR
  subgraph Node["Field Sensor Node (PCB Rev K · STM32L432KC)"]
    SENS["DS18B20 + NTC 10k + Solar/Battery ADC"] --> AE["4x 1D-CNN INT8 Autoencoders (~1.3 KB Flash)"]
    AE --> TX["LoRa SX1276 (915 MHz · SF12 · +20 dBm)"]
  end
  subgraph GW["Gateway Concentrator (NUCLEO-G431KB)"]
    TX -->|14-byte bit-packed frame + CRC8| RX["SX1276 Receiver + ACK"]
    RX --> DEC["Latent Decoder & Anomaly Scorer"]
    DEC --> SD["MicroSD CSV Logger (FatFs)"]
    DEC --> OLED["SSD1306 OLED"]
    DEC --> UART["USB VCP UART -> Python Decoder"]
  end
```

### Verified Gateway Frame Self-Test Output

Running `python gateway/tools_python/decoder.py --selftest`:

```text
Reference frame (node=1, seq=42, T=-3.25, N=8, b=6): 1101002ACCFF6803F82762F423A8
selftest OK
```

---

## Repository Structure

```text
glacioguard-tinyml-glacier-monitoring/
├── sensor-node/        # STM32L432KC firmware, PCB Rev K pinout, ERA5/TFLite INT8 ML pipeline, build/flash scripts
├── gateway/            # STM32G431KB LoRa concentrator firmware, FatFs diskio, Python decoder & ERA5 datasets
├── metrics/            # Evaluation pipeline (generate_metrics.py), metrics_report.json, and 6 evaluation plots
├── LICENSE             # MIT License
└── README.md
```

---

## Quick Start

1. **Restore Vendor ST HAL Libraries** *(excluded from Git via `.gitignore` to keep the repo lean)*: clone STMicroelectronics `STM32CubeL4` HAL into `sensor-node/Drivers/` and `STM32G4xx_HAL_Driver` + `CMSIS` + `stm32_mw_fatfs` into `gateway/Drivers/` & `gateway/Middlewares/FatFs/`.
2. **Build & Flash**:
   ```powershell
   cd sensor-node
   .\scripts\build.ps1 -Preset Release
   .\scripts\flash.ps1 -Preset Release
   ```
3. **Run TinyML Training & INT8 Quantization**:
   ```powershell
   cd sensor-node/ml_pipeline
   pip install -r requirements.txt
   python train_autoencoder.py && python quantize_tflite.py && python tflite_to_c_array.py
   ```
4. **Verify Gateway Decoder**:
   ```bash
   python gateway/tools_python/decoder.py --selftest
   ```

See [`sensor-node/README.md`](sensor-node/README.md) and [`gateway/README.md`](gateway/README.md) for detailed pinouts and hardware notes.

---

## Author & License

Developed by **Ivan Alejandro Mendoza Mendoza** (`iamendoza@ieee.org`) for **IEEE HART 2026**. Licensed under the [MIT License](LICENSE).
