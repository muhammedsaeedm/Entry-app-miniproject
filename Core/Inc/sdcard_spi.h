/* SD Card FAT32 middleware fetched from GitHub: https://github.com/STMicroelectronics/stm32-mw-fatfs (tag r0.12c_stm32cube_20191011) */
#ifndef SDCARD_SPI_H_
#define SDCARD_SPI_H_

#include <stdint.h>
#include <stdbool.h>

typedef enum {
  SD_TYPE_NONE = 0,
  SD_TYPE_SDSC_V1 = 1,
  SD_TYPE_SDSC_V2 = 2,
  SD_TYPE_SDHC = 3
} sd_card_type_t;

bool sd_init(void);
bool sd_is_initialized(void);
sd_card_type_t sd_get_type(void);
uint32_t sd_get_sector_count(void);
bool sd_read_blocks(uint8_t *buff, uint32_t sector, uint32_t count);
bool sd_write_blocks(const uint8_t *buff, uint32_t sector, uint32_t count);
bool sd_sync(void);

#endif
