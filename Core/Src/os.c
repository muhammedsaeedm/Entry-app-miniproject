#include "os.h"
#include "vga.h"
#include "usb_input.h"
#include "sdcard_spi.h"
#include "basic.h"
#include "win101_apps.h"
#include "bm_sensors.h"
#include "bm_oled.h"
#include "bm_i2c.h"
#include "ff.h"
#include "main.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

typedef enum {
  WAPP_NONE = -1,
  WAPP_MSDOS = 0,
  WAPP_CLOCK,
  WAPP_CALC,
  WAPP_REVERSI,
  WAPP_NOTEPAD,
  WAPP_PAINT,
  WAPP_CMD,
  WAPP_CONTROL,
  WAPP_GPIO,
  WAPP_SENSORS,
  WAPP_HALOS,
  WAPP_BMP,
  WAPP_COUNT
} wapp_id_t;

typedef struct {
  uint8_t theme;
  uint8_t mouse_spd;
  uint8_t fast_boot;
} sys_cfg_t;

static sys_cfg_t s_cfg = { 0u, 1u, 0u };

static wapp_id_t s_pane_app[2] = { WAPP_MSDOS, WAPP_CLOCK };
static bool s_tiled = true;
static int s_focus = 0;
static bool s_need_redraw = true;
static uint32_t s_last_sec = 0xFFFFFFFFu;
static uint8_t s_last_hw = 0xFFu;
static bool s_sys_menu_open = false;
static int8_t s_msdos_menu = -1;

static FATFS s_fs;
static bool s_sd_mounted = false;
static char s_cwd[64] = "/";

#define EDIT_BUF_MAX 8192
static char s_edit_buf[EDIT_BUF_MAX];
static int s_edit_len = 0;
static int s_edit_cur = 0;
static int s_edit_scroll = 0;
static bool s_edit_dirty = false;
static char s_edit_path[64] = "/README.TXT";

static char s_bmp_path[64] = "";
static char s_bmp_status[32] = "";

#define TERM_COLS 50
#define TERM_ROWS 19
static char s_term_lines[TERM_ROWS][TERM_COLS + 1];
static uint8_t s_term_colors[TERM_ROWS];
static char s_term_in[64];
static int s_term_in_len = 0;

#define FM_MAX_ENTRIES 48
typedef struct {
  char name[24];
  uint32_t size;
  bool is_dir;
  int8_t builtin_app;
} fm_entry_t;
static fm_entry_t s_fm_list[FM_MAX_ENTRIES];
static int s_fm_count = 0;
static int s_fm_sel = 0;
static int s_fm_scroll = 0;
static bool s_fm_prompt_active = false;
static char s_fm_prompt_buf[24];
static int s_fm_prompt_len = 0;

static int s_ctl_sel = 0;
static char s_ctl_msg[36] = "Arrows/Click, S=Save";
static bool s_ctl_confirm_fmt = false;

static uint8_t s_paint_color = VGA_BLACK;
static uint8_t s_paint_size = 2;
static bool s_paint_prev_down = false;
static int16_t s_paint_px = 0, s_paint_py = 0;
static int s_paint_save_idx = 1;
static char s_paint_msg[24] = "L:Draw R:Erase";
static bool s_paint_canvas_dirty = true;

static bool s_mouse_keys = false;
static uint8_t s_mkey_pen = 0;

static void msdos_refresh(void);
static void term_printf_color(uint8_t color, const char *s);

#define DOCK_COUNT 11

static const char *const s_app_titles[WAPP_COUNT] = {
  "MS-DOS Executive",
  "Clock",
  "Calculator",
  "Reversi",
  "Notepad",
  "Paint",
  "MS-DOS Prompt",
  "Control Panel",
  "GPIO LEDs",
  "BM Sensors",
  "HAL OS Monitor",
  "BMP Viewer"
};

static const char *const s_dock_labels[DOCK_COUNT] = {
  "DOS", "CLK", "CLC", "REV", "NPD", "PNT", "CMD", "CTL", "LED", "SNS", "HAL"
};

static uint8_t desktop_bg(void) {
  switch (s_cfg.theme) {
    case 1: return VGA_BLUE;
    case 2: return VGA_BLACK;
    case 3: return VGA_GREEN;
    default: return VGA_CYAN;
  }
}

static bool os_mount_sd(void) {
  if (f_mount(&s_fs, "", 1) == FR_OK) {
    s_sd_mounted = true;
    strcpy(s_cwd, "/");
    return true;
  }
  s_sd_mounted = false;
  return false;
}

static void cfg_apply(void) {
  usb_mouse_set_speed(s_cfg.mouse_spd);
}

static void cfg_load(void) {
  if (!s_sd_mounted) return;
  FIL f;
  if (f_open(&f, "/SYSTEM.CFG", FA_READ) == FR_OK) {
    UINT br = 0;
    sys_cfg_t tmp;
    if (f_read(&f, &tmp, sizeof(tmp), &br) == FR_OK && br == sizeof(tmp)) {
      if (tmp.theme <= 3u) s_cfg.theme = tmp.theme;
      if (tmp.mouse_spd >= 1u && tmp.mouse_spd <= 3u) s_cfg.mouse_spd = tmp.mouse_spd;
      s_cfg.fast_boot = tmp.fast_boot ? 1u : 0u;
    }
    f_close(&f);
  }
  cfg_apply();
}

