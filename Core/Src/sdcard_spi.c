/* SD Card FAT32 middleware fetched from GitHub: https://github.com/STMicroelectronics/stm32-mw-fatfs (tag r0.12c_stm32cube_20191011) */
#include "sdcard_spi.h"
#include "main.h"

#define CMD0    (0x40u + 0u)
#define CMD8    (0x40u + 8u)
#define CMD9    (0x40u + 9u)
#define CMD12   (0x40u + 12u)
#define CMD16   (0x40u + 16u)
#define CMD17   (0x40u + 17u)
#define CMD18   (0x40u + 18u)
#define CMD24   (0x40u + 24u)
#define CMD25   (0x40u + 25u)
#define CMD55   (0x40u + 55u)
#define CMD58   (0x40u + 58u)
#define ACMD41  (0xC0u + 41u)

static sd_card_type_t s_card_type = SD_TYPE_NONE;
static uint32_t s_sector_count = 0;

static inline void cs_high(void) {
  HAL_GPIO_WritePin(SD_CS_Port, SD_CS_Pin, GPIO_PIN_SET);
}

static inline void cs_low(void) {
  HAL_GPIO_WritePin(SD_CS_Port, SD_CS_Pin, GPIO_PIN_RESET);
}

static uint8_t spi_xfer(uint8_t tx) {
  uint8_t rx = 0xFFu;
  HAL_SPI_TransmitReceive(&hspi2, &tx, &rx, 1u, 100u);
  return rx;
}

static void spi_set_prescaler(uint32_t prescaler) {
  __HAL_SPI_DISABLE(&hspi2);
  MODIFY_REG(hspi2.Instance->CR1, SPI_CR1_BR, prescaler);
  __HAL_SPI_ENABLE(&hspi2);
}

static bool sd_wait_ready(uint32_t timeout_ms) {
  uint32_t start = HAL_GetTick();
  do {
    if (spi_xfer(0xFFu) == 0xFFu) {
      return true;
    }
  } while ((HAL_GetTick() - start) < timeout_ms);
  return false;
}

static void sd_deselect(void) {
  cs_high();
  spi_xfer(0xFFu);
}

static bool sd_select(void) {
  cs_low();
  spi_xfer(0xFFu);
  if (sd_wait_ready(200u)) {
    return true;
  }
  sd_deselect();
  return false;
}

static uint8_t sd_send_cmd(uint8_t cmd, uint32_t arg) {
  uint8_t res;
  if (cmd & 0x80u) {
    cmd &= 0x7Fu;
    res = sd_send_cmd(CMD55, 0u);
    if (res > 1u) {
      return res;
    }
  }

  if (cmd != CMD12) {
    sd_deselect();
    if (!sd_select()) {
      return 0xFFu;
    }
  }

  spi_xfer(cmd);
  spi_xfer((uint8_t)(arg >> 24));
  spi_xfer((uint8_t)(arg >> 16));
  spi_xfer((uint8_t)(arg >> 8));
  spi_xfer((uint8_t)arg);

  uint8_t crc = 0x01u;
  if (cmd == CMD0) crc = 0x95u;
  else if (cmd == CMD8) crc = 0x87u;
  spi_xfer(crc);

  if (cmd == CMD12) {
    spi_xfer(0xFFu);
  }

  for (int n = 10; n > 0; n--) {
    res = spi_xfer(0xFFu);
    if ((res & 0x80u) == 0u) {
      break;
    }
  }
  return res;
}

static bool sd_rx_datablock(uint8_t *buff, uint32_t btr) {
  uint32_t start = HAL_GetTick();
  uint8_t token;
  do {
    token = spi_xfer(0xFFu);
  } while ((token == 0xFFu) && ((HAL_GetTick() - start) < 200u));

  if (token != 0xFEu) {
    return false;
  }

  for (uint32_t i = 0; i < btr; i++) {
    buff[i] = spi_xfer(0xFFu);
  }
  spi_xfer(0xFFu);
  spi_xfer(0xFFu);
  return true;
}

static bool sd_tx_datablock(const uint8_t *buff, uint8_t token) {
  if (!sd_wait_ready(200u)) {
    return false;
  }
  spi_xfer(token);
  if (token != 0xFDu) {
    HAL_SPI_Transmit(&hspi2, (uint8_t *)buff, 512u, 200u);
    spi_xfer(0xFFu);
    spi_xfer(0xFFu);
    uint8_t resp = spi_xfer(0xFFu);
    if ((resp & 0x1Fu) != 0x05u) {
      return false;
    }
  }
  return true;
}

static uint32_t sd_read_sector_count_internal(void) {
  uint8_t csd[16];
  if (sd_send_cmd(CMD9, 0u) != 0u || !sd_rx_datablock(csd, 16u)) {
    return 0u;
  }
  if ((csd[0] >> 6) == 1u) {

    uint32_t csize = ((uint32_t)(csd[7] & 0x3Fu) << 16) |
                     ((uint32_t)csd[8] << 8) |
                     (uint32_t)csd[9];
    return (csize + 1u) * 1024u;
  } else {

    uint32_t n = (csd[5] & 15u) + ((csd[10] & 128u) >> 7) + ((csd[9] & 3u) << 1) + 2u;
    uint32_t csize = ((uint32_t)(csd[8] >> 6)) + ((uint32_t)csd[7] << 2) + ((uint32_t)(csd[6] & 3u) << 10) + 1u;
    return csize << (n - 9u);
  }
}

