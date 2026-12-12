# Saeedosoft OS v1.1 — STM32F401RE Bare-Metal VGA & Sensor Workstation

A standalone microcomputer firmware for the **STM32 Nucleo-F401RE** (`84 MHz` ARM Cortex-M4, `512 KB` Flash, `96 KB` SRAM) featuring passive 3-bit 8-color VGA output, USB keyboard/mouse host support, FAT32 SD card storage, and pure bare-metal (zero-HAL) environmental sensors + 1.3" SH1106 OLED telemetry.

## Demo Video

- **[Watch Hardware Demo Video (Google Drive)](https://docs.google.com/videos/d/1TQ4MAh0bKznyuIXt-mR0IOjxEHsRCIPLP_MASj7XlgA/play?usp=sharing)**

---

## External Libraries Fetched from GitHub (USB & SD Card)

This bundle fetches the **USB Host** and **SD Card FAT32** middleware directly from their official GitHub repositories:

| Subsystem | Middleware | Version / Tag | GitHub Repository |
|---|---|---|---|
| **USB Host HID** (Keyboard, Mouse, Hub) | **TinyUSB** | `0.21.0` | [https://github.com/hathach/tinyusb](https://github.com/hathach/tinyusb) |
| **SD Card Filesystem** (FAT32 / FAT16) | **FatFs** | `r0.12c_stm32cube_20191011` (`R0.12c`) | [https://github.com/STMicroelectronics/stm32-mw-fatfs](https://github.com/STMicroelectronics/stm32-mw-fatfs) |

Both repositories are configured as Git submodules in `.gitmodules` and can also be fetched automatically via [`scripts/fetch_deps.sh`](scripts/fetch_deps.sh) (`make deps`).

---

## Quick Start (Clone, Fetch Dependencies, Build & Flash)

### 1. Clone With Submodules
```bash
git clone --recursive https://github.com/muhammedsaeedm/Entry-app-miniproject.git
cd Entry-app-miniproject
```

*(If you cloned without `--recursive` or downloaded the GitHub ZIP bundle, fetch the USB and SD card middleware from GitHub first:)*
```bash
make deps
```

### 2. Compile & Flash (Nucleo-F401RE via ST-Link)
```bash
make -j$(nproc)
make flash
```

Serial diagnostics output at `115200` baud on ST-Link Virtual COM (`USART2`, e.g. `/dev/ttyACM0`).

---

## Key Features

- **VGA Display Engine ([`Core/Src/vga.c`](Core/Src/vga.c))**: Hardware-synchronized `640x480 @ 60 Hz` VGA signaling (`320x240` 4bpp packed framebuffer, `TIM2` HSYNC + `OC2REF` trigger -> `TIM1` 14 MHz pixel rate -> `DMA2_Stream5` -> `GPIOC->ODR`) with live non-destructive mouse cursor overlay and zero CPU polling during active scanlines.
- **Zero-HAL Sensor & OLED Subsystem ([`Core/Src/bm_i2c.c`](Core/Src/bm_i2c.c), [`Core/Src/bm_sensors.c`](Core/Src/bm_sensors.c), [`Core/Src/bm_oled.c`](Core/Src/bm_oled.c))**:
  - Direct CMSIS register-level `I2C1` (`300 kHz` Fast Mode, bus recovery) synchronized strictly to the VGA vertical blanking (`vga_in_vblank()`) window for zero monitor/I2C interference.
  - Direct CMSIS `ADC1` sampling (`TEMPSENSOR CH16`, `VREFINT CH17`, `PA4/A2`, `PB0/A3`).
  - **BMP280 / BME280** (`0x76`/`0x77`): Temperature, Barometric Pressure (`Pa`), and Altitude.
  - **SHT30 / SHT31 / SHT35** (`0x44`/`0x45`): Temperature, Relative Humidity (`%RH`), Dew Point, with CRC-8 verification.
  - **1.3" SH1106 / 0.96" SSD1306 I2C OLED** (`0x3C`/`0x3D`): Differential 16-byte page-slice telemetry dashboard, live temperature sparkline, and ADC/I2C bus scanner.
- **Saeedosoft OS v1.1 Desktop**: Animated 2-stage boot (`saeedosoft ver.1.1 / SAEEDOSOFT OS`), tiled window manager, MS-DOS Executive, `.BMP` dithered image viewer, Paint, Notepad, Tiny-BASIC interpreter (with `TEMP()`, `HUM()`, `PRES()`, `VDDA()`, `ADC()`), Clock, Calculator, Reversi, 5-channel GPIO LED controller (`D4–D8`), and `SENSORS.EXE`.

See [`WIRING_AND_GUIDE.md`](WIRING_AND_GUIDE.md) for the complete passive hardware pinout.