static bool cfg_save(void) {
  if (!s_sd_mounted) return false;
  FIL f;
  if (f_open(&f, "/SYSTEM.CFG", FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
  UINT bw = 0;
  FRESULT r = f_write(&f, &s_cfg, sizeof(s_cfg), &bw);
  f_close(&f);
  return (r == FR_OK && bw == sizeof(s_cfg));
}

static void build_path(char *out, size_t out_sz, const char *name) {
  if (name[0] == '/') {
    snprintf(out, out_sz, "%.*s", (int)(out_sz - 1u), name);
  } else if (strcmp(s_cwd, "/") == 0) {
    snprintf(out, out_sz, "/%.*s", (int)(out_sz - 2u), name);
  } else {
    snprintf(out, out_sz, "%.30s/%.30s", s_cwd, name);
  }
}

static bool has_ext_ci(const char *name, const char *ext) {
  size_t nl = strlen(name), el = strlen(ext);
  if (nl < el) return false;
  for (size_t i = 0; i < el; i++) {
    if (toupper((unsigned char)name[nl - el + i]) != toupper((unsigned char)ext[i])) return false;
  }
  return true;
}

static void boot_wait_ms(uint32_t ms, bool *skip, bool *ctrl) {
  uint32_t start = HAL_GetTick();
  while ((HAL_GetTick() - start) < ms) {
    usb_input_task();
    mouse_state_t m;
    usb_mouse_get_state(&m);
    vga_set_cursor(m.x, m.y, false);
    uint16_t k;
    while ((k = usb_key_pop()) != KEY_NONE) {
      if (k == KEY_DEL || k == KEY_F10) *ctrl = true;
      else if (k == ' ' || k == KEY_ENTER || k == KEY_ESC) *skip = true;
    }
    if (HAL_GPIO_ReadPin(B1_Port, B1_Pin) == GPIO_PIN_RESET) *skip = true;
  }
}

static void draw_win_pane(int16_t x, int16_t y, uint8_t fill, uint8_t border) {
  vga_fill_rect(x, y, 34, 26, fill);
  vga_rect(x, y, 34, 26, border);
  vga_hline(x + 2, y + 2, 10, VGA_WHITE);
}

static void draw_win101_boot(void) {
  bool skip = false, go_ctrl = false;
  if (s_cfg.fast_boot) {
    os_mount_sd();
    cfg_load();
    return;
  }

  vga_set_cursor(160, 120, false);
  vga_clear(VGA_BLACK);
  vga_draw_str(10, 12, "STM32-PC BIOS v2.4 (84MHz)", VGA_WHITE, VGA_BLACK);
  vga_draw_str(10, 26, "Base Memory : ", VGA_CYAN, VGA_BLACK);

  char buf[40];
  for (int kb = 0; kb <= 96; kb += 4) {
    snprintf(buf, sizeof(buf), "%2d KB  ", kb);
    vga_draw_str(94, 26, buf, VGA_YELLOW, VGA_BLACK);
    vga_wait_vsync();
    boot_wait_ms(40u, &skip, &go_ctrl);
    if (skip || go_ctrl) break;
  }
  vga_draw_str(94, 26, "96 KB OK", VGA_GREEN, VGA_BLACK);
  boot_wait_ms(220u, &skip, &go_ctrl);

  if (!skip && !go_ctrl) {
    vga_draw_str(10, 40, "Drive A: SPI2 SD ...", VGA_WHITE, VGA_BLACK);
    boot_wait_ms(180u, &skip, &go_ctrl);
    if (os_mount_sd()) {
      cfg_load();
      snprintf(buf, sizeof(buf), "OK (%lu MB)", (unsigned long)(sd_get_sector_count() / 2048u));
      vga_draw_str(140, 40, buf, VGA_GREEN, VGA_BLACK);
    } else {
      vga_draw_str(140, 40, "NONE", VGA_YELLOW, VGA_BLACK);
    }
    boot_wait_ms(350u, &skip, &go_ctrl);

    vga_draw_str(10, 54, "USB Host OTG_FS  ...", VGA_WHITE, VGA_BLACK);
    boot_wait_ms(500u, &skip, &go_ctrl);
    vga_draw_str(140, 54, (usb_kbd_connected() || usb_mouse_connected()) ? "HID OK" : "READY", VGA_GREEN, VGA_BLACK);
    boot_wait_ms(300u, &skip, &go_ctrl);

    vga_draw_str(10, 74, "A:\\> WIN.COM", VGA_YELLOW, VGA_BLACK);
    vga_draw_str(10, 222, "DEL/F10: Control Panel   SPACE: Skip", VGA_CYAN, VGA_BLACK);
    boot_wait_ms(750u, &skip, &go_ctrl);
  } else {
    os_mount_sd();
    cfg_load();
  }

  if (go_ctrl) {
    s_pane_app[0] = WAPP_CONTROL;
    s_tiled = false;
    s_focus = 0;
    return;
  }
  if (skip) return;

  vga_stipple_rect(0, 0, VGA_WIDTH, VGA_HEIGHT, VGA_BLUE, VGA_CYAN);
  vga_fill_rect(68, 32, 192, 140, VGA_BLACK);
  vga_fill_rect(64, 28, 192, 140, VGA_WHITE);
  vga_rect(64, 28, 192, 140, VGA_BLACK);
  boot_wait_ms(350u, &skip, &go_ctrl);

  for (int step = 24; step >= 0 && !skip && !go_ctrl; step--) {
    vga_fill_rect(66, 30, 188, 78, VGA_WHITE);
    int16_t d = (int16_t)(step * 2);
    draw_win_pane(122 - d, 40 - (d / 2), VGA_CYAN, VGA_BLUE);
    draw_win_pane(160 + d, 40 - (d / 2), VGA_CYAN, VGA_BLUE);
    draw_win_pane(122 - d, 70 + (d / 2), VGA_CYAN, VGA_BLUE);
    draw_win_pane(160 + d, 70 + (d / 2), VGA_CYAN, VGA_BLUE);
    vga_wait_vsync();
    boot_wait_ms(40u, &skip, &go_ctrl);
  }

  if (!skip && !go_ctrl) {

    const uint8_t pcols[4] = { VGA_BLUE, VGA_CYAN, VGA_YELLOW, VGA_CYAN };
    for (int pass = 0; pass < 2 && !skip && !go_ctrl; pass++) {
      for (int f = 0; f < 4 && !skip && !go_ctrl; f++) {
        draw_win_pane(122, 40, (f == 0) ? VGA_BLUE : VGA_CYAN, VGA_BLUE);
        draw_win_pane(160, 40, (f == 1) ? VGA_BLUE : VGA_CYAN, VGA_BLUE);
        draw_win_pane(122, 70, (f == 2) ? VGA_BLUE : VGA_CYAN, VGA_BLUE);
        draw_win_pane(160, 70, pcols[f], VGA_BLUE);
        vga_wait_vsync();
        boot_wait_ms(145u, &skip, &go_ctrl);
      }
    }
    draw_win_pane(122, 40, VGA_CYAN, VGA_BLUE);
    draw_win_pane(160, 40, VGA_CYAN, VGA_BLUE);
    draw_win_pane(122, 70, VGA_CYAN, VGA_BLUE);
    draw_win_pane(160, 70, VGA_CYAN, VGA_BLUE);
    boot_wait_ms(300u, &skip, &go_ctrl);

    static const char t1[] = "saeedosoft ver.1.1";
    static const char t2[] = "SAEEDOSOFT OS";
    for (int i = 0; t1[i] && !skip && !go_ctrl; i++) {
      vga_draw_char(106 + i * 6, 108, t1[i], VGA_BLACK, VGA_WHITE);
      boot_wait_ms(65u, &skip, &go_ctrl);
    }
    boot_wait_ms(220u, &skip, &go_ctrl);
    for (int i = 0; t2[i] && !skip && !go_ctrl; i++) {
      vga_draw_char(121 + i * 6, 122, t2[i], VGA_BLUE, VGA_WHITE);
      boot_wait_ms(60u, &skip, &go_ctrl);
    }
    boot_wait_ms(280u, &skip, &go_ctrl);
    vga_draw_str(90, 140, "STM32F401RE HAL-OS", VGA_BLACK, VGA_WHITE);
    boot_wait_ms(350u, &skip, &go_ctrl);

    vga_fill_rect(64, 182, 192, 12, VGA_BLUE);
    vga_draw_str(74, 184, "Starting Executive...", VGA_WHITE, VGA_BLUE);
    vga_fill_rect(64, 198, 192, 12, VGA_WHITE);
    vga_rect(64, 198, 192, 12, VGA_BLACK);
    for (int i = 0; i <= 184 && !skip && !go_ctrl; i += 4) {
      vga_fill_rect(67 + i, 201, 4, 6, VGA_BLUE);
      vga_wait_vsync();
      boot_wait_ms(38u, &skip, &go_ctrl);
    }
    boot_wait_ms(350u, &skip, &go_ctrl);

    if (!skip && !go_ctrl) {
      for (int y = 0; y < VGA_HEIGHT; y += 16) {
        vga_fill_rect(0, y, VGA_WIDTH, 16, VGA_CYAN);
        vga_wait_vsync();
        boot_wait_ms(30u, &skip, &go_ctrl);
      }
    }
  }

  if (go_ctrl) {
    s_pane_app[0] = WAPP_CONTROL;
    s_tiled = false;
    s_focus = 0;
  }
}

static void get_pane_rects(int pane, win_rect_t *outer, win_rect_t *client) {
  int16_t x = 0, w = 320;
  if (s_tiled) {
    w = 160;
    x = (pane == 0) ? 0 : 160;
  }
  outer->x = x;
  outer->y = 0;
  outer->w = w;
  outer->h = 208;

  client->x = x + 2;
  client->y = 14;
  client->w = w - 4;
  client->h = 208 - 16;
}

static void draw_window_frame(int pane, const win_rect_t *r) {
  wapp_id_t app = s_pane_app[pane];
  bool active = (pane == s_focus);

  vga_rect(r->x, r->y, r->w, r->h, VGA_BLACK);
  vga_rect(r->x + 1, r->y + 1, r->w - 2, r->h - 2, active ? VGA_BLUE : VGA_BLACK);

  uint8_t tbg = active ? VGA_BLUE : VGA_WHITE;
  uint8_t tfg = active ? VGA_WHITE : VGA_BLACK;
  vga_fill_rect(r->x + 2, r->y + 2, r->w - 4, 11, tbg);
  vga_hline(r->x + 2, r->y + 13, r->w - 4, VGA_BLACK);

  vga_fill_rect(r->x + 3, r->y + 3, 11, 9, VGA_WHITE);
  vga_rect(r->x + 3, r->y + 3, 11, 9, VGA_BLACK);
  vga_hline(r->x + 5, r->y + 5, 7, VGA_BLACK);
  vga_hline(r->x + 5, r->y + 7, 7, VGA_BLACK);
  vga_hline(r->x + 5, r->y + 9, 7, VGA_BLACK);

  const char *title = (app >= 0 && app < WAPP_COUNT) ? s_app_titles[app] : "Desktop";
  int maxc = (r->w - 42) / 6;
  int tlen = (int)strlen(title);
  if (tlen > maxc) tlen = maxc;
  int tx = r->x + (r->w - tlen * 6) / 2;
  vga_draw_str_n(tx, r->y + 4, title, maxc, tfg, tbg);

  int16_t zx = r->x + r->w - 13;
  int16_t ix = zx - 11;
  vga_fill_rect(ix, r->y + 3, 10, 9, VGA_WHITE);
  vga_rect(ix, r->y + 3, 10, 9, VGA_BLACK);
  vga_draw_char(ix + 2, r->y + 4, 'v', VGA_BLACK, 0xFFu);

  vga_fill_rect(zx, r->y + 3, 10, 9, VGA_WHITE);
  vga_rect(zx, r->y + 3, 10, 9, VGA_BLACK);
  vga_draw_char(zx + 2, r->y + 4, s_tiled ? '^' : '=', VGA_BLACK, 0xFFu);
}

static void draw_scrollbar_v(int16_t x, int16_t y, int16_t h, int pos, int total) {
  vga_stipple_rect(x, y, 10, h, VGA_WHITE, VGA_CYAN);
  vga_rect(x, y, 10, h, VGA_BLACK);
  vga_fill_rect(x, y, 10, 10, VGA_WHITE);
  vga_rect(x, y, 10, 10, VGA_BLACK);
  vga_draw_char(x + 2, y + 1, '^', VGA_BLACK, 0xFFu);
  vga_fill_rect(x, y + h - 10, 10, 10, VGA_WHITE);
  vga_rect(x, y + h - 10, 10, 10, VGA_BLACK);
  vga_draw_char(x + 2, y + h - 9, 'v', VGA_BLACK, 0xFFu);

  if (total > 1 && h > 30) {
    int16_t track = h - 22;
    int16_t ty = y + 11 + (int16_t)((pos * (track - 8)) / (total - 1));
    vga_fill_rect(x + 1, ty, 8, 8, VGA_WHITE);
    vga_rect(x + 1, ty, 8, 8, VGA_BLACK);
  }
}

static void draw_scrollbar_h(int16_t x, int16_t y, int16_t w) {
  vga_stipple_rect(x, y, w, 10, VGA_WHITE, VGA_CYAN);
  vga_rect(x, y, w, 10, VGA_BLACK);
  vga_fill_rect(x, y, 10, 10, VGA_WHITE);
  vga_rect(x, y, 10, 10, VGA_BLACK);
  vga_draw_char(x + 2, y + 1, '<', VGA_BLACK, 0xFFu);
  vga_fill_rect(x + w - 10, y, 10, 10, VGA_WHITE);
  vga_rect(x + w - 10, y, 10, 10, VGA_BLACK);
  vga_draw_char(x + w - 8, y + 1, '>', VGA_BLACK, 0xFFu);
  if (w > 34) {
    vga_fill_rect(x + 12, y + 1, 14, 8, VGA_WHITE);
    vga_rect(x + 12, y + 1, 14, 8, VGA_BLACK);
  }
}

static void draw_sys_menu_popup(void) {
  if (!s_sys_menu_open) return;
  win_rect_t outer, client;
  get_pane_rects(s_focus, &outer, &client);
  int16_t mx = outer.x + 3;
  int16_t my = 14;
  vga_fill_rect(mx, my, 100, 64, VGA_WHITE);
  vga_rect(mx, my, 100, 64, VGA_BLACK);
  vga_draw_str(mx + 6, my + 4,  "Zoom / Tile", VGA_BLACK, VGA_WHITE);
  vga_draw_str(mx + 6, my + 16, "Iconize", VGA_BLACK, VGA_WHITE);
  vga_draw_str(mx + 6, my + 28, "Close", VGA_BLACK, VGA_WHITE);
  vga_draw_str(mx + 6, my + 40, "About OS v1.1", VGA_BLUE, VGA_WHITE);
  vga_draw_str(mx + 6, my + 52, "Reboot PC", VGA_RED, VGA_WHITE);
}

static void draw_mini_icon(int16_t x, int16_t y, int idx) {

  vga_fill_rect(x, y, 16, 11, VGA_WHITE);
  vga_rect(x, y, 16, 11, VGA_BLACK);
  switch (idx) {
    case 0:
      vga_fill_rect(x + 4, y + 1, 8, 4, VGA_CYAN);
      vga_rect(x + 4, y + 1, 8, 4, VGA_BLACK);
      vga_fill_rect(x + 6, y + 7, 4, 3, VGA_BLACK);
      break;
    case 1:
      vga_circle(x + 8, y + 5, 4, VGA_BLACK);
      vga_line(x + 8, y + 5, x + 8, y + 2, VGA_BLACK);
      vga_line(x + 8, y + 5, x + 11, y + 5, VGA_RED);
      break;
    case 2:
      vga_hline(x + 2, y + 3, 12, VGA_BLACK);
      vga_pixel(x + 4, y + 6, VGA_BLACK); vga_pixel(x + 8, y + 6, VGA_BLACK); vga_pixel(x + 11, y + 6, VGA_BLACK);
      vga_pixel(x + 4, y + 8, VGA_BLACK); vga_pixel(x + 8, y + 8, VGA_BLACK); vga_pixel(x + 11, y + 8, VGA_BLUE);
      break;
    case 3:
      vga_fill_rect(x + 2, y + 2, 12, 7, VGA_GREEN);
      vga_fill_rect(x + 4, y + 3, 3, 2, VGA_WHITE);
      vga_fill_rect(x + 9, y + 6, 3, 2, VGA_RED);
      break;
    case 4:
      vga_hline(x + 3, y + 3, 10, VGA_BLACK);
      vga_hline(x + 3, y + 5, 10, VGA_BLUE);
      vga_hline(x + 3, y + 7, 8, VGA_BLACK);
      break;
    case 5:
      vga_line(x + 3, y + 8, x + 12, y + 2, VGA_BLUE);
      vga_pixel(x + 4, y + 3, VGA_RED);
      vga_pixel(x + 11, y + 8, VGA_MAGENTA);
      break;
    case 6:
      vga_fill_rect(x + 1, y + 1, 14, 9, VGA_BLACK);
      vga_draw_char(x + 3, y + 2, '>', VGA_WHITE, 0xFFu);
      vga_hline(x + 9, y + 8, 4, VGA_WHITE);
      break;
    case 7:
      vga_hline(x + 3, y + 3, 10, VGA_BLACK); vga_fill_rect(x + 5, y + 2, 3, 3, VGA_BLUE);
      vga_hline(x + 3, y + 7, 10, VGA_BLACK); vga_fill_rect(x + 9, y + 6, 3, 3, VGA_BLUE);
      break;
    case 8:
      for (int b = 0; b < 5; b++) {
        vga_fill_rect(x + 2 + b * 3, y + 4, 2, 3, w1_gpio_get((uint8_t)b) ? VGA_GREEN : VGA_RED);
      }
      break;
    case 9:
      vga_fill_rect(x + 1, y + 1, 14, 9, VGA_BLACK);
      vga_line(x + 2, y + 7, x + 5, y + 3, VGA_GREEN);
      vga_line(x + 5, y + 3, x + 9, y + 7, VGA_GREEN);
      vga_line(x + 9, y + 7, x + 13, y + 2, VGA_YELLOW);
      break;
    default:
      vga_fill_rect(x + 4, y + 2, 8, 7, VGA_BLUE);
      vga_hline(x + 2, y + 4, 12, VGA_BLACK);
      vga_hline(x + 2, y + 7, 12, VGA_BLACK);
      break;
  }
}

static void draw_dock_clock(void) {
  if (s_mouse_keys) {
    vga_fill_rect(275, 225, 43, 11, VGA_YELLOW);
    vga_draw_str(280, 227, "MKEY", VGA_BLACK, 0xFFu);
  } else {
    uint32_t sec = HAL_GetTick() / 1000u;
    char clk[10];
    snprintf(clk, sizeof(clk), "%02lu:%02lu", (unsigned long)((sec / 60u) % 100u), (unsigned long)(sec % 60u));
    vga_fill_rect(275, 225, 43, 11, VGA_WHITE);
    vga_rect(275, 225, 43, 11, VGA_BLACK);
    vga_draw_str(281, 227, clk, VGA_BLACK, VGA_WHITE);
  }
}

static void draw_icon_dock(void) {

  vga_stipple_rect(0, 208, VGA_WIDTH, 32, VGA_WHITE, desktop_bg());
  vga_hline(0, 208, VGA_WIDTH, VGA_BLACK);

  for (int i = 0; i < DOCK_COUNT; i++) {
    int16_t ix = 2 + i * 24;
    int16_t iy = 211;
    bool open = (s_pane_app[0] == i) || (s_tiled && s_pane_app[1] == i);
    bool focused = (s_pane_app[s_focus] == i);

    vga_fill_rect(ix, iy, 23, 26, open ? VGA_WHITE : VGA_CYAN);
    vga_rect(ix, iy, 23, 26, focused ? VGA_BLUE : VGA_BLACK);
    if (focused) vga_rect(ix + 1, iy + 1, 21, 24, VGA_BLUE);
    draw_mini_icon(ix + 3, iy + 3, i);
    vga_draw_str(ix + 3, iy + 16, s_dock_labels[i], VGA_BLACK, 0xFFu);
  }

  bool kbd = usb_kbd_connected();
  bool mse = usb_mouse_connected();
  vga_fill_rect(275, 211, 13, 11, kbd ? VGA_GREEN : VGA_RED);
  vga_draw_str(278, 213, "K", kbd ? VGA_BLACK : VGA_WHITE, 0xFFu);

  vga_fill_rect(290, 211, 13, 11, mse ? VGA_GREEN : VGA_RED);
  vga_draw_str(293, 213, "M", mse ? VGA_BLACK : VGA_WHITE, 0xFFu);

  vga_fill_rect(305, 211, 13, 11, s_sd_mounted ? VGA_GREEN : VGA_RED);
  vga_draw_str(308, 213, "S", s_sd_mounted ? VGA_BLACK : VGA_WHITE, 0xFFu);

  draw_dock_clock();
}

static void draw_bmp_viewer(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_BLACK);
  vga_fill_rect(r->x, r->y, r->w, 13, VGA_WHITE);
  vga_hline(r->x, r->y + 13, r->w, VGA_BLACK);
  vga_draw_str_n(r->x + 4, r->y + 2, s_bmp_path, (r->w - 8) / 6, VGA_BLUE, VGA_WHITE);

  if (!s_sd_mounted && !os_mount_sd()) {
    vga_draw_str(r->x + 8, r->y + 24, "No SD Card", VGA_RED, VGA_BLACK);
    return;
  }

  FIL f;
  if (f_open(&f, s_bmp_path, FA_READ) != FR_OK) {
    vga_draw_str(r->x + 8, r->y + 24, "Cannot open BMP", VGA_RED, VGA_BLACK);
    return;
  }

  uint8_t hdr[54];
  UINT br = 0;
  if (f_read(&f, hdr, 54, &br) != FR_OK || br < 54 || hdr[0] != 'B' || hdr[1] != 'M') {
    f_close(&f);
    vga_draw_str(r->x + 8, r->y + 24, "Invalid BMP header", VGA_RED, VGA_BLACK);
    return;
  }

  uint32_t data_off = (uint32_t)hdr[10] | ((uint32_t)hdr[11] << 8) |
                      ((uint32_t)hdr[12] << 16) | ((uint32_t)hdr[13] << 24);
  int32_t bmp_w = (int32_t)((uint32_t)hdr[18] | ((uint32_t)hdr[19] << 8) |
                            ((uint32_t)hdr[20] << 16) | ((uint32_t)hdr[21] << 24));
  int32_t bmp_h_raw = (int32_t)((uint32_t)hdr[22] | ((uint32_t)hdr[23] << 8) |
                                ((uint32_t)hdr[24] << 16) | ((uint32_t)hdr[25] << 24));
  uint16_t bpp = (uint16_t)hdr[28] | ((uint16_t)hdr[29] << 8);
  bool top_down = (bmp_h_raw < 0);
  int32_t bmp_h = top_down ? -bmp_h_raw : bmp_h_raw;

  if (bpp != 24u || bmp_w <= 0 || bmp_h <= 0 || bmp_w > 1024) {
    f_close(&f);
    snprintf(s_bmp_status, sizeof(s_bmp_status), "Need 24-bit BMP (%ubpp)", (unsigned)bpp);
    vga_draw_str_n(r->x + 8, r->y + 24, s_bmp_status, (r->w - 12) / 6, VGA_YELLOW, VGA_BLACK);
    return;
  }

  int16_t dst_w = r->w;
  int16_t dst_h = r->h - 14;
  uint32_t row_bytes = (uint32_t)((bmp_w * 3 + 3) & ~3);
  static uint8_t rowbuf[1024 * 3];

  static const uint8_t bayer[2][2] = { { 64u, 192u }, { 224u, 128u } };

  for (int16_t dy = 0; dy < dst_h; dy++) {
    int32_t sy = (int32_t)dy * bmp_h / dst_h;
    int32_t file_row = top_down ? sy : (bmp_h - 1 - sy);
    f_lseek(&f, data_off + (uint32_t)file_row * row_bytes);
    if (f_read(&f, rowbuf, (UINT)(bmp_w * 3), &br) != FR_OK) break;

    for (int16_t dx = 0; dx < dst_w; dx++) {
      int32_t sx = (int32_t)dx * bmp_w / dst_w;
      uint8_t b = rowbuf[sx * 3 + 0];
      uint8_t g = rowbuf[sx * 3 + 1];
      uint8_t rd = rowbuf[sx * 3 + 2];
      uint8_t thr = bayer[dy & 1][dx & 1];
      uint8_t col = (uint8_t)(((rd >= thr) ? 1u : 0u) |
                              ((g  >= thr) ? 2u : 0u) |
                              ((b  >= thr) ? 4u : 0u));
      vga_pixel(r->x + dx, r->y + 14 + dy, col);
    }
  }
  f_close(&f);
}

static void msdos_refresh(void) {
  static const struct { const char *name; int8_t app; } builtins[] = {
    { "CALC.EXE",    WAPP_CALC },
    { "CLOCK.EXE",   WAPP_CLOCK },
    { "COMMAND.COM", WAPP_CMD },
    { "CONTROL.EXE", WAPP_CONTROL },
    { "GPIO.EXE",    WAPP_GPIO },
    { "HALOS.EXE",   WAPP_HALOS },
    { "NOTEPAD.EXE", WAPP_NOTEPAD },
    { "PAINT.EXE",   WAPP_PAINT },
    { "REVERSI.EXE", WAPP_REVERSI },
    { "SENSORS.EXE", WAPP_SENSORS }
  };

  s_fm_count = 0;
  s_fm_sel = 0;
  s_fm_scroll = 0;

  if (strcmp(s_cwd, "/") == 0) {
    for (int i = 0; i < 10 && s_fm_count < FM_MAX_ENTRIES; i++) {
      strcpy(s_fm_list[s_fm_count].name, builtins[i].name);
      s_fm_list[s_fm_count].is_dir = false;
      s_fm_list[s_fm_count].size = 0;
      s_fm_list[s_fm_count].builtin_app = builtins[i].app;
      s_fm_count++;
    }
  } else {
    strcpy(s_fm_list[s_fm_count].name, "..");
    s_fm_list[s_fm_count].is_dir = true;
    s_fm_list[s_fm_count].size = 0;
    s_fm_list[s_fm_count].builtin_app = -1;
    s_fm_count++;
  }

  if (!s_sd_mounted) return;
  DIR dir;
  FILINFO fno;
  if (f_opendir(&dir, s_cwd) != FR_OK) return;

  while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0] && s_fm_count < FM_MAX_ENTRIES) {
    if (fno.fname[0] == '.') continue;
    snprintf(s_fm_list[s_fm_count].name, sizeof(s_fm_list[s_fm_count].name), "%.23s", fno.fname);
    s_fm_list[s_fm_count].is_dir = (fno.fattrib & AM_DIR) != 0;
    s_fm_list[s_fm_count].size = fno.fsize;
    s_fm_list[s_fm_count].builtin_app = -1;
    s_fm_count++;
  }
  f_closedir(&dir);
}

