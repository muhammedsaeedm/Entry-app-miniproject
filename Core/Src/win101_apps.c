#include "win101_apps.h"
#include "vga.h"
#include "usb_input.h"
#include "bm_sensors.h"
#include "bm_oled.h"
#include "bm_i2c.h"
#include "main.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void w1_clock_draw(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);

  int16_t cx = r->x + r->w / 2;
  int16_t cy = r->y + r->h / 2;
  int16_t rad = ((r->w < r->h ? r->w : r->h) / 2) - 8;
  if (rad < 16) rad = 16;

  for (int i = 0; i < 12; i++) {
    float ang = (float)i * (3.14159265f / 6.0f) - 1.5707963f;
    int16_t tx = cx + (int16_t)(cosf(ang) * (float)(rad - 2));
    int16_t ty = cy + (int16_t)(sinf(ang) * (float)(rad - 2));
    if (i % 3 == 0) {
      vga_fill_rect(tx - 2, ty - 2, 4, 4, VGA_BLACK);
    } else {
      vga_fill_rect(tx - 1, ty - 1, 2, 2, VGA_BLACK);
    }
  }

  uint32_t sec_tot = HAL_GetTick() / 1000u;
  uint32_t sec = sec_tot % 60u;
  uint32_t min = (sec_tot / 60u) % 60u;
  uint32_t hr  = (sec_tot / 3600u) % 12u;

  float a_sec = (float)sec * (3.14159265f / 30.0f) - 1.5707963f;
  float a_min = ((float)min + (float)sec / 60.0f) * (3.14159265f / 30.0f) - 1.5707963f;
  float a_hr  = ((float)hr + (float)min / 60.0f) * (3.14159265f / 6.0f) - 1.5707963f;

  int16_t hx = cx + (int16_t)(cosf(a_hr) * (float)rad * 0.50f);
  int16_t hy = cy + (int16_t)(sinf(a_hr) * (float)rad * 0.50f);
  vga_line(cx, cy, hx, hy, VGA_BLACK);
  vga_line(cx + 1, cy, hx + 1, hy, VGA_BLACK);
  vga_line(cx, cy + 1, hx, hy + 1, VGA_BLACK);

  int16_t mx = cx + (int16_t)(cosf(a_min) * (float)rad * 0.78f);
  int16_t my = cy + (int16_t)(sinf(a_min) * (float)rad * 0.78f);
  vga_line(cx, cy, mx, my, VGA_BLACK);
  vga_line(cx + 1, cy, mx + 1, my, VGA_BLUE);

  vga_line(cx, cy, cx + (int16_t)(cosf(a_sec) * (float)rad * 0.85f),
           cy + (int16_t)(sinf(a_sec) * (float)rad * 0.85f), VGA_RED);

  vga_fill_rect(cx - 2, cy - 2, 4, 4, VGA_BLACK);
}

static double s_calc_val = 0.0;
static double s_calc_acc = 0.0;
static double s_calc_mem = 0.0;
static char s_calc_op = 0;
static bool s_calc_new_entry = true;
static char s_calc_disp[22] = "0";

static const char *s_calc_labels[5][4] = {
  { "MC", "MR", "M+", "C"  },
  { "7",  "8",  "9",  "/"  },
  { "4",  "5",  "6",  "*"  },
  { "1",  "2",  "3",  "-"  },
  { "0",  ".",  "=",  "+"  }
};

void w1_calc_init(void) {
  s_calc_val = 0.0;
  s_calc_acc = 0.0;
  s_calc_op = 0;
  s_calc_new_entry = true;
  strcpy(s_calc_disp, "0");
}

static void calc_format_disp(double v) {
  if (v != v || v > 999999999.0 || v < -999999999.0) {
    strcpy(s_calc_disp, "Error");
    return;
  }
  bool neg = (v < 0.0);
  if (neg) v = -v;

  long ipart = (long)v;
  double frac = v - (double)ipart;
  long fpart = (long)(frac * 10000.0 + 0.5);
  if (fpart >= 10000L) {
    ipart++;
    fpart -= 10000L;
  }

  if (fpart == 0L) {
    snprintf(s_calc_disp, sizeof(s_calc_disp), "%s%ld", neg && ipart > 0 ? "-" : "", ipart);
  } else {
    char fbuf[16];
    snprintf(fbuf, sizeof(fbuf), "%04lu", (unsigned long)(fpart % 10000L));
    int flen = 4;
    while (flen > 1 && fbuf[flen - 1] == '0') fbuf[--flen] = '\0';
    snprintf(s_calc_disp, sizeof(s_calc_disp), "%s%ld.%s", neg ? "-" : "", ipart, fbuf);
  }
}

