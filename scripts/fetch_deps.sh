#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
MW_DIR="$ROOT_DIR/Middlewares/Third_Party"
mkdir -p "$MW_DIR"

TINYUSB_DIR="$MW_DIR/tinyusb"
FATFS_DIR="$MW_DIR/FatFs"

if [ ! -f "$TINYUSB_DIR/src/tusb.c" ]; then
  echo "[DEPS] Fetching TinyUSB (USB Host HID stack) from GitHub..."
  rm -rf "$TINYUSB_DIR"
  git clone --depth 1 --branch 0.21.0 https://github.com/hathach/tinyusb.git "$TINYUSB_DIR"
else
  echo "[DEPS] TinyUSB already present at $TINYUSB_DIR"
fi

if [ ! -f "$FATFS_DIR/src/ff.c" ]; then
  echo "[DEPS] Fetching FatFs R0.12c (SD Card FAT32 stack) from GitHub..."
  rm -rf "$FATFS_DIR"
  git clone --depth 1 --branch r0.12c_stm32cube_20191011 https://github.com/STMicroelectronics/stm32-mw-fatfs.git "$FATFS_DIR"
else
  echo "[DEPS] FatFs already present at $FATFS_DIR"
fi

echo "[DEPS] Done. Run 'make -j\$(nproc)' to build."