static void open_app_in_pane(wapp_id_t app, int target_pane) {
  if (app == WAPP_CALC) w1_calc_init();
  if (app == WAPP_PAINT) s_paint_canvas_dirty = true;
  if (target_pane == 1 && !s_tiled) s_tiled = true;
  int p = s_tiled ? (target_pane & 1) : 0;
  s_pane_app[p] = app;
  s_focus = p;
  s_sys_menu_open = false;
  s_need_redraw = true;
}

static void open_file_in_notepad(const char *path) {
  FIL f;
  if (f_open(&f, path, FA_READ) == FR_OK) {
    UINT br = 0;
    f_read(&f, s_edit_buf, EDIT_BUF_MAX - 1, &br);
    f_close(&f);
    s_edit_buf[br] = '\0';
    s_edit_len = (int)br;
  } else {
    s_edit_buf[0] = '\0';
    s_edit_len = 0;
  }
  s_edit_cur = 0;
  s_edit_scroll = 0;
  s_edit_dirty = false;
  snprintf(s_edit_path, sizeof(s_edit_path), "%.*s", (int)sizeof(s_edit_path) - 1, path);
  open_app_in_pane(WAPP_NOTEPAD, s_focus);
}

static void msdos_launch_selected(bool force_run, int target_pane) {
  if (s_fm_count <= 0 || s_fm_sel >= s_fm_count) return;
  fm_entry_t *e = &s_fm_list[s_fm_sel];

  if (e->builtin_app >= 0) {
    open_app_in_pane((wapp_id_t)e->builtin_app, target_pane);
    return;
  }

  if (e->is_dir) {
    if (strcmp(e->name, "..") == 0) {
      char *sl = strrchr(s_cwd, '/');
      if (sl && sl != s_cwd) *sl = '\0';
      else strcpy(s_cwd, "/");
    } else {
      char np[64];
      build_path(np, sizeof(np), e->name);
      snprintf(s_cwd, sizeof(s_cwd), "%.*s", (int)sizeof(s_cwd) - 1, np);
    }
    msdos_refresh();
    s_need_redraw = true;
    return;
  }

  char path[64];
  build_path(path, sizeof(path), e->name);
  if (has_ext_ci(e->name, ".BMP")) {
    snprintf(s_bmp_path, sizeof(s_bmp_path), "%.*s", (int)sizeof(s_bmp_path) - 1, path);
    open_app_in_pane(WAPP_BMP, target_pane);
    return;
  }
  if (force_run && has_ext_ci(e->name, ".BAS")) {
    if (basic_load_file(path)) basic_run();
    s_need_redraw = true;
    return;
  }
  open_file_in_notepad(path);
}