static void calc_eval_pending(void) {
  if (s_calc_op == '+') s_calc_val = s_calc_acc + s_calc_val;
  else if (s_calc_op == '-') s_calc_val = s_calc_acc - s_calc_val;
  else if (s_calc_op == '*') s_calc_val = s_calc_acc * s_calc_val;
  else if (s_calc_op == '/') {
    if (s_calc_val == 0.0) {
      strcpy(s_calc_disp, "Div by 0");
      s_calc_val = 0.0;
      s_calc_op = 0;
      s_calc_new_entry = true;
      return;
    }
    s_calc_val = s_calc_acc / s_calc_val;
  }
  calc_format_disp(s_calc_val);
}

static void calc_press_btn(const char *lbl) {
  if (strcmp(lbl, "C") == 0) {
    w1_calc_init();
    return;
  }
  if (strcmp(lbl, "MC") == 0) { s_calc_mem = 0.0; return; }
  if (strcmp(lbl, "MR") == 0) {
    s_calc_val = s_calc_mem;
    calc_format_disp(s_calc_val);
    s_calc_new_entry = true;
    return;
  }
  if (strcmp(lbl, "M+") == 0) { s_calc_mem += s_calc_val; s_calc_new_entry = true; return; }

  if ((lbl[0] >= '0' && lbl[0] <= '9') || lbl[0] == '.') {
    if (s_calc_new_entry) {
      if (lbl[0] == '.') strcpy(s_calc_disp, "0.");
      else { s_calc_disp[0] = lbl[0]; s_calc_disp[1] = '\0'; }
      s_calc_new_entry = false;
    } else if (strlen(s_calc_disp) < 12) {
      if (lbl[0] == '.' && strchr(s_calc_disp, '.')) return;
      if (strcmp(s_calc_disp, "0") == 0 && lbl[0] != '.') {
        s_calc_disp[0] = lbl[0];
      } else {
        size_t n = strlen(s_calc_disp);
        s_calc_disp[n] = lbl[0];
        s_calc_disp[n + 1] = '\0';
      }
    }
    s_calc_val = atof(s_calc_disp);
    return;
  }
  if (lbl[0] == '+' || lbl[0] == '-' || lbl[0] == '*' || lbl[0] == '/') {
    if (!s_calc_new_entry && s_calc_op) calc_eval_pending();
    s_calc_acc = s_calc_val;
    s_calc_op = lbl[0];
    s_calc_new_entry = true;
    return;
  }
  if (lbl[0] == '=') {
    calc_eval_pending();
    s_calc_op = 0;
    s_calc_new_entry = true;
  }
}

void w1_calc_draw(const win_rect_t *r) {

  vga_fill_rect(r->x, r->y, r->w, 12, VGA_WHITE);
  vga_draw_str(r->x + 4, r->y + 2, "Edit", VGA_BLACK, VGA_WHITE);
  vga_hline(r->x, r->y + 12, r->w, VGA_BLACK);
  vga_stipple_rect(r->x, r->y + 13, r->w, r->h - 13, VGA_WHITE, VGA_CYAN);

  int16_t pad = 8;
  int16_t dx = r->x + pad;
  int16_t dy = r->y + 18;
  int16_t dw = r->w - pad * 2;
  if (dw > 210) {
    dw = 210;
    dx = r->x + (r->w - dw) / 2;
  }

  vga_fill_rect(dx, dy, dw, 18, VGA_WHITE);
  vga_rect(dx, dy, dw, 18, VGA_BLACK);
  int tx = dx + dw - 6 - (int)strlen(s_calc_disp) * 6;
  if (tx < dx + 4) tx = dx + 4;
  vga_draw_str(tx, dy + 5, s_calc_disp, VGA_BLACK, VGA_WHITE);

  if (s_calc_op) {
    char op[2] = { s_calc_op, '\0' };
    vga_draw_str(dx + 4, dy + 5, op, VGA_BLUE, VGA_WHITE);
  }
  if (s_calc_mem != 0.0) {
    vga_draw_str(dx + 12, dy + 5, "M", VGA_RED, VGA_WHITE);
  }

  int16_t gx0 = dx;
  int16_t gy0 = dy + 23;
  int16_t bw = (dw - 9) / 4;
  int16_t bh = (r->h - 48) / 5;
  if (bh > 24) bh = 24;

  for (int row = 0; row < 5; row++) {
    for (int col = 0; col < 4; col++) {
      int16_t bx = gx0 + col * (bw + 3);
      int16_t by = gy0 + row * (bh + 3);
      const char *lbl = s_calc_labels[row][col];
      uint8_t bg = VGA_WHITE;
      uint8_t fg = (row == 0 || col == 3) ? VGA_BLUE : VGA_BLACK;
      if (strcmp(lbl, "C") == 0) fg = VGA_RED;
      vga_fill_rect(bx + 1, by + 1, bw, bh, VGA_BLACK);
      vga_fill_rect(bx, by, bw, bh, bg);
      vga_rect(bx, by, bw, bh, VGA_BLACK);
      int lx = bx + (bw - (int)strlen(lbl) * 6) / 2;
      int ly = by + (bh - 8) / 2;
      vga_draw_str(lx, ly, lbl, fg, 0xFFu);
    }
  }
}