bool sd_init(void) {
  s_card_type = SD_TYPE_NONE;
  s_sector_count = 0u;

  spi_set_prescaler(SPI_BAUDRATEPRESCALER_128);
  cs_high();
  for (int i = 0; i < 10; i++) {
    spi_xfer(0xFFu);
  }

  uint8_t res = 0xFFu;
  for (int tries = 0; tries < 5; tries++) {
    res = sd_send_cmd(CMD0, 0u);
    if (res == 0x01u) break;
    HAL_Delay(10);
  }
  if (res != 0x01u) {
    sd_deselect();
    return false;
  }

  uint32_t start = HAL_GetTick();
  uint8_t ocr[4];
  if (sd_send_cmd(CMD8, 0x1AAu) == 0x01u) {
    for (int i = 0; i < 4; i++) ocr[i] = spi_xfer(0xFFu);
    if (ocr[2] == 0x01u && ocr[3] == 0xAAu) {
      while (((HAL_GetTick() - start) < 1000u) && (sd_send_cmd(ACMD41, 1UL << 30) != 0u)) {
        HAL_Delay(10);
      }
      if ((HAL_GetTick() - start) < 1000u && sd_send_cmd(CMD58, 0u) == 0u) {
        for (int i = 0; i < 4; i++) ocr[i] = spi_xfer(0xFFu);
        s_card_type = (ocr[0] & 0x40u) ? SD_TYPE_SDHC : SD_TYPE_SDSC_V2;
      }
    }
  } else {
    uint8_t cmd = (sd_send_cmd(ACMD41, 0u) <= 1u) ? ACMD41 : (0x40u + 1u);
    while (((HAL_GetTick() - start) < 1000u) && (sd_send_cmd(cmd, 0u) != 0u)) {
      HAL_Delay(10);
    }
    if ((HAL_GetTick() - start) < 1000u) {
      s_card_type = SD_TYPE_SDSC_V1;
    }
  }

  if (s_card_type == SD_TYPE_NONE) {
    sd_deselect();
    return false;
  }

  if (s_card_type != SD_TYPE_SDHC) {
    if (sd_send_cmd(CMD16, 512u) != 0u) {
      s_card_type = SD_TYPE_NONE;
      sd_deselect();
      return false;
    }
  }

  s_sector_count = sd_read_sector_count_internal();
  sd_deselect();

  spi_set_prescaler(SPI_BAUDRATEPRESCALER_4);
  return true;
}

bool sd_is_initialized(void) {
  return s_card_type != SD_TYPE_NONE;
}

sd_card_type_t sd_get_type(void) {
  return s_card_type;
}

uint32_t sd_get_sector_count(void) {
  return s_sector_count;
}

bool sd_read_blocks(uint8_t *buff, uint32_t sector, uint32_t count) {
  if (s_card_type == SD_TYPE_NONE || count == 0u) return false;

  HAL_GPIO_WritePin(LD2_Port, LD2_Pin, GPIO_PIN_SET);
  uint32_t addr = (s_card_type == SD_TYPE_SDHC) ? sector : (sector * 512u);
  bool ok = true;

  if (count == 1u) {
    if (sd_send_cmd(CMD17, addr) != 0u || !sd_rx_datablock(buff, 512u)) {
      ok = false;
    }
  } else {
    if (sd_send_cmd(CMD18, addr) == 0u) {
      for (uint32_t i = 0; i < count; i++) {
        if (!sd_rx_datablock(buff + (i * 512u), 512u)) {
          ok = false;
          break;
        }
      }
      sd_send_cmd(CMD12, 0u);
    } else {
      ok = false;
    }
  }

  sd_deselect();
  HAL_GPIO_WritePin(LD2_Port, LD2_Pin, GPIO_PIN_RESET);
  return ok;
}

bool sd_write_blocks(const uint8_t *buff, uint32_t sector, uint32_t count) {
  if (s_card_type == SD_TYPE_NONE || count == 0u) return false;

  HAL_GPIO_WritePin(LD2_Port, LD2_Pin, GPIO_PIN_SET);
  uint32_t addr = (s_card_type == SD_TYPE_SDHC) ? sector : (sector * 512u);
  bool ok = true;

  if (count == 1u) {
    if (sd_send_cmd(CMD24, addr) != 0u || !sd_tx_datablock(buff, 0xFEu)) {
      ok = false;
    }
  } else {
    if (sd_send_cmd(CMD25, addr) == 0u) {
      for (uint32_t i = 0; i < count; i++) {
        if (!sd_tx_datablock(buff + (i * 512u), 0xFCu)) {
          ok = false;
          break;
        }
      }
      if (!sd_tx_datablock(NULL, 0xFDu)) {
        ok = false;
      }
    } else {
      ok = false;
    }
  }

  sd_deselect();
  HAL_GPIO_WritePin(LD2_Port, LD2_Pin, GPIO_PIN_RESET);
  return ok;
}

bool sd_sync(void) {
  if (s_card_type == SD_TYPE_NONE) return false;
  bool ok = sd_select();
  sd_deselect();
  return ok;
}