static void draw_msdos_exec(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);

  vga_fill_rect(r->x, r->y, r->w, 12, VGA_WHITE);
  vga_hline(r->x, r->y + 12, r->w, VGA_BLACK);
  vga_draw_str(r->x + 6,  r->y + 2, "File",    (s_msdos_menu == 0) ? VGA_BLUE : VGA_BLACK, VGA_WHITE);
  vga_draw_str(r->x + 42, r->y + 2, "View",    (s_msdos_menu == 1) ? VGA_BLUE : VGA_BLACK, VGA_WHITE);
  vga_draw_str(r->x + 78, r->y + 2, "Special", (s_msdos_menu == 2) ? VGA_BLUE : VGA_BLACK, VGA_WHITE);

  vga_fill_rect(r->x, r->y + 13, r->w, 17, VGA_WHITE);
  vga_hline(r->x, r->y + 30, r->w, VGA_BLACK);
  vga_fill_rect(r->x + 6, r->y + 15, 22, 12, VGA_WHITE);
  vga_rect(r->x + 6, r->y + 15, 22, 12, VGA_BLACK);
  vga_fill_rect(r->x + 9, r->y + 17, 16, 4, VGA_BLACK);
  vga_draw_str(r->x + 14, r->y + 19, "A", VGA_BLUE, VGA_WHITE);

  char hdr[36];
  snprintf(hdr, sizeof(hdr), "A:%.22s", s_cwd);
  vga_draw_str_n(r->x + 34, r->y + 17, hdr, (r->w - 38) / 6, VGA_BLACK, VGA_WHITE);

  int cols = (r->w >= 260) ? 2 : 1;
  int vis_rows = (r->h - 44) / 10;
  if (vis_rows < 1) vis_rows = 1;
  int vis_items = vis_rows * cols;
  if (s_fm_sel < s_fm_scroll) s_fm_scroll = s_fm_sel;
  if (s_fm_sel >= s_fm_scroll + vis_items) s_fm_scroll = s_fm_sel - vis_items + 1;

  int col_w = (r->w - 14) / cols;
  int maxc = (col_w - 6) / 6;
  for (int c = 0; c < cols; c++) {
    for (int row = 0; row < vis_rows; row++) {
      int idx = s_fm_scroll + c * vis_rows + row;
      if (idx >= s_fm_count) break;
      int16_t x = (int16_t)(r->x + 3 + c * col_w);
      int16_t y = (int16_t)(r->y + 32 + row * 10);
      bool sel = (idx == s_fm_sel);
      if (sel) vga_fill_rect(x, y, col_w - 2, 10, VGA_BLUE);
      char buf[36];
      if (s_fm_list[idx].builtin_app >= 0) {
        snprintf(buf, sizeof(buf), "%s", s_fm_list[idx].name);
      } else if (s_fm_list[idx].is_dir) {
        snprintf(buf, sizeof(buf), "[%s]", s_fm_list[idx].name);
      } else {
        snprintf(buf, sizeof(buf), "%-12s %4luK", s_fm_list[idx].name,
                 (unsigned long)((s_fm_list[idx].size + 1023u) / 1024u));
      }
      uint8_t fg = sel ? VGA_WHITE : (s_fm_list[idx].is_dir ? VGA_BLUE : VGA_BLACK);
      vga_draw_str_n(x + 2, y + 1, buf, maxc, fg, 0xFFu);
    }
  }

  draw_scrollbar_v(r->x + r->w - 10, r->y + 30, r->h - 40, s_fm_sel, s_fm_count);
  draw_scrollbar_h(r->x, r->y + r->h - 10, r->w - 10);
  vga_fill_rect(r->x + r->w - 10, r->y + r->h - 10, 10, 10, VGA_WHITE);
  vga_rect(r->x + r->w - 10, r->y + r->h - 10, 10, 10, VGA_BLACK);

  if (s_msdos_menu >= 0) {
    int16_t mx = r->x + ((s_msdos_menu == 0) ? 4 : ((s_msdos_menu == 1) ? 40 : 74));
    int16_t my = r->y + 13;
    static const char *const m_items[3][4] = {
      { "Run / Open", "New File", "Delete", "Mount A:" },
      { "Refresh", "Tile / Zoom", "HAL Monitor", "GPIO LEDs" },
      { "Control Panel", "DOS Prompt", "Paint", "Reboot" }
    };
    vga_fill_rect(mx, my, 92, 50, VGA_WHITE);
    vga_rect(mx, my, 92, 50, VGA_BLACK);
    for (int i = 0; i < 4; i++) {
      vga_draw_str(mx + 5, my + 3 + i * 12, m_items[s_msdos_menu][i], VGA_BLACK, VGA_WHITE);
    }
  }

  if (s_fm_prompt_active) {
    int16_t px = r->x + 8, pw = r->w - 20;
    vga_fill_rect(px, r->y + 60, pw, 40, VGA_BLUE);
    vga_rect(px, r->y + 60, pw, 40, VGA_WHITE);
    vga_draw_str_n(px + 6, r->y + 66, "New file:", (pw - 12) / 6, VGA_YELLOW, VGA_BLUE);
    vga_fill_rect(px + 6, r->y + 78, pw - 12, 12, VGA_WHITE);
    char inp[28];
    snprintf(inp, sizeof(inp), "%.20s_", s_fm_prompt_buf);
    vga_draw_str_n(px + 8, r->y + 80, inp, (pw - 16) / 6, VGA_BLACK, VGA_WHITE);
  }
}

static void term_scroll_up(void) {
  for (int r = 0; r < TERM_ROWS - 1; r++) {
    memcpy(s_term_lines[r], s_term_lines[r + 1], TERM_COLS + 1);
    s_term_colors[r] = s_term_colors[r + 1];
  }
  s_term_lines[TERM_ROWS - 1][0] = '\0';
  s_term_colors[TERM_ROWS - 1] = VGA_WHITE;
}

static void term_printf_color(uint8_t color, const char *s) {
  static int col = 0;
  while (*s) {
    char c = *s++;
    if (c == '\r') continue;
    if (c == '\n') {
      s_term_lines[TERM_ROWS - 1][col] = '\0';
      term_scroll_up();
      col = 0;
    } else {
      if (col >= TERM_COLS) {
        s_term_lines[TERM_ROWS - 1][TERM_COLS] = '\0';
        term_scroll_up();
        col = 0;
      }
      s_term_lines[TERM_ROWS - 1][col++] = c;
      s_term_lines[TERM_ROWS - 1][col] = '\0';
      s_term_colors[TERM_ROWS - 1] = color;
    }
  }
  s_need_redraw = true;
}

static void term_print(const char *s) {
  term_printf_color(VGA_WHITE, s);
}

static void term_clear(void) {
  for (int r = 0; r < TERM_ROWS; r++) {
    s_term_lines[r][0] = '\0';
    s_term_colors[r] = VGA_WHITE;
  }
}

static void draw_cmd_prompt(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_BLACK);
  int vis = (r->h - 14) / 9;
  if (vis > TERM_ROWS) vis = TERM_ROWS;
  int start = TERM_ROWS - vis;
  int maxc = (r->w - 6) / 6;

  for (int i = 0; i < vis; i++) {
    int idx = start + i;
    if (s_term_lines[idx][0]) {
      vga_draw_str_n(r->x + 3, r->y + 2 + i * 9, s_term_lines[idx], maxc, s_term_colors[idx], VGA_BLACK);
    }
  }
  int py = r->y + r->h - 10;
  vga_hline(r->x, py - 2, r->w, VGA_BLUE);
  char prompt[80];
  snprintf(prompt, sizeof(prompt), "A:%.12s>%.40s_", s_cwd, s_term_in);
  vga_draw_str_n(r->x + 3, py, prompt, maxc, VGA_YELLOW, VGA_BLACK);
}