bool w1_calc_click(const win_rect_t *r, int16_t mx, int16_t my) {
  int16_t pad = 8;
  int16_t dx = r->x + pad;
  int16_t dw = r->w - pad * 2;
  if (dw > 210) {
    dw = 210;
    dx = r->x + (r->w - dw) / 2;
  }
  int16_t gx0 = dx;
  int16_t gy0 = r->y + 41;
  int16_t bw = (dw - 9) / 4;
  int16_t bh = (r->h - 48) / 5;
  if (bh > 24) bh = 24;

  for (int row = 0; row < 5; row++) {
    for (int col = 0; col < 4; col++) {
      int16_t bx = gx0 + col * (bw + 3);
      int16_t by = gy0 + row * (bh + 3);
      if (mx >= bx && mx < bx + bw && my >= by && my < by + bh) {
        calc_press_btn(s_calc_labels[row][col]);
        return true;
      }
    }
  }
  return false;
}

bool w1_calc_key(uint16_t k) {
  char s[2] = { (char)k, '\0' };
  if ((k >= '0' && k <= '9') || k == '.' || k == '+' || k == '-' || k == '*' || k == '/' || k == '=') {
    calc_press_btn(s);
    return true;
  }
  if (k == KEY_ENTER) { calc_press_btn("="); return true; }
  if (k == KEY_BS || k == KEY_DEL || k == 'c' || k == 'C') { calc_press_btn("C"); return true; }
  return false;
}

static uint8_t s_rev[8][8];
static int8_t s_rev_cur_r = 3, s_rev_cur_c = 3;
static bool s_rev_over = false;
static char s_rev_msg[36] = "Your turn (White)";

static const int8_t s_dirs[8][2] = {
  {-1,-1},{-1,0},{-1,1},{0,-1},{0,1},{1,-1},{1,0},{1,1}
};

void w1_reversi_init(void) {
  memset(s_rev, 0, sizeof(s_rev));
  s_rev[3][3] = 1; s_rev[4][4] = 1;
  s_rev[3][4] = 2; s_rev[4][3] = 2;
  s_rev_over = false;
  s_rev_cur_r = 2; s_rev_cur_c = 3;
  snprintf(s_rev_msg, sizeof(s_rev_msg), "Your turn (White)");
}

static int rev_flips_dir(int r, int c, int dr, int dc, uint8_t player) {
  uint8_t opp = (player == 1u) ? 2u : 1u;
  int rr = r + dr, cc = c + dc, cnt = 0;
  while (rr >= 0 && rr < 8 && cc >= 0 && cc < 8 && s_rev[rr][cc] == opp) {
    cnt++; rr += dr; cc += dc;
  }
  if (cnt > 0 && rr >= 0 && rr < 8 && cc >= 0 && cc < 8 && s_rev[rr][cc] == player) return cnt;
  return 0;
}

static int rev_total_flips(int r, int c, uint8_t player) {
  if (r < 0 || r >= 8 || c < 0 || c >= 8 || s_rev[r][c] != 0u) return 0;
  int tot = 0;
  for (int d = 0; d < 8; d++) tot += rev_flips_dir(r, c, s_dirs[d][0], s_dirs[d][1], player);
  return tot;
}

static bool rev_has_move(uint8_t player) {
  for (int r = 0; r < 8; r++)
    for (int c = 0; c < 8; c++)
      if (rev_total_flips(r, c, player) > 0) return true;
  return false;
}

static void rev_place(int r, int c, uint8_t player) {
  s_rev[r][c] = player;
  for (int d = 0; d < 8; d++) {
    int n = rev_flips_dir(r, c, s_dirs[d][0], s_dirs[d][1], player);
    int rr = r + s_dirs[d][0], cc = c + s_dirs[d][1];
    for (int i = 0; i < n; i++) { s_rev[rr][cc] = player; rr += s_dirs[d][0]; cc += s_dirs[d][1]; }
  }
}

static void rev_cpu_turn(void) {
  int best_r = -1, best_c = -1, best_score = -999;
  for (int r = 0; r < 8; r++) {
    for (int c = 0; c < 8; c++) {
      int f = rev_total_flips(r, c, 2u);
      if (f > 0) {
        int sc = f;
        if ((r == 0 || r == 7) && (c == 0 || c == 7)) sc += 30;
        else if (r == 0 || r == 7 || c == 0 || c == 7) sc += 5;
        if (sc > best_score) { best_score = sc; best_r = r; best_c = c; }
      }
    }
  }
  if (best_r >= 0) rev_place(best_r, best_c, 2u);
}

