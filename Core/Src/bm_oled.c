#include "bm_oled.h"
#include "bm_i2c.h"
#include "bm_sensors.h"
#include "font6x8.h"
#include <stdio.h>
#include <string.h>

#define OLED_W          128
#define OLED_H          64
#define OLED_PAGES      8u
#define OLED_SLICE_W    16u
#define OLED_SLICES     (OLED_W / OLED_SLICE_W)
#define OLED_REDRAW_CYC (84000000u / 2u)
#define OLED_PROBE_CYC  (84000000u * 3u)

static uint8_t  s_vram[OLED_PAGES][OLED_W];
static uint8_t  s_prev_vram[OLED_PAGES][OLED_W];
static bool     s_prev_valid = false;
static uint8_t  s_oled_addr = 0u;
static bool     s_sh1106    = true;
static uint8_t  s_ui_page   = 0u;
static uint8_t  s_flush_idx = 0u;
static bool     s_flushing  = false;
static uint32_t s_last_render_cyc = 0u;
static uint32_t s_last_probe_cyc  = 0u;

static bool oled_cmd(uint8_t cmd) {
  uint8_t pkt[2] = { 0x00u, cmd };
  return bm_i2c_write(s_oled_addr, pkt, 2u);
}

static bool oled_clear_hw_ram(void) {
  uint8_t zero_row[133];
  memset(zero_row, 0, sizeof(zero_row));
  zero_row[0] = 0x40u;
  for (uint8_t pg = 0u; pg < OLED_PAGES; pg++) {
    uint8_t cmd_pkt[4] = { 0x00u, (uint8_t)(0xB0u + pg), 0x00u, 0x10u };
    if (!bm_i2c_write(s_oled_addr, cmd_pkt, 4u)) return false;
    if (!bm_i2c_write(s_oled_addr, zero_row, sizeof(zero_row))) return false;
  }
  return true;
}

static bool oled_try_init(uint8_t addr) {
  if (!bm_i2c_probe(addr)) return false;
  s_oled_addr = addr;

  static const uint8_t init_sh1106[] = {
    0xAEu,
    0xD5u, 0x50u,
    0xA8u, 0x3Fu,
    0xD3u, 0x00u,
    0x40u,
    0xADu, 0x8Bu,
    0x30u,
    0xA1u,
    0xC8u,
    0xDAu, 0x12u,
    0x81u, 0xAFu,
    0xD9u, 0x22u,
    0xDBu, 0x35u,
    0xA4u,
    0xA6u
  };

  static const uint8_t init_ssd1306[] = {
    0xAEu,
    0xD5u, 0xF0u,
    0xA8u, 0x3Fu,
    0xD3u, 0x00u,
    0x40u,
    0x8Du, 0x14u,
    0x20u, 0x02u,
    0xA1u,
    0xC8u,
    0xDAu, 0x12u,
    0x81u, 0xCFu,
    0xD9u, 0xF1u,
    0xDBu, 0x40u,
    0xA4u,
    0xA6u
  };

  const uint8_t *seq = s_sh1106 ? init_sh1106 : init_ssd1306;
  size_t len = s_sh1106 ? sizeof(init_sh1106) : sizeof(init_ssd1306);

  for (size_t i = 0; i < len; i++) {
    if (!oled_cmd(seq[i])) {
      s_oled_addr = 0u;
      return false;
    }
  }
  if (!oled_clear_hw_ram() || !oled_cmd(0xAFu)) {
    s_oled_addr = 0u;
    return false;
  }
  s_prev_valid = false;
  return true;
}

static void oled_clear(void) {
  memset(s_vram, 0, sizeof(s_vram));
}

static void oled_pixel(int x, int y, bool on) {
  if (x < 0 || x >= OLED_W || y < 0 || y >= OLED_H) return;
  uint8_t pg = (uint8_t)(y >> 3);
  uint8_t mask = (uint8_t)(1u << (y & 7));
  if (on) s_vram[pg][x] |= mask;
  else    s_vram[pg][x] &= (uint8_t)~mask;
}