static void exec_cmd(const char *raw) {
  char line[64];
  snprintf(line, sizeof(line), "%s", raw);
  char *p = line;
  while (*p == ' ') p++;
  if (*p == '\0') return;

  if (isdigit((unsigned char)*p)) {
    int num = atoi(p);
    while (isdigit((unsigned char)*p)) p++;
    if (!basic_set_line(num, p)) term_printf_color(VGA_RED, "BASIC MEMORY FULL\n");
    return;
  }

  char *arg = p;
  while (*arg && *arg != ' ') arg++;
  if (*arg == ' ') { *arg++ = '\0'; while (*arg == ' ') arg++; }

  if (strcasecmp(p, "help") == 0) {
    term_printf_color(VGA_CYAN, "DOS  : dir cd type mkdir del write edit bmp mount free format\n");
    term_printf_color(VGA_CYAN, "BASIC: <num> <stmt>, list, run, new, demo, load, save\n");
    term_printf_color(VGA_CYAN, "Apps : clock calc reversi paint control gpio sensors i2c oled halos\n");
  } else if (strcasecmp(p, "ver") == 0) {
    term_printf_color(VGA_GREEN, "SAEEDOSOFT OS v1.1 [STM32F401RE 84MHz]\n");
  } else if (strcasecmp(p, "cls") == 0 || strcasecmp(p, "clear") == 0) {
    term_clear();
  } else if (strcasecmp(p, "clock") == 0) { open_app_in_pane(WAPP_CLOCK, s_focus); }
  else if (strcasecmp(p, "calc") == 0)    { open_app_in_pane(WAPP_CALC, s_focus); }
  else if (strcasecmp(p, "reversi") == 0) { open_app_in_pane(WAPP_REVERSI, s_focus); }
  else if (strcasecmp(p, "paint") == 0)   { open_app_in_pane(WAPP_PAINT, s_focus); }
  else if (strcasecmp(p, "control") == 0) { open_app_in_pane(WAPP_CONTROL, s_focus); }
  else if (strcasecmp(p, "gpio") == 0) {
    if (*arg >= '1' && *arg <= '5') {
      uint8_t ch = (uint8_t)(*arg - '1');
      char *v = arg + 1;
      while (*v == ' ') v++;
      if (*v == '1' || *v == '0') w1_gpio_set(ch, *v == '1');
      else w1_gpio_set(ch, !w1_gpio_get(ch));
      term_printf_color(VGA_GREEN, "GPIO updated\n");
    } else {
      open_app_in_pane(WAPP_GPIO, s_focus);
    }
  } else if (strcasecmp(p, "halos") == 0 || strcasecmp(p, "hal") == 0) {
    open_app_in_pane(WAPP_HALOS, s_focus);
  } else if (strcasecmp(p, "sensors") == 0 || strcasecmp(p, "sns") == 0) {
    const bm_sensor_data_t *sd = bm_sensors_get();
    char sb[64];
    snprintf(sb, sizeof(sb), "MCU=%d.%dC VDD=%umV A2=%umV A3=%umV\n",
             sd->mcu_temp_dc / 10, abs(sd->mcu_temp_dc) % 10,
             (unsigned)sd->vdda_mv, (unsigned)sd->a2_mv, (unsigned)sd->a3_mv);
    term_printf_color(VGA_CYAN, sb);
    if (sd->flags.bits.sht_ok) {
      snprintf(sb, sizeof(sb), "SHT3x: %d.%dC RH=%u.%u%%\n",
               sd->sht_temp_dc / 10, abs(sd->sht_temp_dc) % 10,
               (unsigned)(sd->sht_rh_dp / 10u), (unsigned)(sd->sht_rh_dp % 10u));
      term_printf_color(VGA_GREEN, sb);
    }
    if (sd->flags.bits.bmp_ok) {
      snprintf(sb, sizeof(sb), "BMP280: %d.%dC P=%luPa Alt=%dm\n",
               sd->bmp_temp_dc / 10, abs(sd->bmp_temp_dc) % 10,
               (unsigned long)sd->bmp_press_pa, (int)sd->bmp_alt_m);
      term_printf_color(VGA_GREEN, sb);
    }
    open_app_in_pane(WAPP_SENSORS, s_focus);
  } else if (strcasecmp(p, "i2c") == 0) {
    bm_sensors_rescan();
    bm_oled_init();
    const bm_sensor_data_t *sd = bm_sensors_get();
    char sb[48];
    snprintf(sb, sizeof(sb), "I2C1 scan (%u devices):", (unsigned)sd->i2c_count);
    term_printf_color(VGA_YELLOW, sb);
    for (uint8_t i = 0; i < sd->i2c_count; i++) {
      snprintf(sb, sizeof(sb), " 0x%02X", (unsigned)sd->i2c_addrs[i]);
      term_printf_color(VGA_GREEN, sb);
    }
    term_print("\n");
  } else if (strcasecmp(p, "oled") == 0) {
    bm_oled_next_page();
    char sb[24];
    snprintf(sb, sizeof(sb), "OLED page %u/3\n", (unsigned)(bm_oled_get_page() + 1u));
    term_printf_color(VGA_GREEN, sb);
  } else if (strcasecmp(p, "bmp") == 0 && *arg) {
    build_path(s_bmp_path, sizeof(s_bmp_path), arg);
    open_app_in_pane(WAPP_BMP, s_focus);
  } else if (strcasecmp(p, "win") == 0)     { open_app_in_pane(WAPP_MSDOS, s_focus); }
  else if (strcasecmp(p, "reboot") == 0)  { NVIC_SystemReset(); }
  else if (strcasecmp(p, "mount") == 0) {
    if (os_mount_sd()) { msdos_refresh(); term_printf_color(VGA_GREEN, "Drive A: mounted\n"); }
    else term_printf_color(VGA_RED, "Mount failed\n");
  } else if (strcasecmp(p, "format") == 0) {
    if (strcmp(arg, "YES") != 0) {
      term_printf_color(VGA_YELLOW, "ERASES ALL DATA! Type: format YES\n");
      return;
    }
    term_printf_color(VGA_YELLOW, "Formatting Drive A:...\n");
    f_mount(NULL, "", 0);
    s_sd_mounted = false;
    FRESULT res = f_mkfs("", FM_ANY, 0, s_edit_buf, 1024);
    if (res == FR_OK && os_mount_sd()) { msdos_refresh(); term_printf_color(VGA_GREEN, "Format OK!\n"); }
    else term_printf_color(VGA_RED, "Format failed\n");
  } else if (strcasecmp(p, "ls") == 0 || strcasecmp(p, "dir") == 0) {
    if (!s_sd_mounted && !os_mount_sd()) { term_printf_color(VGA_RED, "No SD\n"); return; }
    DIR dir; FILINFO fno;
    if (f_opendir(&dir, *arg ? arg : s_cwd) != FR_OK) { term_printf_color(VGA_RED, "Err\n"); return; }
    while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
      char b[56];
      if (fno.fattrib & AM_DIR) {
        snprintf(b, sizeof(b), " <DIR>  %.40s\n", fno.fname);
        term_printf_color(VGA_YELLOW, b);
      } else {
        snprintf(b, sizeof(b), " %6lu %.40s\n", (unsigned long)fno.fsize, fno.fname);
        term_print(b);
      }
    }
    f_closedir(&dir);
  } else if (strcasecmp(p, "cd") == 0) {
    if (!s_sd_mounted) return;
    if (!*arg || strcmp(arg, "/") == 0) strcpy(s_cwd, "/");
    else if (strcmp(arg, "..") == 0) {
      char *sl = strrchr(s_cwd, '/');
      if (sl && sl != s_cwd) *sl = '\0'; else strcpy(s_cwd, "/");
    } else {
      char np[64]; build_path(np, sizeof(np), arg);
      DIR d;
      if (f_opendir(&d, np) == FR_OK) { f_closedir(&d); snprintf(s_cwd, sizeof(s_cwd), "%.*s", (int)sizeof(s_cwd)-1, np); }
      else term_printf_color(VGA_RED, "Not found\n");
    }
  } else if (strcasecmp(p, "cat") == 0 || strcasecmp(p, "type") == 0) {
    if (!s_sd_mounted || !*arg) return;
    char path[64]; build_path(path, sizeof(path), arg);
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) { term_printf_color(VGA_RED, "Open fail\n"); return; }
    char buf[128]; UINT br = 0;
    while (f_read(&f, buf, sizeof(buf) - 1, &br) == FR_OK && br > 0) { buf[br] = '\0'; term_print(buf); }
    f_close(&f); term_print("\n");
  } else if (strcasecmp(p, "write") == 0) {
    if (!s_sd_mounted || !*arg) return;
    char *txt = arg; while (*txt && *txt != ' ') txt++;
    if (*txt == ' ') *txt++ = '\0';
    char path[64]; build_path(path, sizeof(path), arg);
    FIL f;
    if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
      UINT bw = 0; f_write(&f, txt, (UINT)strlen(txt), &bw); f_write(&f, "\n", 1, &bw); f_close(&f);
      msdos_refresh();
      term_printf_color(VGA_GREEN, "Saved\n");
    }
  } else if (strcasecmp(p, "mkdir") == 0) {
    if (!s_sd_mounted || !*arg) return;
    char path[64]; build_path(path, sizeof(path), arg);
    if (f_mkdir(path) == FR_OK) { msdos_refresh(); term_printf_color(VGA_GREEN, "Created\n"); }
  } else if (strcasecmp(p, "rm") == 0 || strcasecmp(p, "del") == 0) {
    if (!s_sd_mounted || !*arg) return;
    char path[64]; build_path(path, sizeof(path), arg);
    if (f_unlink(path) == FR_OK) { msdos_refresh(); term_printf_color(VGA_GREEN, "Deleted\n"); }
  } else if (strcasecmp(p, "free") == 0) {
    if (!s_sd_mounted) return;
    FATFS *fp; DWORD fc = 0;
    if (f_getfree("", &fc, &fp) == FR_OK) {
      char b[50];
      snprintf(b, sizeof(b), "Free: %lu KB / %lu KB\n",
               (unsigned long)((fc * fp->csize) / 2u),
               (unsigned long)(((fp->n_fatent - 2u) * fp->csize) / 2u));
      term_printf_color(VGA_GREEN, b);
    }
  } else if (strcasecmp(p, "edit") == 0) {
    char path[64];
    if (*arg) build_path(path, sizeof(path), arg); else strcpy(path, "/NEW.TXT");
    open_file_in_notepad(path);
  } else if (strcasecmp(p, "new") == 0) { basic_clear(); term_printf_color(VGA_GREEN, "OK\n"); }
  else if (strcasecmp(p, "list") == 0) { basic_list(); }
  else if (strcasecmp(p, "demo") == 0) { basic_load_demo(); basic_run(); s_need_redraw = true; }
  else if (strcasecmp(p, "load") == 0) {
    char path[64]; build_path(path, sizeof(path), arg);
    if (basic_load_file(path)) term_printf_color(VGA_GREEN, "Loaded\n");
  } else if (strcasecmp(p, "save") == 0) {
    char path[64]; build_path(path, sizeof(path), arg);
    if (basic_save_file(path)) { msdos_refresh(); term_printf_color(VGA_GREEN, "Saved\n"); }
  } else if (strcasecmp(p, "run") == 0) {
    if (*arg) {
      char path[64]; build_path(path, sizeof(path), arg);
      if (!basic_load_file(path)) { term_printf_color(VGA_RED, "Not found\n"); return; }
    }
    basic_run(); s_need_redraw = true;
  } else {
    term_printf_color(VGA_RED, "Bad command or file name\n");
  }
}

static void ed_get_cursor_rc(int *out_row, int *out_col) {
  int r = 0, c = 0;
  for (int i = 0; i < s_edit_cur && i < s_edit_len; i++) {
    if (s_edit_buf[i] == '\n') { r++; c = 0; } else c++;
  }
  *out_row = r; *out_col = c;
}

static void ed_move_to_rc(int target_r, int target_c) {
  if (target_r < 0) target_r = 0;
  if (target_c < 0) target_c = 0;
  int r = 0, c = 0, i = 0;
  while (i < s_edit_len) {
    if (r == target_r && (c == target_c || s_edit_buf[i] == '\n')) break;
    if (s_edit_buf[i] == '\n') { if (r == target_r) break; r++; c = 0; }
    else c++;
    i++;
  }
  s_edit_cur = i;
}

