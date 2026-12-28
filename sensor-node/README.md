# GlacioGuard — Field Sensor Node (`NUCLEO-L432KC`, PCB Rev K)

Autonomous glacier thermal monitoring node powered by **4 time-slot TinyML INT8 1D-CNN Autoencoders** (652 total parameters, ~1.3 KB Flash) and **915 MHz LoRa SX1276** long-range telemetry.

## Hardware Summary
- **Board / MCU:** Custom PCB Rev K carrier + unmodified `NUCLEO-L432KC` (`STM32L432KCU6`, internal 3.3 V regulator).
- **Sensors:** `DS18B20` (1-Wire, `PA4`) and `NTC 10k B3950` (`PB1`), power-gated via `VDD_SENS` (`PA3`).
- **Power & Telemetry:** `VREFINT` (`VDDA`), `VBAT` (`PA1`), `VSOLAR` (`PA0`), hardware thermal solar cutoff `SOLAR_OFF` (`PA10`, 0–45 °C), deep-sleep `STOP2` duty cycling (4 wakes / 24 h in Release; 30 s in Debug).
- **LoRa Radio:** `SX1276` (`SPI1` `PA5/6/7`, `NSS PB0`, `RST PA12`, `DIO0 PA8`, `DIO1 PA9`), `915–928 MHz`, `SF12`, `BW 125 kHz`, `CR 4/8`, `+20 dBm` (`PA_BOOST` + `PA_DAC=0x87`), `LDRO=ON`, RX ACK window + link diagnostics.

## Build, Flash & ML Pipeline
```powershell
.\scripts\build.ps1 -Preset Release
.\scripts\flash.ps1 -Preset Release
.\scripts\ml_pipeline.ps1 -FetchLaPaz -Build
```
