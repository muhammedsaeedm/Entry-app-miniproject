/* SD Card FAT32 middleware fetched from GitHub: https://github.com/STMicroelectronics/stm32-mw-fatfs (tag r0.12c_stm32cube_20191011) */
#include "diskio.h"
#include "sdcard_spi.h"

static volatile DSTATUS s_stat = STA_NOINIT;

DSTATUS disk_initialize(BYTE pdrv) {
  if (pdrv != 0u) return STA_NOINIT;
  if (sd_init()) {
    s_stat &= (DSTATUS)~STA_NOINIT;
  } else {
    s_stat = STA_NOINIT;
  }
  return s_stat;
}

DSTATUS disk_status(BYTE pdrv) {
  if (pdrv != 0u) return STA_NOINIT;
  if (!sd_is_initialized()) return STA_NOINIT;
  return s_stat;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, DWORD sector, UINT count) {
  if (pdrv != 0u || !count) return RES_PARERR;
  if (s_stat & STA_NOINIT) return RES_NOTRDY;
  return sd_read_blocks(buff, sector, count) ? RES_OK : RES_ERROR;
}

#if _USE_WRITE
DRESULT disk_write(BYTE pdrv, const BYTE *buff, DWORD sector, UINT count) {
  if (pdrv != 0u || !count) return RES_PARERR;
  if (s_stat & STA_NOINIT) return RES_NOTRDY;
  return sd_write_blocks(buff, sector, count) ? RES_OK : RES_ERROR;
}
#endif

#if _USE_IOCTL
DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff) {
  if (pdrv != 0u) return RES_PARERR;
  if (s_stat & STA_NOINIT) return RES_NOTRDY;

  switch (cmd) {
    case CTRL_SYNC:
      return sd_sync() ? RES_OK : RES_ERROR;
    case GET_SECTOR_COUNT:
      *(DWORD *)buff = sd_get_sector_count();
      return (*(DWORD *)buff > 0u) ? RES_OK : RES_ERROR;
    case GET_SECTOR_SIZE:
      *(WORD *)buff = 512u;
      return RES_OK;
    case GET_BLOCK_SIZE:
      *(DWORD *)buff = 1u;
      return RES_OK;
    default:
      return RES_PARERR;
  }
}
#endif