static void ed_save(void) {
  if (!s_sd_mounted && !os_mount_sd()) return;
  FIL f;
  if (f_open(&f, s_edit_path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
    UINT bw = 0;
    f_write(&f, s_edit_buf, (UINT)s_edit_len, &bw);
    f_close(&f);
    s_edit_dirty = false;
    msdos_refresh();
  }
}

static void draw_notepad(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);
  vga_fill_rect(r->x, r->y, r->w, 12, VGA_WHITE);
  vga_hline(r->x, r->y + 12, r->w, VGA_BLACK);
  vga_draw_str(r->x + 4, r->y + 2, "Save  Run  New", VGA_BLACK, VGA_WHITE);

  char hdr[28];
  snprintf(hdr, sizeof(hdr), "%.20s%s", s_edit_path, s_edit_dirty ? "*" : "");
  int hmax = (r->w - 102) / 6;
  if (hmax > 0) vga_draw_str_n(r->x + 98, r->y + 2, hdr, hmax, VGA_BLUE, VGA_WHITE);

  int cur_r = 0, cur_c = 0;
  ed_get_cursor_rc(&cur_r, &cur_c);
  int vis_rows = (r->h - 16) / 9;
  int vis_cols = (r->w - 16) / 6;
  if (cur_r < s_edit_scroll) s_edit_scroll = cur_r;
  if (cur_r >= s_edit_scroll + vis_rows) s_edit_scroll = cur_r - vis_rows + 1;

  int row = 0, col = 0;
  for (int i = 0; i <= s_edit_len; i++) {
    if (row >= s_edit_scroll && row < s_edit_scroll + vis_rows) {
      int sr = row - s_edit_scroll;
      int16_t y = (int16_t)(r->y + 15 + sr * 9);
      if (i == s_edit_cur && col < vis_cols) {
        vga_fill_rect(r->x + 3 + col * 6, y, 6, 8, VGA_BLUE);
      }
      if (i < s_edit_len && s_edit_buf[i] != '\n' && col < vis_cols) {
        vga_draw_char(r->x + 3 + col * 6, y, s_edit_buf[i],
                      (i == s_edit_cur) ? VGA_WHITE : VGA_BLACK, 0xFFu);
      }
    }
    if (i < s_edit_len) {
      if (s_edit_buf[i] == '\n') { row++; col = 0; } else col++;
    }
  }
  draw_scrollbar_v(r->x + r->w - 10, r->y + 13, r->h - 13, cur_r, row + 1);
}

static void draw_paint_win(const win_rect_t *r) {
  int16_t bar_h = (r->w < 210) ? 26 : 15;
  if (s_paint_canvas_dirty) {
    vga_fill_rect(r->x, r->y + bar_h, r->w, r->h - bar_h, VGA_WHITE);
    s_paint_canvas_dirty = false;
  }
  vga_fill_rect(r->x, r->y, r->w, bar_h, VGA_BLUE);
  for (uint8_t c = 0; c < 8; c++) {
    int16_t sx = r->x + 3 + c * 11;
    vga_fill_rect(sx, r->y + 2, 10, 10, c);
    vga_rect(sx, r->y + 2, 10, 10, (c == s_paint_color) ? VGA_YELLOW : VGA_WHITE);
  }
  const uint8_t sizes[3] = { 1, 2, 4 };
  const char *slabels[3] = { "1", "2", "4" };
  for (int i = 0; i < 3; i++) {
    int16_t bx = r->x + 95 + i * 12;
    vga_fill_rect(bx, r->y + 2, 11, 10, (s_paint_size == sizes[i]) ? VGA_YELLOW : VGA_WHITE);
    vga_draw_str(bx + 2, r->y + 3, slabels[i], VGA_BLACK, 0xFFu);
  }

  int16_t cx = (r->w < 210) ? (r->x + 3)  : (r->x + 136);
  int16_t cy = (r->w < 210) ? (r->y + 14) : (r->y + 2);
  vga_fill_rect(cx, cy, 26, 10, VGA_RED);       vga_draw_str(cx + 3, cy + 1, "Clr", VGA_WHITE, 0xFFu);
  vga_fill_rect(cx + 29, cy, 32, 10, VGA_GREEN); vga_draw_str(cx + 32, cy + 1, "Sav", VGA_BLACK, 0xFFu);
  vga_draw_str_n(cx + 65, cy + 1, s_paint_msg, (r->x + r->w - (cx + 68)) / 6, VGA_WHITE, VGA_BLUE);
}

static void paint_save_bmp(const win_rect_t *r) {
  if (!s_sd_mounted && !os_mount_sd()) {
    snprintf(s_paint_msg, sizeof(s_paint_msg), "No SD");
    return;
  }
  int16_t bar_h = (r->w < 210) ? 26 : 15;
  char path[24];
  snprintf(path, sizeof(path), "/WIN%03d.BMP", s_paint_save_idx++);
  FIL f;
  if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
    snprintf(s_paint_msg, sizeof(s_paint_msg), "Err");
    return;
  }
  int w = r->w;
  int h = r->h - bar_h;
  int row_stride = (w * 3 + 3) & ~3;
  uint32_t img_size = (uint32_t)row_stride * (uint32_t)h;
  uint8_t hdr[54] = {
    'B','M', 0,0,0,0, 0,0, 0,0, 54,0,0,0,
    40,0,0,0, 0,0,0,0, 0,0,0,0, 1,0, 24,0,
    0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0
  };
  uint32_t fsize = 54u + img_size;
  memcpy(&hdr[2], &fsize, 4);
  memcpy(&hdr[18], &w, 4);
  memcpy(&hdr[22], &h, 4);
  memcpy(&hdr[34], &img_size, 4);
  UINT bw = 0;
  f_write(&f, hdr, 54, &bw);

  uint8_t rowbuf[320 * 3 + 4];
  memset(rowbuf, 0, sizeof(rowbuf));
  for (int y = h - 1; y >= 0; y--) {
    int16_t sy = (int16_t)(r->y + bar_h + y);
    for (int x = 0; x < w; x++) {
      uint8_t c = vga_get_pixel((int16_t)(r->x + x), sy);
      rowbuf[x * 3 + 0] = (c & 4u) ? 255u : 0u;
      rowbuf[x * 3 + 1] = (c & 2u) ? 255u : 0u;
      rowbuf[x * 3 + 2] = (c & 1u) ? 255u : 0u;
    }
    f_write(&f, rowbuf, (UINT)row_stride, &bw);
  }
  f_close(&f);
  msdos_refresh();
  snprintf(s_paint_msg, sizeof(s_paint_msg), "Saved %.12s", path);
}

static void draw_control_panel(const win_rect_t *r) {
  static const char *tname[4] = { "Win101 Cyan", "Win101 Blue", "Black", "Green" };
  static const char *sname[3] = { "1x", "2x", "3x" };

  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);
  const char *lbl[5] = { "Desktop :", "Mouse   :", "Boot    :", "Drive A :", "Format  :" };
  char val[5][24];
  snprintf(val[0], sizeof(val[0]), "<%s>", tname[s_cfg.theme & 3u]);
  snprintf(val[1], sizeof(val[1]), "<%s>", sname[(s_cfg.mouse_spd - 1u) % 3u]);
  snprintf(val[2], sizeof(val[2]), "<%s>", s_cfg.fast_boot ? "Fast" : "Splash");
  if (s_sd_mounted) snprintf(val[3], sizeof(val[3]), "%luMB", (unsigned long)(sd_get_sector_count() / 2048u));
  else snprintf(val[3], sizeof(val[3]), "[Mount]");
  snprintf(val[4], sizeof(val[4]), s_ctl_confirm_fmt ? "[CONFIRM!]" : "[FAT32]");

  int maxc = (r->w - 64) / 6;
  for (int i = 0; i < 5; i++) {
    int16_t y = (int16_t)(r->y + 8 + i * 22);
    bool sel = (i == s_ctl_sel);
    if (sel) vga_fill_rect(r->x + 4, y - 2, r->w - 8, 13, VGA_BLUE);
    vga_draw_str(r->x + 6, y, lbl[i], sel ? VGA_WHITE : VGA_BLACK, 0xFFu);
    vga_draw_str_n(r->x + 62, y, val[i], maxc,
                   (i == 4 && s_ctl_confirm_fmt) ? VGA_RED : (sel ? VGA_YELLOW : VGA_BLUE), 0xFFu);
  }

  vga_fill_rect(r->x + 8, r->y + 124, 62, 16, VGA_GREEN);
  vga_rect(r->x + 8, r->y + 124, 62, 16, VGA_BLACK);
  vga_draw_str(r->x + 14, r->y + 128, "Save SD", VGA_BLACK, 0xFFu);

  vga_fill_rect(r->x + 78, r->y + 124, 62, 16, VGA_YELLOW);
  vga_rect(r->x + 78, r->y + 124, 62, 16, VGA_BLACK);
  vga_draw_str(r->x + 84, r->y + 128, "Default", VGA_BLACK, 0xFFu);

  vga_draw_str_n(r->x + 8, r->y + 150, s_ctl_msg, (r->w - 14) / 6, VGA_BLUE, VGA_WHITE);
}

static void ctl_activate(int row, int dir) {
  if (row != 4) s_ctl_confirm_fmt = false;
  if (row == 0) s_cfg.theme = (uint8_t)((s_cfg.theme + 4 + dir) % 4);
  else if (row == 1) {
    int sp = (int)s_cfg.mouse_spd + dir;
    if (sp < 1) sp = 3;
    if (sp > 3) sp = 1;
    s_cfg.mouse_spd = (uint8_t)sp; cfg_apply();
  } else if (row == 2) s_cfg.fast_boot ^= 1u;
  else if (row == 3) {
    if (os_mount_sd()) { msdos_refresh(); snprintf(s_ctl_msg, sizeof(s_ctl_msg), "SD Mounted OK"); }
    else snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Mount failed");
  } else if (row == 4) {
    if (!s_ctl_confirm_fmt) {
      s_ctl_confirm_fmt = true;
      snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Click again to ERASE!");
    } else {
      s_ctl_confirm_fmt = false;
      f_mount(NULL, "", 0);
      s_sd_mounted = false;
      if (f_mkfs("", FM_ANY, 0, s_edit_buf, 1024) == FR_OK && os_mount_sd()) {
        msdos_refresh();
        snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Formatted FAT32!");
      } else {
        snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Format failed");
      }
    }
  }
  s_need_redraw = true;
}

static void redraw_pane(int pane) {
  win_rect_t outer, client;
  get_pane_rects(pane, &outer, &client);
  draw_window_frame(pane, &outer);

  switch (s_pane_app[pane]) {
    case WAPP_MSDOS:   draw_msdos_exec(&client); break;
    case WAPP_CLOCK:   w1_clock_draw(&client); break;
    case WAPP_CALC:    w1_calc_draw(&client); break;
    case WAPP_REVERSI: w1_reversi_draw(&client); break;
    case WAPP_NOTEPAD: draw_notepad(&client); break;
    case WAPP_PAINT:   draw_paint_win(&client); break;
    case WAPP_CMD:     draw_cmd_prompt(&client); break;
    case WAPP_CONTROL: draw_control_panel(&client); break;
    case WAPP_GPIO:    w1_gpio_draw(&client); break;
    case WAPP_SENSORS: w1_sensors_draw(&client); break;
    case WAPP_HALOS:   w1_halos_draw(&client, s_sd_mounted, sd_get_sector_count() / 2048u); break;
    case WAPP_BMP:     draw_bmp_viewer(&client); break;
    default:           vga_fill_rect(client.x, client.y, client.w, client.h, desktop_bg()); break;
  }
}