static void rev_human_move(int r, int c) {
  if (s_rev_over) { w1_reversi_init(); return; }
  if (rev_total_flips(r, c, 1u) == 0) return;

  rev_place(r, c, 1u);
  if (rev_has_move(2u)) {
    rev_cpu_turn();
    while (!rev_has_move(1u) && rev_has_move(2u)) rev_cpu_turn();
  }

  if (!rev_has_move(1u) && !rev_has_move(2u)) {
    s_rev_over = true;
    int p1 = 0, p2 = 0;
    for (int rr = 0; rr < 8; rr++)
      for (int cc = 0; cc < 8; cc++) {
        if (s_rev[rr][cc] == 1u) p1++; else if (s_rev[rr][cc] == 2u) p2++;
      }
    if (p1 > p2) snprintf(s_rev_msg, sizeof(s_rev_msg), "YOU WIN! %d-%d", p1, p2);
    else if (p2 > p1) snprintf(s_rev_msg, sizeof(s_rev_msg), "CPU WINS %d-%d", p2, p1);
    else snprintf(s_rev_msg, sizeof(s_rev_msg), "DRAW %d-%d", p1, p2);
  } else {
    snprintf(s_rev_msg, sizeof(s_rev_msg), "Your turn (White)");
  }
}

void w1_reversi_draw(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);

  int16_t maxs = (r->w - 16 < r->h - 24) ? (r->w - 16) : (r->h - 24);
  int16_t cell = maxs / 8;
  if (cell < 10) cell = 10;
  int16_t bs = cell * 8;
  int16_t bx = r->x + (r->w - bs) / 2;
  int16_t by = r->y + 16;

  int p1 = 0, p2 = 0;
  for (int rr = 0; rr < 8; rr++) {
    for (int cc = 0; cc < 8; cc++) {
      int16_t cx = bx + cc * cell;
      int16_t cy = by + rr * cell;
      vga_fill_rect(cx, cy, cell, cell, VGA_GREEN);
      vga_rect(cx, cy, cell, cell, VGA_BLACK);
      if (rr == s_rev_cur_r && cc == s_rev_cur_c) vga_rect(cx + 1, cy + 1, cell - 2, cell - 2, VGA_YELLOW);
      if (s_rev[rr][cc] == 1u) {
        p1++;
        vga_fill_rect(cx + 2, cy + 2, cell - 4, cell - 4, VGA_WHITE);
        vga_rect(cx + 2, cy + 2, cell - 4, cell - 4, VGA_BLACK);
      } else if (s_rev[rr][cc] == 2u) {
        p2++;
        vga_fill_rect(cx + 2, cy + 2, cell - 4, cell - 4, VGA_RED);
        vga_rect(cx + 2, cy + 2, cell - 4, cell - 4, VGA_BLACK);
      } else if (rev_total_flips(rr, cc, 1u) > 0) {
        vga_fill_rect(cx + cell / 2 - 1, cy + cell / 2 - 1, 2, 2, VGA_YELLOW);
      }
    }
  }

  char hdr[48];
  snprintf(hdr, sizeof(hdr), "W:%d R:%d  %s", p1, p2, s_rev_msg);
  vga_draw_str_n(r->x + 6, r->y + 4, hdr, (r->w - 10) / 6, VGA_BLACK, VGA_WHITE);
}

bool w1_reversi_click(const win_rect_t *r, int16_t mx, int16_t my) {
  int16_t maxs = (r->w - 16 < r->h - 24) ? (r->w - 16) : (r->h - 24);
  int16_t cell = maxs / 8;
  if (cell < 10) cell = 10;
  int16_t bs = cell * 8;
  int16_t bx = r->x + (r->w - bs) / 2;
  int16_t by = r->y + 16;

  if (mx >= bx && mx < bx + bs && my >= by && my < by + bs) {
    int c = (mx - bx) / cell;
    int r_idx = (my - by) / cell;
    s_rev_cur_r = (int8_t)r_idx; s_rev_cur_c = (int8_t)c;
    rev_human_move(r_idx, c);
    return true;
  }
  return false;
}

bool w1_reversi_key(uint16_t k) {
  if (k == KEY_UP && s_rev_cur_r > 0)    { s_rev_cur_r--; return true; }
  if (k == KEY_DOWN && s_rev_cur_r < 7)  { s_rev_cur_r++; return true; }
  if (k == KEY_LEFT && s_rev_cur_c > 0)  { s_rev_cur_c--; return true; }
  if (k == KEY_RIGHT && s_rev_cur_c < 7) { s_rev_cur_c++; return true; }
  if (k == KEY_ENTER || k == ' ') { rev_human_move(s_rev_cur_r, s_rev_cur_c); return true; }
  if (k == 'r' || k == 'R') { w1_reversi_init(); return true; }
  return false;
}

static bool s_gpio_state[5] = { false, false, false, false, false };
static bool s_gpio_chase = false;
static uint8_t s_gpio_chase_idx = 0;
static uint32_t s_gpio_last_ms = 0;