static void oled_hline(int x, int y, int w, bool on) {
  for (int i = 0; i < w; i++) oled_pixel(x + i, y, on);
}

static void oled_rect(int x, int y, int w, int h, bool on) {
  for (int i = 0; i < w; i++) {
    oled_pixel(x + i, y, on);
    oled_pixel(x + i, y + h - 1, on);
  }
  for (int j = 0; j < h; j++) {
    oled_pixel(x, y + j, on);
    oled_pixel(x + w - 1, y + j, on);
  }
}

static void oled_fill_rect(int x, int y, int w, int h, bool on) {
  for (int j = 0; j < h; j++) {
    for (int i = 0; i < w; i++) {
      oled_pixel(x + i, y + j, on);
    }
  }
}

static void oled_char(int x, int y, char c, bool inv) {
  if ((uint8_t)c < 32u || (uint8_t)c > 127u) c = '?';
  const uint8_t *g = font6x8[(uint8_t)c - 32u];
  for (int col = 0; col < 5; col++) {
    uint8_t bits = g[col];
    for (int row = 0; row < 8; row++) {
      bool p = (bits & (1u << row)) != 0u;
      oled_pixel(x + col, y + row, inv ? !p : p);
    }
  }
  for (int row = 0; row < 8; row++) {
    oled_pixel(x + 5, y + row, inv);
  }
}

static void oled_str(int x, int y, const char *s, bool inv) {
  while (*s && x <= OLED_W - 6) {
    oled_char(x, y, *s++, inv);
    x += 6;
  }
}

static void fmt_dc(char *out, size_t n, int16_t dc) {
  int16_t a = (dc < 0) ? (int16_t)(-dc) : dc;
  snprintf(out, n, "%s%d.%d", (dc < 0) ? "-" : "", (int)(a / 10), (int)(a % 10));
}