void os_init(void) {
  basic_init(term_print);
  term_clear();
  w1_calc_init();
  w1_reversi_init();

  draw_win101_boot();
  msdos_refresh();

  {
    const bm_sensor_data_t *sd = bm_sensors_get();
    char sdbg[96];
    snprintf(sdbg, sizeof(sdbg), "[BM] ADC OK (MCU=%d.%dC VDD=%umV) I2C=%u BMP=%u SHT=%u OLED=%u\r\n",
             sd->mcu_temp_dc / 10, abs(sd->mcu_temp_dc) % 10, (unsigned)sd->vdda_mv,
             (unsigned)sd->i2c_count, (unsigned)sd->flags.bits.bmp_ok,
             (unsigned)sd->flags.bits.sht_ok, (unsigned)sd->flags.bits.oled_ok);
    debug_print(sdbg);
  }

  term_printf_color(VGA_CYAN, "SAEEDOSOFT OS v1.1 Command Prompt\n");
  if (s_sd_mounted) {
    term_printf_color(VGA_GREEN, "Drive A: SD mounted\n");
    char dbg[80];
    snprintf(dbg, sizeof(dbg), "[SD] Mounted OK: type=%d sectors=%lu (%lu MB)\r\n",
             (int)sd_get_type(), (unsigned long)sd_get_sector_count(),
             (unsigned long)(sd_get_sector_count() / 2048u));
    debug_print(dbg);
  } else {
    term_printf_color(VGA_YELLOW, "Drive A: No SD card\n");
    debug_print("[SD] Not detected / mount failed\r\n");
  }
  term_print("Type 'help' or 'demo'.\n");
  s_need_redraw = true;
}

static uint32_t s_last_i2c_frame = 0xFFFFFFFFu;