static GPIO_TypeDef *const s_led_ports[5] = {
  USER_LED1_Port, USER_LED2_Port, USER_LED3_Port, USER_LED4_Port, USER_LED5_Port
};
static const uint16_t s_led_pins[5] = {
  USER_LED1_Pin, USER_LED2_Pin, USER_LED3_Pin, USER_LED4_Pin, USER_LED5_Pin
};
static const char *const s_led_labels[5] = {
  "LED1 D4 (PB5)", "LED2 D5 (PB4)", "LED3 D6 (PB10)", "LED4 D7 (PA8)", "LED5 D8 (PA9)"
};

void w1_gpio_set(uint8_t ch, bool on) {
  if (ch >= 5u) return;
  s_gpio_state[ch] = on;
  HAL_GPIO_WritePin(s_led_ports[ch], s_led_pins[ch], on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

bool w1_gpio_get(uint8_t ch) {
  return (ch < 5u) ? s_gpio_state[ch] : false;
}

void w1_gpio_step(void) {
  if (!s_gpio_chase) return;
  uint32_t now = HAL_GetTick();
  if ((now - s_gpio_last_ms) >= 160u) {
    s_gpio_last_ms = now;
    for (uint8_t i = 0; i < 5u; i++) {
      w1_gpio_set(i, i == s_gpio_chase_idx);
    }
    s_gpio_chase_idx = (uint8_t)((s_gpio_chase_idx + 1u) % 5u);
  }
}

void w1_gpio_draw(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);
  vga_draw_str_n(r->x + 6, r->y + 4, "5-CH GPIO LED CONTROL", (r->w - 10) / 6, VGA_BLUE, VGA_WHITE);

  for (int i = 0; i < 5; i++) {
    int16_t y = (int16_t)(r->y + 18 + i * 24);
    bool on = s_gpio_state[i];

    vga_fill_rect(r->x + 8, y + 2, 12, 12, on ? VGA_GREEN : VGA_BLACK);
    vga_rect(r->x + 8, y + 2, 12, 12, VGA_BLACK);

    vga_draw_str_n(r->x + 26, y + 4, s_led_labels[i], (r->w - 76) / 6, VGA_BLACK, VGA_WHITE);

    int16_t bx = r->x + r->w - 44;
    vga_fill_rect(bx, y + 1, 36, 15, on ? VGA_GREEN : VGA_RED);
    vga_rect(bx, y + 1, 36, 15, VGA_BLACK);
    vga_draw_str(bx + 8, y + 4, on ? "ON" : "OFF", on ? VGA_BLACK : VGA_WHITE, 0xFFu);
  }

  int16_t by = r->y + 144;
  int16_t bw = (r->w - 20) / 3;
  vga_fill_rect(r->x + 6, by, bw, 16, VGA_GREEN);  vga_rect(r->x + 6, by, bw, 16, VGA_BLACK);
  vga_draw_str_n(r->x + 10, by + 4, "ALL ON", (bw - 6) / 6, VGA_BLACK, 0xFFu);

  vga_fill_rect(r->x + 10 + bw, by, bw, 16, VGA_RED); vga_rect(r->x + 10 + bw, by, bw, 16, VGA_BLACK);
  vga_draw_str_n(r->x + 14 + bw, by + 4, "ALL OFF", (bw - 6) / 6, VGA_WHITE, 0xFFu);

  vga_fill_rect(r->x + 14 + bw * 2, by, bw, 16, s_gpio_chase ? VGA_YELLOW : VGA_CYAN);
  vga_rect(r->x + 14 + bw * 2, by, bw, 16, VGA_BLACK);
  vga_draw_str_n(r->x + 18 + bw * 2, by + 4, "CHASE", (bw - 6) / 6, VGA_BLACK, 0xFFu);

  vga_draw_str_n(r->x + 6, r->y + 168, "Keys: 1-5 Toggle, A=All, O=Off, C=Chase", (r->w - 10) / 6, VGA_BLUE, VGA_WHITE);
}

bool w1_gpio_click(const win_rect_t *r, int16_t mx, int16_t my) {
  for (int i = 0; i < 5; i++) {
    int16_t y = (int16_t)(r->y + 18 + i * 24);
    if (my >= y && my <= y + 18) {
      s_gpio_chase = false;
      w1_gpio_set((uint8_t)i, !s_gpio_state[i]);
      return true;
    }
  }
  int16_t by = r->y + 144;
  int16_t bw = (r->w - 20) / 3;
  if (my >= by && my <= by + 16) {
    if (mx >= r->x + 6 && mx < r->x + 6 + bw) {
      s_gpio_chase = false;
      for (uint8_t i = 0; i < 5u; i++) w1_gpio_set(i, true);
      return true;
    }
    if (mx >= r->x + 10 + bw && mx < r->x + 10 + bw * 2) {
      s_gpio_chase = false;
      for (uint8_t i = 0; i < 5u; i++) w1_gpio_set(i, false);
      return true;
    }
    if (mx >= r->x + 14 + bw * 2 && mx < r->x + 14 + bw * 3) {
      s_gpio_chase = !s_gpio_chase;
      return true;
    }
  }
  return false;
}

bool w1_gpio_key(uint16_t k) {
  if (k >= '1' && k <= '5') {
    s_gpio_chase = false;
    uint8_t ch = (uint8_t)(k - '1');
    w1_gpio_set(ch, !s_gpio_state[ch]);
    return true;
  }
  if (k == 'a' || k == 'A') { s_gpio_chase = false; for (uint8_t i = 0; i < 5u; i++) w1_gpio_set(i, true); return true; }
  if (k == 'o' || k == 'O') { s_gpio_chase = false; for (uint8_t i = 0; i < 5u; i++) w1_gpio_set(i, false); return true; }
  if (k == 'c' || k == 'C') { s_gpio_chase = !s_gpio_chase; return true; }
  return false;
}

void w1_halos_draw(const win_rect_t *r, bool sd_ok, uint32_t sd_mb) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);
  int maxc = (r->w - 10) / 6;

  vga_fill_rect(r->x + 2, r->y + 2, r->w - 4, 12, VGA_BLUE);
  vga_draw_str_n(r->x + 6, r->y + 4, "STM32 HAL-OS KERNEL MONITOR", maxc, VGA_YELLOW, VGA_BLUE);

  char line[56];
  uint32_t hv = HAL_GetHalVersion();
  snprintf(line, sizeof(line), "HAL Ver : v%lu.%lu.%lu",
           (unsigned long)((hv >> 24) & 0xFFu),
           (unsigned long)((hv >> 16) & 0xFFu),
           (unsigned long)((hv >> 8) & 0xFFu));
  vga_draw_str_n(r->x + 6, r->y + 20, line, maxc, VGA_BLACK, VGA_WHITE);

  snprintf(line, sizeof(line), "SYSCLK  : %lu MHz (HSE/PLL)", (unsigned long)(HAL_RCC_GetSysClockFreq() / 1000000u));
  vga_draw_str_n(r->x + 6, r->y + 32, line, maxc, VGA_BLUE, VGA_WHITE);

  snprintf(line, sizeof(line), "HAL Tick: %lu ms", (unsigned long)HAL_GetTick());
  vga_draw_str_n(r->x + 6, r->y + 44, line, maxc, VGA_BLACK, VGA_WHITE);

  snprintf(line, sizeof(line), "VGA DMA2: %lu frames (60Hz)", (unsigned long)vga_get_frame_count());
  vga_draw_str_n(r->x + 6, r->y + 56, line, maxc, VGA_BLACK, VGA_WHITE);

  snprintf(line, sizeof(line), "USB HID : Kbd=%d Mse=%d", usb_kbd_connected(), usb_mouse_connected());
  vga_draw_str_n(r->x + 6, r->y + 68, line, maxc,
                 (usb_kbd_connected() || usb_mouse_connected()) ? VGA_GREEN : VGA_RED, VGA_WHITE);

  if (sd_ok) snprintf(line, sizeof(line), "SPI2 SD : FAT32 (%lu MB)", (unsigned long)sd_mb);
  else snprintf(line, sizeof(line), "SPI2 SD : Not Mounted");
  vga_draw_str_n(r->x + 6, r->y + 80, line, maxc, sd_ok ? VGA_GREEN : VGA_RED, VGA_WHITE);

  snprintf(line, sizeof(line), "GPIO D4-8: %d %d %d %d %d",
           s_gpio_state[0], s_gpio_state[1], s_gpio_state[2], s_gpio_state[3], s_gpio_state[4]);
  vga_draw_str_n(r->x + 6, r->y + 96, line, maxc, VGA_BLUE, VGA_WHITE);

  for (int i = 0; i < 5; i++) {
    int16_t lx = r->x + 8 + i * 24;
    vga_fill_rect(lx, r->y + 112, 18, 12, s_gpio_state[i] ? VGA_GREEN : VGA_BLACK);
    vga_rect(lx, r->y + 112, 18, 12, VGA_BLACK);
    char lb[4];
    snprintf(lb, sizeof(lb), "D%d", 4 + i);
    vga_draw_str(lx + 3, r->y + 114, lb, s_gpio_state[i] ? VGA_BLACK : VGA_WHITE, 0xFFu);
  }

  vga_draw_str_n(r->x + 6, r->y + 136, "SRAM: 96KB | Flash: 512KB", maxc, VGA_BLACK, VGA_WHITE);
  vga_draw_str_n(r->x + 6, r->y + 150, "Drivers: TIM1/2 DMA2 OTG SPI2", maxc, VGA_BLACK, VGA_WHITE);
}