static void oled_render_frame(void) {
  const bm_sensor_data_t *sd = bm_sensors_get();
  char line[48], tbuf[12], hbuf[12];
  oled_clear();

  oled_fill_rect(0, 0, OLED_W, 9, true);
  snprintf(line, sizeof(line), "SAEEDOSOFT SNS P%u/3", (unsigned)(s_ui_page + 1u));
  oled_str(2, 1, line, true);

  if (s_ui_page == 0u) {

    if (sd->flags.bits.sht_ok) {
      fmt_dc(tbuf, sizeof(tbuf), sd->sht_temp_dc);
      fmt_dc(hbuf, sizeof(hbuf), (int16_t)sd->sht_rh_dp);
      snprintf(line, sizeof(line), "SHT:%sC RH:%s%%", tbuf, hbuf);
    } else {
      snprintf(line, sizeof(line), "SHT3x : N/C (0x44)");
    }
    oled_str(2, 12, line, false);

    if (sd->flags.bits.bmp_ok) {
      fmt_dc(tbuf, sizeof(tbuf), sd->bmp_temp_dc);
      uint32_t hpa_d = (sd->bmp_press_pa + 5u) / 10u;
      snprintf(line, sizeof(line), "BMP:%sC %lu.%luhPa", tbuf,
               (unsigned long)(hpa_d / 10u), (unsigned long)(hpa_d % 10u));
    } else {
      snprintf(line, sizeof(line), "BMP280: N/C (0x76)");
    }
    oled_str(2, 23, line, false);

    fmt_dc(tbuf, sizeof(tbuf), sd->mcu_temp_dc);
    snprintf(line, sizeof(line), "MCU:%sC %u.%02uV", tbuf,
             (unsigned)(sd->vdda_mv / 1000u), (unsigned)((sd->vdda_mv % 1000u) / 10u));
    oled_str(2, 34, line, false);

    snprintf(line, sizeof(line), "A2:%4umV A3:%4umV", (unsigned)sd->a2_mv, (unsigned)sd->a3_mv);
    oled_str(2, 45, line, false);

    oled_hline(0, 54, OLED_W, true);
    if (sd->flags.bits.temp_alarm) {
      oled_str(2, 56, "! TEMP ALARM !", false);
    } else {
      snprintf(line, sizeof(line), "I2C:%u FLG:0x%02X #%lu",
               (unsigned)sd->i2c_count, (unsigned)(sd->flags.raw & 0xFFu),
               (unsigned long)sd->sample_count);
      oled_str(2, 56, line, false);
    }
  } else if (s_ui_page == 1u) {

    int16_t cur_t = bm_sensors_best_temp_dc();
    fmt_dc(tbuf, sizeof(tbuf), cur_t);
    snprintf(line, sizeof(line), "TEMP TRACE: %s C", tbuf);
    oled_str(2, 11, line, false);

    oled_rect(0, 21, 128, 42, true);
    if (sd->hist_count > 1u) {
      int16_t min_t = 1000, max_t = -500;
      for (uint8_t i = 0; i < sd->hist_count; i++) {
        uint8_t idx = (uint8_t)((sd->hist_head + SENSOR_HIST_LEN - sd->hist_count + i) % SENSOR_HIST_LEN);
        int16_t v = sd->hist_temp_dc[idx];
        if (v < min_t) min_t = v;
        if (v > max_t) max_t = v;
      }
      int16_t span = (max_t - min_t);
      if (span < 20) {
        min_t -= 10;
        span = 20;
      }
      for (uint8_t i = 0; i < sd->hist_count; i++) {
        uint8_t idx = (uint8_t)((sd->hist_head + SENSOR_HIST_LEN - sd->hist_count + i) % SENSOR_HIST_LEN);
        int16_t v = sd->hist_temp_dc[idx];
        int y = 60 - (int)(((int32_t)(v - min_t) * 36) / span);
        if (y < 23) y = 23;
        if (y > 60) y = 60;
        int x = 2 + i * 2;
        oled_pixel(x, y, true);
        oled_pixel(x + 1, y, true);
      }
    }
  } else {

    snprintf(line, sizeof(line), "A2:%4umV", (unsigned)sd->a2_mv);
    oled_str(2, 12, line, false);
    oled_rect(60, 12, 64, 7, true);
    int w2 = (int)(((uint32_t)sd->a2_raw * 60u) / 4095u);
    oled_fill_rect(62, 14, w2, 3, true);

    snprintf(line, sizeof(line), "A3:%4umV", (unsigned)sd->a3_mv);
    oled_str(2, 23, line, false);
    oled_rect(60, 23, 64, 7, true);
    int w3 = (int)(((uint32_t)sd->a3_raw * 60u) / 4095u);
    oled_fill_rect(62, 25, w3, 3, true);

    snprintf(line, sizeof(line), "I2C (%u):", (unsigned)sd->i2c_count);
    oled_str(2, 36, line, false);
    line[0] = '\0';
    for (uint8_t i = 0; i < sd->i2c_count && i < 5u; i++) {
      char tmp[6];
      snprintf(tmp, sizeof(tmp), "%02X ", sd->i2c_addrs[i]);
      strncat(line, tmp, sizeof(line) - strlen(line) - 1u);
    }
    oled_str(2, 46, (sd->i2c_count > 0u) ? line : "None found", false);
    snprintf(line, sizeof(line), "DRV:%s", s_sh1106 ? "SH1106" : "SSD1306");
    oled_str(2, 56, line, false);
  }
}

void bm_oled_init(void) {
  s_oled_addr = 0u;
  s_flushing = false;
  s_flush_idx = 0u;
  if (!oled_try_init(0x3Cu)) {
    (void)oled_try_init(0x3Du);
  }
  bm_sensors_set_oled_present(s_oled_addr != 0u);
  s_last_probe_cyc = bm_cycles();
  if (s_oled_addr != 0u) {
    oled_render_frame();
    s_flushing = true;
    s_flush_idx = 0u;
    s_last_render_cyc = bm_cycles();
  }
}