void os_run_tick(void) {
  usb_input_task();

  if (vga_in_vblank()) {
    uint32_t f = vga_get_frame_count();
    if (f != s_last_i2c_frame) {
      s_last_i2c_frame = f;
      if (!bm_sensors_poll()) {
        bm_oled_step();
      }
    }
  }

  w1_sensors_step();
  w1_gpio_step();

  mouse_state_t ms;
  usb_mouse_get_state(&ms);
  vga_set_cursor(ms.x, ms.y, true);

  uint32_t sec = HAL_GetTick() / 1000u;
  uint8_t gpio_bits = (uint8_t)((w1_gpio_get(0) ? 16 : 0) | (w1_gpio_get(1) ? 32 : 0) |
                                (w1_gpio_get(2) ? 64 : 0) | (w1_gpio_get(3) ? 128 : 0));
  uint8_t hw = (uint8_t)((usb_kbd_connected() ? 1 : 0) | (usb_mouse_connected() ? 2 : 0) |
                         (s_sd_mounted ? 4 : 0) | (s_mouse_keys ? 8 : 0) | gpio_bits);

  if (sec != s_last_sec || hw != s_last_hw) {
    bool sec_chg = (sec != s_last_sec);
    bool hw_chg = (hw != s_last_hw);
    s_last_sec = sec;
    s_last_hw = hw;
    if (hw_chg) draw_icon_dock();
    else draw_dock_clock();
    if (sec_chg) {
      if (s_pane_app[0] == WAPP_CLOCK || s_pane_app[0] == WAPP_HALOS || s_pane_app[0] == WAPP_SENSORS) redraw_pane(0);
      if (s_tiled && (s_pane_app[1] == WAPP_CLOCK || s_pane_app[1] == WAPP_HALOS || s_pane_app[1] == WAPP_SENSORS)) redraw_pane(1);
    }
    if (gpio_bits != 0 || s_pane_app[0] == WAPP_GPIO || (s_tiled && s_pane_app[1] == WAPP_GPIO)) {
      if (s_pane_app[0] == WAPP_GPIO) redraw_pane(0);
      if (s_tiled && s_pane_app[1] == WAPP_GPIO) redraw_pane(1);
    }
    draw_sys_menu_popup();
  }

  mouse_event_t ev;
  while (usb_mouse_pop_event(&ev)) {
    if (!ev.pressed) continue;

    if (ev.y >= 208) {
      int idx = (ev.x - 2) / 24;
      if (idx >= 0 && idx < DOCK_COUNT && ev.x >= 2 && ev.x < 2 + DOCK_COUNT * 24) {
        int tp = (ev.button & 0x02u) ? 1 : s_focus;
        open_app_in_pane((wapp_id_t)idx, tp);
      }
      continue;
    }

    if (s_sys_menu_open) {
      win_rect_t outer, client;
      get_pane_rects(s_focus, &outer, &client);
      int16_t mx = outer.x + 3;
      if (ev.x >= mx && ev.x <= mx + 100 && ev.y >= 14 && ev.y <= 78) {
        int item = (ev.y - 16) / 12;
        s_sys_menu_open = false;
        if (item == 0) {
          if (s_tiled) { s_pane_app[0] = s_pane_app[s_focus]; s_tiled = false; s_focus = 0; }
          else { s_tiled = true; if (s_pane_app[1] == s_pane_app[0]) s_pane_app[1] = WAPP_CLOCK; }
        } else if (item == 1 || item == 2) {
          s_pane_app[s_focus] = WAPP_NONE;
        } else if (item == 3) {
          open_app_in_pane(WAPP_HALOS, s_focus);
        } else if (item == 4) {
          NVIC_SystemReset();
        }
        s_paint_canvas_dirty = true;
        s_need_redraw = true;
        continue;
      }
      s_sys_menu_open = false;
      s_need_redraw = true;
    }

    int pane = (s_tiled && ev.x >= 160) ? 1 : 0;
    if (pane != s_focus) {
      s_focus = pane;
      s_need_redraw = true;
    }

    win_rect_t outer, client;
    get_pane_rects(pane, &outer, &client);

    if (ev.y < 14) {
      if (ev.x >= outer.x + 3 && ev.x <= outer.x + 14) {
        s_sys_menu_open = !s_sys_menu_open;
        s_need_redraw = true;
      } else if (ev.x >= outer.x + outer.w - 13) {
        if (s_tiled) { s_pane_app[0] = s_pane_app[pane]; s_tiled = false; s_focus = 0; }
        else { s_tiled = true; if (s_pane_app[1] == s_pane_app[0]) s_pane_app[1] = WAPP_CLOCK; }
        s_paint_canvas_dirty = true;
        s_need_redraw = true;
      } else if (ev.x >= outer.x + outer.w - 24) {
        s_pane_app[pane] = WAPP_NONE;
        s_need_redraw = true;
      }
      continue;
    }

    wapp_id_t app = s_pane_app[pane];
    if (app == WAPP_CALC) {
      if (w1_calc_click(&client, ev.x, ev.y)) s_need_redraw = true;
    } else if (app == WAPP_REVERSI) {
      if (w1_reversi_click(&client, ev.x, ev.y)) s_need_redraw = true;
    } else if (app == WAPP_GPIO) {
      if (w1_gpio_click(&client, ev.x, ev.y)) s_need_redraw = true;
    } else if (app == WAPP_SENSORS) {
      if (w1_sensors_click(&client, ev.x, ev.y)) s_need_redraw = true;
    } else if (app == WAPP_MSDOS) {

      if (s_msdos_menu >= 0) {
        int16_t mx = client.x + ((s_msdos_menu == 0) ? 4 : ((s_msdos_menu == 1) ? 40 : 74));
        int16_t my = client.y + 13;
        int8_t m = s_msdos_menu;
        s_msdos_menu = -1;
        if (ev.x >= mx && ev.x <= mx + 92 && ev.y >= my && ev.y <= my + 50) {
          int item = (ev.y - my - 2) / 12;
          if (m == 0) {
            if (item == 0) msdos_launch_selected(true, (ev.button & 0x02u) ? 1 : pane);
            else if (item == 1) { s_fm_prompt_active = true; s_fm_prompt_buf[0] = '\0'; s_fm_prompt_len = 0; }
            else if (item == 2 && s_fm_count > 0 && s_fm_list[s_fm_sel].builtin_app < 0 && !s_fm_list[s_fm_sel].is_dir) {
              char p[64]; build_path(p, sizeof(p), s_fm_list[s_fm_sel].name);
              f_unlink(p); msdos_refresh();
            } else if (item == 3) { os_mount_sd(); msdos_refresh(); }
          } else if (m == 1) {
            if (item == 0) msdos_refresh();
            else if (item == 1) {
              if (s_tiled) { s_pane_app[0] = s_pane_app[pane]; s_tiled = false; s_focus = 0; }
              else { s_tiled = true; if (s_pane_app[1] == s_pane_app[0]) s_pane_app[1] = WAPP_CLOCK; }
            } else if (item == 2) open_app_in_pane(WAPP_HALOS, (ev.button & 0x02u) ? 1 : pane);
            else if (item == 3) open_app_in_pane(WAPP_GPIO, (ev.button & 0x02u) ? 1 : pane);
          } else if (m == 2) {
            if (item == 0) open_app_in_pane(WAPP_CONTROL, pane);
            else if (item == 1) open_app_in_pane(WAPP_CMD, pane);
            else if (item == 2) open_app_in_pane(WAPP_PAINT, pane);
            else if (item == 3) NVIC_SystemReset();
          }
        }
        s_need_redraw = true;
      } else if (ev.y >= client.y && ev.y < client.y + 12) {
        int rx = ev.x - client.x;
        if (rx < 36) s_msdos_menu = 0;
        else if (rx < 72) s_msdos_menu = 1;
        else if (rx < 124) s_msdos_menu = 2;
        s_need_redraw = true;
      } else if (ev.y >= client.y + 32 && ev.y < client.y + client.h - 10 && ev.x < client.x + client.w - 10) {
        int cols = (client.w >= 260) ? 2 : 1;
        int vis_rows = (client.h - 44) / 10;
        if (vis_rows < 1) vis_rows = 1;
        int col_w = (client.w - 14) / cols;
        int c = (ev.x - (client.x + 3)) / col_w;
        if (c < 0) c = 0;
        if (c >= cols) c = cols - 1;
        int row = (ev.y - (client.y + 32)) / 10;
        int clicked = s_fm_scroll + c * vis_rows + row;
        if (clicked < s_fm_count) {
          if (clicked == s_fm_sel) msdos_launch_selected(false, (ev.button & 0x02u) ? 1 : pane);
          else { s_fm_sel = clicked; s_need_redraw = true; }
        }
      } else if (ev.x >= client.x + client.w - 10) {
        if (ev.y < client.y + 42 && s_fm_sel > 0) { s_fm_sel--; s_need_redraw = true; }
        else if (ev.y > client.y + client.h - 22 && s_fm_sel < s_fm_count - 1) { s_fm_sel++; s_need_redraw = true; }
      }
    } else if (app == WAPP_NOTEPAD) {
      if (ev.y < client.y + 12) {
        int rx = ev.x - client.x;
        if (rx < 34) { ed_save(); s_need_redraw = true; }
        else if (rx < 64) { basic_load_from_buffer(s_edit_buf, s_edit_len); basic_run(); s_need_redraw = true; }
        else if (rx < 94) { s_edit_buf[0] = '\0'; s_edit_len = 0; s_edit_cur = 0; s_edit_dirty = false; s_need_redraw = true; }
      } else {
        int tr = s_edit_scroll + (ev.y - (client.y + 15)) / 9;
        int tc = (ev.x >= client.x + 3) ? ((ev.x - (client.x + 3)) / 6) : 0;
        ed_move_to_rc(tr, tc);
        s_need_redraw = true;
      }
    } else if (app == WAPP_PAINT) {
      int16_t bar_h = (client.w < 210) ? 26 : 15;
      if (ev.y < client.y + bar_h) {
        for (uint8_t c = 0; c < 8; c++) {
          int16_t sx = client.x + 3 + c * 11;
          if (ev.x >= sx && ev.x < sx + 10 && ev.y < client.y + 13) { s_paint_color = c; draw_paint_win(&client); }
        }
        const uint8_t sizes[3] = { 1, 2, 4 };
        for (int i = 0; i < 3; i++) {
          int16_t bx = client.x + 95 + i * 12;
          if (ev.x >= bx && ev.x < bx + 11 && ev.y < client.y + 13) { s_paint_size = sizes[i]; draw_paint_win(&client); }
        }
        int16_t cx = (client.w < 210) ? (client.x + 3)  : (client.x + 136);
        int16_t cy = (client.w < 210) ? (client.y + 14) : (client.y + 2);
        if (ev.y >= cy && ev.y <= cy + 10) {
          if (ev.x >= cx && ev.x <= cx + 26) { s_paint_canvas_dirty = true; draw_paint_win(&client); }
          if (ev.x >= cx + 29 && ev.x <= cx + 61) { paint_save_bmp(&client); draw_paint_win(&client); }
        }
      }
    } else if (app == WAPP_CONTROL) {
      for (int i = 0; i < 5; i++) {
        int16_t y = (int16_t)(client.y + 8 + i * 22);
        if (ev.y >= y - 2 && ev.y <= y + 11) { s_ctl_sel = i; ctl_activate(i, 1); break; }
      }
      if (ev.y >= client.y + 124 && ev.y <= client.y + 140) {
        if (ev.x >= client.x + 8 && ev.x <= client.x + 70) {
          if (cfg_save()) snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Saved /SYSTEM.CFG");
          else snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Save failed");
          s_need_redraw = true;
        } else if (ev.x >= client.x + 78 && ev.x <= client.x + 140) {
          s_cfg.theme = 0; s_cfg.mouse_spd = 1; s_cfg.fast_boot = 0; cfg_apply();
          snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Defaults restored");
          s_need_redraw = true;
        }
      }
    }
  }

  if (s_pane_app[s_focus] == WAPP_PAINT && !s_sys_menu_open) {
    win_rect_t outer, client;
    get_pane_rects(s_focus, &outer, &client);
    int16_t bar_h = (client.w < 210) ? 26 : 15;
    if (ms.x >= client.x && ms.x < client.x + client.w &&
        ms.y >= client.y + bar_h && ms.y < client.y + client.h) {
      bool down = (ms.buttons & 0x03u) != 0u;
      if (down) {
        uint8_t c = (ms.buttons & 0x02u) ? VGA_WHITE : s_paint_color;
        if (s_paint_prev_down) vga_line(s_paint_px, s_paint_py, ms.x, ms.y, c);
        if (s_paint_size > 1) vga_fill_rect(ms.x - s_paint_size / 2, ms.y - s_paint_size / 2, s_paint_size, s_paint_size, c);
        else vga_pixel(ms.x, ms.y, c);
        s_paint_px = ms.x; s_paint_py = ms.y;
      }
      s_paint_prev_down = down;
    } else {
      s_paint_prev_down = false;
    }
  } else {
    s_paint_prev_down = false;
  }

  uint16_t k;
  while ((k = usb_key_pop()) != KEY_NONE) {
    if (k == KEY_F12) {
      s_mouse_keys = !s_mouse_keys;
      s_mkey_pen = 0;
      usb_mouse_inject(0, 0, 0, false);
      draw_icon_dock();
      continue;
    }

    if (s_mouse_keys) {
      int16_t step = (s_pane_app[s_focus] == WAPP_PAINT) ? 3 : 6;
      if (k == KEY_LEFT)  { usb_mouse_inject(-step, 0, s_mkey_pen, false); continue; }
      if (k == KEY_RIGHT) { usb_mouse_inject(step, 0, s_mkey_pen, false); continue; }
      if (k == KEY_UP)    { usb_mouse_inject(0, -step, s_mkey_pen, false); continue; }
      if (k == KEY_DOWN)  { usb_mouse_inject(0, step, s_mkey_pen, false); continue; }
      if (k == ' ') {
        if (s_pane_app[s_focus] == WAPP_PAINT) {
          s_mkey_pen = (s_mkey_pen == 1u) ? 0u : 1u;
          usb_mouse_inject(0, 0, s_mkey_pen, false);
        } else usb_mouse_inject(0, 0, 1u, true);
        continue;
      }
      if (k == KEY_ENTER) { usb_mouse_inject(0, 0, 1u, true); continue; }
      if (k == KEY_BS)    { usb_mouse_inject(0, 0, 2u, true); continue; }
    }

    if (k == KEY_TAB && s_tiled) { s_focus ^= 1; s_need_redraw = true; continue; }
    if (k >= KEY_F1 && k <= KEY_F10 && k != KEY_F5) {
      open_app_in_pane((wapp_id_t)(k - KEY_F1), s_focus);
      continue;
    }
    if (k == KEY_ESC && !s_fm_prompt_active) {
      open_app_in_pane(WAPP_MSDOS, s_focus);
      continue;
    }

    wapp_id_t app = s_pane_app[s_focus];
    if (app == WAPP_CALC) {
      if (w1_calc_key(k)) s_need_redraw = true;
    } else if (app == WAPP_REVERSI) {
      if (w1_reversi_key(k)) s_need_redraw = true;
    } else if (app == WAPP_GPIO) {
      if (w1_gpio_key(k)) s_need_redraw = true;
    } else if (app == WAPP_SENSORS) {
      if (w1_sensors_key(k)) s_need_redraw = true;
    } else if (app == WAPP_MSDOS) {
      if (s_fm_prompt_active) {
        if (k == KEY_ESC) { s_fm_prompt_active = false; s_need_redraw = true; }
        else if (k == KEY_ENTER) {
          s_fm_prompt_active = false;
          if (s_fm_prompt_len > 0) {
            char p[64]; build_path(p, sizeof(p), s_fm_prompt_buf);
            open_file_in_notepad(p);
          } else s_need_redraw = true;
        } else if (k == KEY_BS && s_fm_prompt_len > 0) { s_fm_prompt_buf[--s_fm_prompt_len] = '\0'; s_need_redraw = true; }
        else if (k >= 32 && k < 127 && s_fm_prompt_len < 20) {
          s_fm_prompt_buf[s_fm_prompt_len++] = (char)k; s_fm_prompt_buf[s_fm_prompt_len] = '\0'; s_need_redraw = true;
        }
      } else {
        if (k == KEY_UP && s_fm_sel > 0) { s_fm_sel--; s_need_redraw = true; }
        else if (k == KEY_DOWN && s_fm_sel < s_fm_count - 1) { s_fm_sel++; s_need_redraw = true; }
        else if (k == KEY_ENTER) { msdos_launch_selected(false, s_focus); }
        else if (k == KEY_F5) { msdos_launch_selected(true, s_focus); }
      }
    } else if (app == WAPP_CMD) {
      if (k == KEY_ENTER) {
        char echo[72]; snprintf(echo, sizeof(echo), "> %s\n", s_term_in);
        term_printf_color(VGA_YELLOW, echo);
        exec_cmd(s_term_in);
        s_term_in_len = 0; s_term_in[0] = '\0'; s_need_redraw = true;
      } else if (k == KEY_BS && s_term_in_len > 0) { s_term_in[--s_term_in_len] = '\0'; s_need_redraw = true; }
      else if (k == KEY_CTRL_L) { term_clear(); s_need_redraw = true; }
      else if (k >= 32 && k < 127 && s_term_in_len < 60) {
        s_term_in[s_term_in_len++] = (char)k; s_term_in[s_term_in_len] = '\0'; s_need_redraw = true;
      }
    } else if (app == WAPP_NOTEPAD) {
      int r = 0, c = 0; ed_get_cursor_rc(&r, &c);
      if (k == KEY_CTRL_S) { ed_save(); s_need_redraw = true; }
      else if (k == KEY_F5) { basic_load_from_buffer(s_edit_buf, s_edit_len); basic_run(); s_need_redraw = true; }
      else if (k == KEY_LEFT && s_edit_cur > 0) { s_edit_cur--; s_need_redraw = true; }
      else if (k == KEY_RIGHT && s_edit_cur < s_edit_len) { s_edit_cur++; s_need_redraw = true; }
      else if (k == KEY_UP) { ed_move_to_rc(r - 1, c); s_need_redraw = true; }
      else if (k == KEY_DOWN) { ed_move_to_rc(r + 1, c); s_need_redraw = true; }
      else if (k == KEY_HOME) { ed_move_to_rc(r, 0); s_need_redraw = true; }
      else if (k == KEY_END) { ed_move_to_rc(r, 200); s_need_redraw = true; }
      else if (k == KEY_BS && s_edit_cur > 0) {
        memmove(&s_edit_buf[s_edit_cur - 1], &s_edit_buf[s_edit_cur], (size_t)(s_edit_len - s_edit_cur + 1));
        s_edit_cur--; s_edit_len--; s_edit_dirty = true; s_need_redraw = true;
      } else if (k == KEY_DEL && s_edit_cur < s_edit_len) {
        memmove(&s_edit_buf[s_edit_cur], &s_edit_buf[s_edit_cur + 1], (size_t)(s_edit_len - s_edit_cur));
        s_edit_len--; s_edit_dirty = true; s_need_redraw = true;
      } else if ((k == KEY_ENTER || (k >= 32 && k < 127)) && s_edit_len < EDIT_BUF_MAX - 2) {
        char ch = (k == KEY_ENTER) ? '\n' : (char)k;
        memmove(&s_edit_buf[s_edit_cur + 1], &s_edit_buf[s_edit_cur], (size_t)(s_edit_len - s_edit_cur + 1));
        s_edit_buf[s_edit_cur++] = ch; s_edit_len++; s_edit_dirty = true; s_need_redraw = true;
      }
    } else if (app == WAPP_CONTROL) {
      if (k == KEY_UP) { s_ctl_sel = (s_ctl_sel + 4) % 5; s_ctl_confirm_fmt = false; s_need_redraw = true; }
      else if (k == KEY_DOWN) { s_ctl_sel = (s_ctl_sel + 1) % 5; s_ctl_confirm_fmt = false; s_need_redraw = true; }
      else if (k == KEY_LEFT) ctl_activate(s_ctl_sel, -1);
      else if (k == KEY_RIGHT || k == KEY_ENTER) ctl_activate(s_ctl_sel, 1);
      else if (k == 's' || k == 'S') {
        if (cfg_save()) snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Saved /SYSTEM.CFG");
        else snprintf(s_ctl_msg, sizeof(s_ctl_msg), "Save failed");
        s_need_redraw = true;
      }
    }
  }

  if (s_need_redraw) {
    s_need_redraw = false;
    redraw_pane(0);
    if (s_tiled) redraw_pane(1);
    draw_icon_dock();
    draw_sys_menu_popup();
  }
}
