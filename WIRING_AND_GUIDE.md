# Saeedosoft OS v1.1 (STM32F401RE) — Hardware Wiring & Quick Reference

## 1. Hardware Pinout

### A. 3-Bit 8-Color VGA Monitor (DE-15 Female Connector)
| Signal | Nucleo-F401RE Pin | Header Location | Component | VGA DE-15 Pin |
|---|---|---|---|---|
| **RED** | `PC0` | `A5` / `CN7-38` | `270–500 Ω` resistor | Pin 1 (`RED`) |
| **GREEN** | `PC1` | `A4` / `CN7-36` | `270–500 Ω` resistor | Pin 2 (`GREEN`) |
| **BLUE** | `PC2` | `CN7-35` | `270–500 Ω` resistor | Pin 3 (`BLUE`) |
| **HSYNC** | `PA0` | `A0` / `CN7-28` | `68 Ω` / direct (`TIM2_CH1`) | Pin 13 (`HSYNC`) |
| **VSYNC** | `PA1` | `A1` / `CN7-30` | `68 Ω` / direct | Pin 14 (`VSYNC`) |
| **GND** | `GND` | `CN7-20` / `CN6-6` | Direct wire | Pins `5, 6, 7, 8, 10` |

### B. Full-Size SD Card / Passive SD Adapter (`SPI2`, Direct 3.3V)
Hold card with gold contacts facing you at top (bevel top-left, left-to-right `9 1 2 3 4 5 6 7 8`):
- Pin 1 (`CS`): `PB12` (`CN10-16`)
- Pin 2 (`MOSI / DI`): `PB15` (`CN10-26`)
- Pin 3 & Pin 6 (`GND`): `GND`
- Pin 4 (`VDD`): `3V3` (`CN7-16`) + `100 nF` decoupling cap
- Pin 5 (`SCK / CLK`): `PB13` (`CN10-30`)
- Pin 7 (`MISO / DO`): `PB14` (`CN10-28`)

### C. USB Hub + Keyboard & Mouse (`USB_OTG_FS`)
- `PA11` (`CN10-14`): USB `D-` (White)
- `PA12` (`CN10-12`): USB `D+` (Green)
- `5V` (`CN7-18`): USB `VBUS` (Red)
- `GND`: USB `GND` (Black)

### D. Shared Bare-Metal `I2C1` Bus (`BMP280` + `SHT3x` + `1.3" SH1106 OLED`)
Wire all three modules in parallel to:
- `VCC` → `3V3` (`CN7-16`)
- `GND` → `GND`
- `SCL` → `PB8` (`D15` / `CN10-3`)
- `SDA` → `PB9` (`D14` / `CN10-5`)

### E. Bare-Metal Analog Inputs (`ADC1`) & User LEDs
- Analog Sensor 1 (`ADC1_IN4`): `PA4` (`A2` / `CN7-32`)
- Analog Sensor 2 (`ADC1_IN8`): `PB0` (`A3` / `CN7-34`)
- 5-Channel LEDs (`GPIO.EXE` / `BAR` mode): `D4` (`PB5`), `D5` (`PB4`), `D6` (`PB10`), `D7` (`PA8`), `D8` (`PA9`)

---

## 2. Build & Flash
```bash
make deps
make -j$(nproc)
make flash
```