static bool s_sns_bar_leds = false;
static uint8_t s_sns_chart_mode = 0u;

static void sns_fmt_dc(char *out, size_t n, int16_t dc) {
  int16_t a = (dc < 0) ? (int16_t)(-dc) : dc;
  snprintf(out, n, "%s%d.%d", (dc < 0) ? "-" : "", (int)(a / 10), (int)(a % 10));
}

void w1_sensors_step(void) {
  if (!s_sns_bar_leds) return;
  const bm_sensor_data_t *sd = bm_sensors_get();
  uint8_t level = 0u;
  if (sd->a2_raw > 200u) {
    level = (uint8_t)(((uint32_t)sd->a2_raw * 5u) / 3800u);
  } else {
    int16_t t = bm_sensors_best_temp_dc();
    if (t > 200) level = (uint8_t)((t - 200) / 40);
  }
  if (level > 5u) level = 5u;
  for (uint8_t i = 0; i < 5u; i++) {
    w1_gpio_set(i, i < level);
  }
}

void w1_sensors_draw(const win_rect_t *r) {
  vga_fill_rect(r->x, r->y, r->w, r->h, VGA_WHITE);
  int maxc = (r->w - 10) / 6;
  const bm_sensor_data_t *sd = bm_sensors_get();
  char line[60], tbuf[12], hbuf[12];

  vga_fill_rect(r->x + 2, r->y + 2, r->w - 4, 12, VGA_BLUE);
  vga_draw_str_n(r->x + 5, r->y + 4,
                 (r->w > 200) ? "BARE-METAL SENSORS (NO-HAL ADC1/I2C1)" : "BM SENSORS (NO HAL)",
                 maxc, VGA_YELLOW, VGA_BLUE);

  if (sd->flags.bits.sht_ok) {
    sns_fmt_dc(tbuf, sizeof(tbuf), sd->sht_temp_dc);
    sns_fmt_dc(hbuf, sizeof(hbuf), (int16_t)sd->sht_rh_dp);
    snprintf(line, sizeof(line), "SHT3x : %sC  RH:%s%%", tbuf, hbuf);
  } else {
    snprintf(line, sizeof(line), "SHT3x : N/C (D14/D15)");
  }
  vga_draw_str_n(r->x + 5, r->y + 17, line, maxc,
                 sd->flags.bits.sht_ok ? VGA_BLUE : VGA_RED, VGA_WHITE);

  if (sd->flags.bits.bmp_ok) {
    sns_fmt_dc(tbuf, sizeof(tbuf), sd->bmp_temp_dc);
    uint32_t hpa_d = (sd->bmp_press_pa + 5u) / 10u;
    snprintf(line, sizeof(line), "BMP280: %sC %lu.%luhPa %dm", tbuf,
             (unsigned long)(hpa_d / 10u), (unsigned long)(hpa_d % 10u), (int)sd->bmp_alt_m);
  } else {
    snprintf(line, sizeof(line), "BMP280: N/C (0x76/77)");
  }
  vga_draw_str_n(r->x + 5, r->y + 29, line, maxc,
                 sd->flags.bits.bmp_ok ? VGA_GREEN : VGA_RED, VGA_WHITE);

  sns_fmt_dc(tbuf, sizeof(tbuf), sd->mcu_temp_dc);
  snprintf(line, sizeof(line), "MCU   : %sC  VDD:%u.%02uV", tbuf,
           (unsigned)(sd->vdda_mv / 1000u), (unsigned)((sd->vdda_mv % 1000u) / 10u));
  vga_draw_str_n(r->x + 5, r->y + 41, line, maxc, VGA_BLACK, VGA_WHITE);

  snprintf(line, sizeof(line), "A2/A3 : %4umV / %4umV", (unsigned)sd->a2_mv, (unsigned)sd->a3_mv);
  vga_draw_str_n(r->x + 5, r->y + 53, line, maxc, VGA_BLACK, VGA_WHITE);

  if (bm_oled_is_present()) {
    snprintf(line, sizeof(line), "OLED  : 0x%02X P%u I2C:%u",
             (unsigned)bm_oled_get_addr(), (unsigned)(bm_oled_get_page() + 1u), (unsigned)sd->i2c_count);
  } else {
    snprintf(line, sizeof(line), "OLED  : N/C  I2C:%u E:%lu",
             (unsigned)sd->i2c_count, (unsigned long)bm_i2c_get_error_count());
  }
  vga_draw_str_n(r->x + 5, r->y + 65, line, maxc,
                 bm_oled_is_present() ? VGA_BLUE : VGA_BLACK, VGA_WHITE);

  snprintf(line, sizeof(line), "FLG:%02X A:%u B:%u S:%u O:%u CRC:%lu",
           (unsigned)(sd->flags.raw & 0xFFu), (unsigned)sd->flags.bits.adc_ok,
           (unsigned)sd->flags.bits.bmp_ok, (unsigned)sd->flags.bits.sht_ok,
           (unsigned)sd->flags.bits.oled_ok, (unsigned long)sd->sht_crc_errs);
  vga_draw_str_n(r->x + 5, r->y + 77, line, maxc,
                 sd->flags.bits.temp_alarm ? VGA_RED : VGA_BLACK, VGA_WHITE);

  int16_t by = r->y + 90;
  struct { const char *lbl; bool act; int16_t w; } btns[4] = {
    { "SCAN", false, 33 },
    { "OLPG", bm_oled_is_present(), 33 },
    { bm_oled_is_sh1106() ? "1106" : "1306", bm_oled_is_sh1106(), 33 },
    { s_sns_bar_leds ? "BAR*" : "BAR ", s_sns_bar_leds, 33 }
  };
  int16_t bx = r->x + 4;
  for (int i = 0; i < 4; i++) {
    uint8_t bg = btns[i].act ? VGA_CYAN : VGA_WHITE;
    vga_fill_rect(bx, by, btns[i].w, 15, bg);
    vga_rect(bx, by, btns[i].w, 15, VGA_BLACK);
    vga_draw_str(bx + 4, by + 4, btns[i].lbl, VGA_BLACK, bg);
    bx += btns[i].w + 3;
  }

  int16_t gx = r->x + 4;
  int16_t gy = r->y + 109;
  int16_t gw = r->w - 8;
  int16_t gh = r->h - 113;
  if (gh < 24) return;

  vga_fill_rect(gx, gy, gw, gh, VGA_BLACK);
  vga_rect(gx, gy, gw, gh, VGA_BLUE);
  vga_draw_str_n(gx + 4, gy + 2,
                 (s_sns_chart_mode == 0u) ? "TRACE:TEMP (C=Mode)" : "TRACE:RH/A2 (C=Mode)",
                 (gw - 8) / 6, VGA_YELLOW, VGA_BLACK);

  if (sd->hist_count > 1u) {
    int32_t vmin = 10000, vmax = -10000;
    for (uint8_t i = 0; i < sd->hist_count; i++) {
      uint8_t idx = (uint8_t)((sd->hist_head + SENSOR_HIST_LEN - sd->hist_count + i) % SENSOR_HIST_LEN);
      int32_t v = (s_sns_chart_mode == 0u) ? sd->hist_temp_dc[idx] : (int32_t)sd->hist_rh_dp[idx];
      if (v < vmin) vmin = v;
      if (v > vmax) vmax = v;
    }
    int32_t span = vmax - vmin;
    if (span < 20) { vmin -= 10; span = 20; }

    int16_t py_prev = 0, px_prev = 0;
    int16_t plot_h = gh - 15;
    for (uint8_t i = 0; i < sd->hist_count; i++) {
      uint8_t idx = (uint8_t)((sd->hist_head + SENSOR_HIST_LEN - sd->hist_count + i) % SENSOR_HIST_LEN);
      int32_t v = (s_sns_chart_mode == 0u) ? sd->hist_temp_dc[idx] : (int32_t)sd->hist_rh_dp[idx];
      int16_t px = (int16_t)(gx + 3 + ((int32_t)i * (gw - 7)) / (SENSOR_HIST_LEN - 1u));
      int16_t py = (int16_t)(gy + gh - 3 - (((v - vmin) * (plot_h - 4)) / span));
      if (py < gy + 12) py = gy + 12;
      if (py > gy + gh - 3) py = gy + gh - 3;
      if (i > 0u) {
        vga_line(px_prev, py_prev, px, py, (s_sns_chart_mode == 0u) ? VGA_GREEN : VGA_CYAN);
      }
      px_prev = px;
      py_prev = py;
    }
  }
}

