# GlacioGuard — LoRa Gateway Concentrator (`NUCLEO-G431KB`)

915 MHz LoRa SX1276 concentrator running on **`NUCLEO-G431KB` (`STM32G431KBU6`)** that receives bit-packed latent vectors from field sensor nodes, performs on-device Edge AI anomaly scoring, logs CSV telemetry to MicroSD (`FatFs R0.15a`), updates an I2C `SSD1306` OLED display, and streams structured telemetry over USB VCP UART.

## Pin Mapping (`NUCLEO-G431KB`)
| Peripheral | Signal | MCU Pin | Notes |
|---|---|---|---|
| SX1276 LoRa | `SCK / MISO / MOSI` | `PA5 / PA6 / PA7` | `SPI1 AF5`, Mode 0, 5.3 MHz |
| SX1276 LoRa | `NSS / NRESET / DIO0` | `PB0 / PA1 (OD) / PA0 (EXTI0)` | Hardware reset open-drain |
| MicroSD | `CS` | `PA4` | Shared `SPI1` (optional dedicated `SPI3` on `PB3/4/5`) |
| SSD1306 OLED | `SCL / SDA` | `PB6 / PB7` | `I2C1 AF4`, 400 kHz, UCPD dead-battery disabled |
| UART Debug | `TX / RX` | `PA2 / PA3` | ST-LINK VCP `115200 8N1` |

## Python Verification Tools
```bash
python tools_python/decoder.py --selftest
python tools_python/test_autoencoder_eval.py --synthetic --bits 6 --export-c Core/Inc/autoencoder_weights.h
```