void bm_oled_step(void) {
  uint32_t now = bm_cycles();

  if (s_oled_addr == 0u) {
    if ((uint32_t)(now - s_last_probe_cyc) >= OLED_PROBE_CYC) {
      s_last_probe_cyc = now;
      if (oled_try_init(0x3Cu) || oled_try_init(0x3Du)) {
        bm_sensors_set_oled_present(true);
        oled_render_frame();
        s_flushing = true;
        s_flush_idx = 0u;
        s_last_render_cyc = now;
      }
    }
    return;
  }

  if (!s_flushing) {
    if ((uint32_t)(now - s_last_render_cyc) >= OLED_REDRAW_CYC) {
      oled_render_frame();
      s_flushing = true;
      s_flush_idx = 0u;
      s_last_render_cyc = now;
    }
    return;
  }

  while (s_flush_idx < (OLED_PAGES * OLED_SLICES)) {
    uint8_t pg  = (uint8_t)(s_flush_idx / OLED_SLICES);
    uint8_t col = (uint8_t)((s_flush_idx % OLED_SLICES) * OLED_SLICE_W);
    if (!s_prev_valid || memcmp(&s_vram[pg][col], &s_prev_vram[pg][col], OLED_SLICE_W) != 0) {
      break;
    }
    s_flush_idx++;
  }
  if (s_flush_idx >= (OLED_PAGES * OLED_SLICES)) {
    s_flush_idx = 0u;
    s_flushing = false;
    s_prev_valid = true;
    return;
  }

  uint8_t pg       = (uint8_t)(s_flush_idx / OLED_SLICES);
  uint8_t col      = (uint8_t)((s_flush_idx % OLED_SLICES) * OLED_SLICE_W);
  uint8_t phys_col = (uint8_t)((s_sh1106 ? 2u : 0u) + col);

  uint8_t cmd_pkt[4] = {
    0x00u,
    (uint8_t)(0xB0u + pg),
    (uint8_t)(phys_col & 0x0Fu),
    (uint8_t)(0x10u | ((phys_col >> 4) & 0x0Fu))
  };
  if (!bm_i2c_write(s_oled_addr, cmd_pkt, 4u)) {
    s_oled_addr = 0u;
    s_flushing = false;
    s_prev_valid = false;
    bm_sensors_set_oled_present(false);
    return;
  }

  uint8_t pkt[OLED_SLICE_W + 1u];
  pkt[0] = 0x40u;
  memcpy(&pkt[1], &s_vram[pg][col], OLED_SLICE_W);
  if (!bm_i2c_write(s_oled_addr, pkt, sizeof(pkt))) {
    s_oled_addr = 0u;
    s_flushing = false;
    s_prev_valid = false;
    bm_sensors_set_oled_present(false);
    return;
  }

  memcpy(&s_prev_vram[pg][col], &s_vram[pg][col], OLED_SLICE_W);
  s_flush_idx++;
  if (s_flush_idx >= (OLED_PAGES * OLED_SLICES)) {
    s_flush_idx = 0u;
    s_flushing = false;
    s_prev_valid = true;
  }
}

bool bm_oled_is_present(void) { return s_oled_addr != 0u; }
uint8_t bm_oled_get_addr(void) { return s_oled_addr; }

void bm_oled_set_page(uint8_t page) {
  s_ui_page = (uint8_t)(page % 3u);
  if (s_oled_addr != 0u) {
    oled_render_frame();
    s_flushing = true;
    s_flush_idx = 0u;
  }
}

uint8_t bm_oled_get_page(void) { return s_ui_page; }
void bm_oled_next_page(void) { bm_oled_set_page((uint8_t)(s_ui_page + 1u)); }

void bm_oled_set_sh1106(bool is_sh1106) {
  s_sh1106 = is_sh1106;
  s_prev_valid = false;
  if (s_oled_addr != 0u) {
    uint8_t addr = s_oled_addr;
    (void)oled_try_init(addr);
    oled_render_frame();
    s_flushing = true;
    s_flush_idx = 0u;
  }
}

bool bm_oled_is_sh1106(void) { return s_sh1106; }