bool w1_sensors_click(const win_rect_t *r, int16_t mx, int16_t my) {
  int16_t by = r->y + 90;
  if (my >= by && my < by + 15) {
    int16_t bx = r->x + 4;
    for (int i = 0; i < 4; i++) {
      if (mx >= bx && mx < bx + 33) {
        if (i == 0) { bm_sensors_rescan(); bm_oled_init(); }
        else if (i == 1) { bm_oled_next_page(); }
        else if (i == 2) { bm_oled_set_sh1106(!bm_oled_is_sh1106()); }
        else if (i == 3) { s_sns_bar_leds = !s_sns_bar_leds; }
        return true;
      }
      bx += 36;
    }
  }
  if (my >= r->y + 109) {
    s_sns_chart_mode ^= 1u;
    return true;
  }
  return false;
}

bool w1_sensors_key(uint16_t k) {
  if (k == 's' || k == 'S') { bm_sensors_rescan(); bm_oled_init(); return true; }
  if (k == 'p' || k == 'P' || k == ' ') { bm_oled_next_page(); return true; }
  if (k == 'o' || k == 'O') { bm_oled_set_sh1106(!bm_oled_is_sh1106()); return true; }
  if (k == 'b' || k == 'B') { s_sns_bar_leds = !s_sns_bar_leds; return true; }
  if (k == 'c' || k == 'C') { s_sns_chart_mode ^= 1u; return true; }
  return false;
}
