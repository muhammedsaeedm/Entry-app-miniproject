#include "basic.h"
#include "vga.h"
#include "usb_input.h"
#include "bm_sensors.h"
#include "ff.h"
#include "main.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

typedef struct {
  int num;
  uint16_t offset;
  uint16_t len;
} bas_line_t;

typedef struct {
  char var;
  int32_t limit;
  int32_t step;
  int line_idx;
} for_frame_t;

#define MAX_GOSUB  16
#define MAX_FOR    12

static char s_prog[BASIC_MAX_TEXT];
static uint16_t s_prog_used = 0;
static bas_line_t s_lines[BASIC_MAX_LINES];
static int s_line_count = 0;

static int32_t s_vars[26];
static uint8_t s_fg_color = VGA_WHITE;
static basic_print_fn s_print = NULL;
static uint32_t s_rng_state = 0x12345678u;

static const char *s_p = NULL;
static bool s_running = false;
static bool s_error = false;
static int s_cur_idx = 0;
static int s_gosub_sp = 0;
static int s_gosub_stack[MAX_GOSUB];
static int s_for_sp = 0;
static for_frame_t s_for_stack[MAX_FOR];

static void out_str(const char *s) {
  if (s_print) s_print(s);
}

static uint32_t fast_rand(void) {
  s_rng_state ^= s_rng_state << 13;
  s_rng_state ^= s_rng_state >> 17;
  s_rng_state ^= s_rng_state << 5;
  return s_rng_state;
}

static void skip_ws(void) {
  while (*s_p == ' ' || *s_p == '\t') s_p++;
}

static bool match_kw(const char *kw) {
  skip_ws();
  size_t len = strlen(kw);
  for (size_t i = 0; i < len; i++) {
    if (toupper((unsigned char)s_p[i]) != toupper((unsigned char)kw[i])) {
      return false;
    }
  }

  if (isalnum((unsigned char)s_p[len]) || s_p[len] == '_') {
    return false;
  }
  s_p += len;
  return true;
}

static int32_t eval_expr(void);

static int32_t eval_factor(void) {
  skip_ws();
  if (*s_p == '-') {
    s_p++;
    return -eval_factor();
  }
  if (*s_p == '+') {
    s_p++;
    return eval_factor();
  }
  if (*s_p == '(') {
    s_p++;
    int32_t v = eval_expr();
    skip_ws();
    if (*s_p == ')') s_p++;
    return v;
  }
  if (isdigit((unsigned char)*s_p)) {
    int32_t v = 0;
    while (isdigit((unsigned char)*s_p)) {
      v = v * 10 + (*s_p - '0');
      s_p++;
    }
    return v;
  }

  if (match_kw("RND")) {
    skip_ws();
    if (*s_p == '(') {
      s_p++;
      int32_t n = eval_expr();
      skip_ws();
      if (*s_p == ')') s_p++;
      if (n <= 0) return 0;
      return (int32_t)(fast_rand() % (uint32_t)n);
    }
    return 0;
  }
  if (match_kw("ABS")) {
    skip_ws();
    if (*s_p == '(') {
      s_p++;
      int32_t n = eval_expr();
      skip_ws();
      if (*s_p == ')') s_p++;
      return (n < 0) ? -n : n;
    }
    return 0;
  }
  if (match_kw("MX")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    mouse_state_t ms;
    usb_mouse_get_state(&ms);
    return ms.x;
  }
  if (match_kw("MY")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    mouse_state_t ms;
    usb_mouse_get_state(&ms);
    return ms.y;
  }
  if (match_kw("MB")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    mouse_state_t ms;
    usb_mouse_get_state(&ms);
    return ms.buttons;
  }
  if (match_kw("KEY")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    return (int32_t)usb_key_pop();
  }
  if (match_kw("TIMER")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    return (int32_t)HAL_GetTick();
  }
  if (match_kw("TEMP")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    return (int32_t)bm_sensors_best_temp_dc();
  }
  if (match_kw("HUM")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    return (int32_t)bm_sensors_get()->sht_rh_dp;
  }
  if (match_kw("PRES")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    return (int32_t)bm_sensors_get()->bmp_press_pa;
  }
  if (match_kw("VDDA")) {
    skip_ws();
    if (*s_p == '(') { s_p++; skip_ws(); if (*s_p == ')') s_p++; }
    return (int32_t)bm_sensors_get()->vdda_mv;
  }
  if (match_kw("ADC")) {
    int32_t ch = 2;
    skip_ws();
    if (*s_p == '(') {
      s_p++;
      ch = eval_expr();
      skip_ws();
      if (*s_p == ')') s_p++;
    }
    const bm_sensor_data_t *sd = bm_sensors_get();
    return (ch == 3 || ch == 1) ? (int32_t)sd->a3_mv : (int32_t)sd->a2_mv;
  }

  if (isalpha((unsigned char)*s_p)) {
    char c = (char)toupper((unsigned char)*s_p++);
    return s_vars[c - 'A'];
  }
  return 0;
}

static int32_t eval_term(void) {
  int32_t v = eval_factor();
  for (;;) {
    skip_ws();
    if (*s_p == '*') {
      s_p++;
      v *= eval_factor();
    } else if (*s_p == '/') {
      s_p++;
      int32_t d = eval_factor();
      if (d == 0) {
        out_str("ERR: DIV BY 0\n");
        s_error = true;
        return 0;
      }
      v /= d;
    } else if (*s_p == '%') {
      s_p++;
      int32_t d = eval_factor();
      v = (d != 0) ? (v % d) : 0;
    } else {
      break;
    }
  }
  return v;
}

static int32_t eval_arith(void) {
  int32_t v = eval_term();
  for (;;) {
    skip_ws();
    if (*s_p == '+') {
      s_p++;
      v += eval_term();
    } else if (*s_p == '-') {
      s_p++;
      v -= eval_term();
    } else {
      break;
    }
  }
  return v;
}

static int32_t eval_expr(void) {
  int32_t l = eval_arith();
  skip_ws();
  if (s_p[0] == '<' && s_p[1] == '=') { s_p += 2; return l <= eval_arith(); }
  if (s_p[0] == '>' && s_p[1] == '=') { s_p += 2; return l >= eval_arith(); }
  if (s_p[0] == '<' && s_p[1] == '>') { s_p += 2; return l != eval_arith(); }
  if (s_p[0] == '!' && s_p[1] == '=') { s_p += 2; return l != eval_arith(); }
  if (*s_p == '<') { s_p++; return l < eval_arith(); }
  if (*s_p == '>') { s_p++; return l > eval_arith(); }
  if (*s_p == '=') { s_p++; return l == eval_arith(); }
  return l;
}

static int find_line_idx(int line_num) {
  for (int i = 0; i < s_line_count; i++) {
    if (s_lines[i].num == line_num) return i;
  }
  return -1;
}

static void compact_program(void) {
  char tmp[BASIC_MAX_TEXT];
  uint16_t pos = 0;
  for (int i = 0; i < s_line_count; i++) {
    uint16_t l = s_lines[i].len;
    if (pos + l + 1 < BASIC_MAX_TEXT) {
      memcpy(&tmp[pos], &s_prog[s_lines[i].offset], l);
      tmp[pos + l] = '\0';
      s_lines[i].offset = pos;
      pos = (uint16_t)(pos + l + 1u);
    }
  }
  memcpy(s_prog, tmp, pos);
  s_prog_used = pos;
}

void basic_init(basic_print_fn print_cb) {
  s_print = print_cb;
  basic_clear();
}

void basic_clear(void) {
  s_prog_used = 0;
  s_line_count = 0;
  memset(s_vars, 0, sizeof(s_vars));
  s_fg_color = VGA_WHITE;
}

bool basic_set_line(int line_num, const char *code) {
  while (*code == ' ' || *code == '\t') code++;
  size_t len = strlen(code);

  int idx = find_line_idx(line_num);
  if (len == 0) {

    if (idx >= 0) {
      for (int i = idx; i < s_line_count - 1; i++) {
        s_lines[i] = s_lines[i + 1];
      }
      s_line_count--;
      compact_program();
    }
    return true;
  }

  if (s_prog_used + len + 2 >= BASIC_MAX_TEXT) {
    compact_program();
    if (s_prog_used + len + 2 >= BASIC_MAX_TEXT) return false;
  }

  uint16_t new_off = s_prog_used;
  memcpy(&s_prog[new_off], code, len);
  s_prog[new_off + len] = '\0';
  s_prog_used = (uint16_t)(new_off + len + 1u);

  if (idx >= 0) {
    s_lines[idx].offset = new_off;
    s_lines[idx].len = (uint16_t)len;
  } else {
    if (s_line_count >= BASIC_MAX_LINES) return false;
    int ins = 0;
    while (ins < s_line_count && s_lines[ins].num < line_num) ins++;
    for (int i = s_line_count; i > ins; i--) {
      s_lines[i] = s_lines[i - 1];
    }
    s_lines[ins].num = line_num;
    s_lines[ins].offset = new_off;
    s_lines[ins].len = (uint16_t)len;
    s_line_count++;
  }
  return true;
}

void basic_load_from_buffer(const char *buf, int len) {
  basic_clear();
  int i = 0;
  int auto_line = 10;
  while (i < len) {
    char line[160];
    int li = 0;
    while (i < len && buf[i] != '\n' && buf[i] != '\r' && li < 158) {
      line[li++] = buf[i++];
    }
    while (i < len && (buf[i] == '\n' || buf[i] == '\r')) i++;
    line[li] = '\0';
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '\0') continue;
    if (isdigit((unsigned char)*p)) {
      int num = atoi(p);
      while (isdigit((unsigned char)*p)) p++;
      basic_set_line(num, p);
      if (num >= auto_line) auto_line = num + 10;
    } else {
      basic_set_line(auto_line, p);
      auto_line += 10;
    }
  }
}

void basic_load_demo(void) {
  static const char demo[] =
    "10 REM STM32F401RE 8-COLOR VGA DEMO\n"
    "20 CLS 0\n"
    "30 TEXT 42, 8, \"STM32F401RE BASIC VGA DEMO\", 6\n"
    "40 TEXT 30, 18, \"MOVE MOUSE OR PRESS ESC/CTRL+C\", 7\n"
    "50 FOR C = 1 TO 7\n"
    "60 FILL C*38-20, 32, 32, 16, C\n"
    "70 NEXT C\n"
    "80 FOR I = 0 TO 24\n"
    "90 LINE 20, 60+I*6, 300, 210-I*6, (I%6)+1\n"
    "100 NEXT I\n"
    "110 CIRCLE 160, 135, 45, 3\n"
    "120 CIRCLE 160, 135, 25, 6\n"
    "130 IF MB() = 1 THEN FILL MX()-2, MY()-2, 5, 5, 7\n"
    "140 K = KEY()\n"
    "150 IF K = 27 THEN END\n"
    "160 WAIT 16\n"
    "170 GOTO 130\n";
  basic_load_from_buffer(demo, (int)strlen(demo));
}

bool basic_load_file(const char *path) {
  FIL f;
  if (f_open(&f, path, FA_READ) != FR_OK) return false;
  char buf[BASIC_MAX_TEXT];
  UINT br = 0;
  f_read(&f, buf, sizeof(buf) - 1, &br);
  f_close(&f);
  buf[br] = '\0';
  basic_load_from_buffer(buf, (int)br);
  return true;
}

bool basic_save_file(const char *path) {
  FIL f;
  if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
  char line[180];
  for (int i = 0; i < s_line_count; i++) {
    int n = snprintf(line, sizeof(line), "%d %s\n", s_lines[i].num, &s_prog[s_lines[i].offset]);
    UINT bw = 0;
    f_write(&f, line, (UINT)n, &bw);
  }
  f_close(&f);
  return true;
}

void basic_list(void) {
  char buf[180];
  for (int i = 0; i < s_line_count; i++) {
    snprintf(buf, sizeof(buf), "%d %s\n", s_lines[i].num, &s_prog[s_lines[i].offset]);
    out_str(buf);
  }
}

static bool expect_comma(void) {
  skip_ws();
  if (*s_p == ',') { s_p++; return true; }
  return false;
}

static void exec_statement(void) {
  skip_ws();
  if (*s_p == '\0' || match_kw("REM")) return;

  if (match_kw("END") || match_kw("STOP")) {
    s_running = false;
    return;
  }

  if (match_kw("CLS")) {
    skip_ws();
    uint8_t c = VGA_BLACK;
    if (*s_p && *s_p != ':') c = (uint8_t)(eval_expr() & 7);
    vga_clear(c);
    return;
  }

  if (match_kw("COLOR")) {
    s_fg_color = (uint8_t)(eval_expr() & 7);
    return;
  }

  if (match_kw("PLOT")) {
    int32_t x = eval_expr(); expect_comma();
    int32_t y = eval_expr();
    uint8_t c = s_fg_color;
    if (expect_comma()) c = (uint8_t)(eval_expr() & 7);
    vga_pixel((int16_t)x, (int16_t)y, c);
    return;
  }

  if (match_kw("LINE")) {
    int32_t x0 = eval_expr(); expect_comma();
    int32_t y0 = eval_expr(); expect_comma();
    int32_t x1 = eval_expr(); expect_comma();
    int32_t y1 = eval_expr();
    uint8_t c = s_fg_color;
    if (expect_comma()) c = (uint8_t)(eval_expr() & 7);
    vga_line((int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1, c);
    return;
  }

  if (match_kw("RECT")) {
    int32_t x = eval_expr(); expect_comma();
    int32_t y = eval_expr(); expect_comma();
    int32_t w = eval_expr(); expect_comma();
    int32_t h = eval_expr();
    uint8_t c = s_fg_color;
    if (expect_comma()) c = (uint8_t)(eval_expr() & 7);
    vga_rect((int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, c);
    return;
  }

  if (match_kw("FILL")) {
    int32_t x = eval_expr(); expect_comma();
    int32_t y = eval_expr(); expect_comma();
    int32_t w = eval_expr(); expect_comma();
    int32_t h = eval_expr();
    uint8_t c = s_fg_color;
    if (expect_comma()) c = (uint8_t)(eval_expr() & 7);
    vga_fill_rect((int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, c);
    return;
  }

  if (match_kw("CIRCLE")) {
    int32_t x = eval_expr(); expect_comma();
    int32_t y = eval_expr(); expect_comma();
    int32_t r = eval_expr();
    uint8_t c = s_fg_color;
    if (expect_comma()) c = (uint8_t)(eval_expr() & 7);
    vga_circle((int16_t)x, (int16_t)y, (int16_t)r, c);
    return;
  }

  if (match_kw("TEXT")) {
    int32_t x = eval_expr(); expect_comma();
    int32_t y = eval_expr(); expect_comma();
    skip_ws();
    char txt[64] = {0};
    if (*s_p == '"') {
      s_p++;
      int ti = 0;
      while (*s_p && *s_p != '"' && ti < 63) txt[ti++] = *s_p++;
      if (*s_p == '"') s_p++;
      txt[ti] = '\0';
    }
    uint8_t c = s_fg_color;
    if (expect_comma()) c = (uint8_t)(eval_expr() & 7);
    vga_draw_str((int16_t)x, (int16_t)y, txt, c, 0xFFu);
    return;
  }

  if (match_kw("WAIT")) {
    int32_t ms = eval_expr();
    uint32_t start = HAL_GetTick();
    while ((int32_t)(HAL_GetTick() - start) < ms) {
      usb_input_task();
      mouse_state_t m;
      usb_mouse_get_state(&m);
      vga_set_cursor(m.x, m.y, true);
    }
    return;
  }

  if (match_kw("PRINT")) {
    bool newline = true;
    for (;;) {
      skip_ws();
      if (*s_p == '\0' || *s_p == ':') break;
      if (*s_p == '"') {
        s_p++;
        char buf[80];
        int bi = 0;
        while (*s_p && *s_p != '"' && bi < 79) buf[bi++] = *s_p++;
        buf[bi] = '\0';
        if (*s_p == '"') s_p++;
        out_str(buf);
      } else {
        char buf[24];
        snprintf(buf, sizeof(buf), "%ld", (long)eval_expr());
        out_str(buf);
      }
      skip_ws();
      if (*s_p == ';') {
        s_p++;
        newline = false;
      } else if (*s_p == ',') {
        s_p++;
        out_str(" ");
        newline = true;
      } else {
        newline = true;
        break;
      }
    }
    if (newline) out_str("\n");
    return;
  }

  if (match_kw("GOTO")) {
    int target = (int)eval_expr();
    int idx = find_line_idx(target);
    if (idx < 0) {
      out_str("ERR: BAD GOTO\n");
      s_error = true;
    } else {
      s_cur_idx = idx - 1;
    }
    return;
  }

  if (match_kw("GOSUB")) {
    int target = (int)eval_expr();
    int idx = find_line_idx(target);
    if (idx < 0 || s_gosub_sp >= MAX_GOSUB) {
      out_str("ERR: GOSUB\n");
      s_error = true;
    } else {
      s_gosub_stack[s_gosub_sp++] = s_cur_idx;
      s_cur_idx = idx - 1;
    }
    return;
  }

  if (match_kw("RETURN")) {
    if (s_gosub_sp <= 0) {
      out_str("ERR: RETURN\n");
      s_error = true;
    } else {
      s_cur_idx = s_gosub_stack[--s_gosub_sp];
    }
    return;
  }

  if (match_kw("FOR")) {
    skip_ws();
    char v = (char)toupper((unsigned char)*s_p++);
    skip_ws();
    if (*s_p == '=') s_p++;
    int32_t init_val = eval_expr();
    if (!match_kw("TO")) { s_error = true; return; }
    int32_t lim = eval_expr();
    int32_t stp = 1;
    if (match_kw("STEP")) stp = eval_expr();
    if (v >= 'A' && v <= 'Z') {
      s_vars[v - 'A'] = init_val;
      if (s_for_sp < MAX_FOR) {
        s_for_stack[s_for_sp].var = v;
        s_for_stack[s_for_sp].limit = lim;
        s_for_stack[s_for_sp].step = stp;
        s_for_stack[s_for_sp].line_idx = s_cur_idx;
        s_for_sp++;
      }
    }
    return;
  }

  if (match_kw("NEXT")) {
    skip_ws();
    char v = (isalpha((unsigned char)*s_p)) ? (char)toupper((unsigned char)*s_p++) : 0;
    if (s_for_sp > 0) {
      for_frame_t *fr = &s_for_stack[s_for_sp - 1];
      if (v == 0 || v == fr->var) {
        s_vars[fr->var - 'A'] += fr->step;
        bool cont = (fr->step >= 0) ? (s_vars[fr->var - 'A'] <= fr->limit)
                                    : (s_vars[fr->var - 'A'] >= fr->limit);
        if (cont) {
          s_cur_idx = fr->line_idx;
        } else {
          s_for_sp--;
        }
      }
    }
    return;
  }

  if (match_kw("IF")) {
    int32_t cond = eval_expr();
    match_kw("THEN");
    if (cond) {
      skip_ws();
      if (isdigit((unsigned char)*s_p)) {
        int target = atoi(s_p);
        int idx = find_line_idx(target);
        if (idx >= 0) s_cur_idx = idx - 1;
      } else {
        exec_statement();
      }
    }
    return;
  }

  match_kw("LET");
  skip_ws();
  if (isalpha((unsigned char)*s_p)) {
    char v = (char)toupper((unsigned char)*s_p++);
    skip_ws();
    if (*s_p == '=') {
      s_p++;
      s_vars[v - 'A'] = eval_expr();
      return;
    }
  }

  out_str("ERR: SYNTAX\n");
  s_error = true;
}

void basic_run(void) {
  if (s_line_count == 0) {
    out_str("NO PROGRAM\n");
    return;
  }
  s_running = true;
  s_error = false;
  s_cur_idx = 0;
  s_gosub_sp = 0;
  s_for_sp = 0;
  uint32_t iter = 0;

  while (s_running && !s_error && s_cur_idx >= 0 && s_cur_idx < s_line_count) {
    s_p = &s_prog[s_lines[s_cur_idx].offset];
    exec_statement();
    s_cur_idx++;

    if ((++iter & 0x0Fu) == 0u) {
      usb_input_task();
      mouse_state_t m;
      usb_mouse_get_state(&m);
      vga_set_cursor(m.x, m.y, true);
      if (usb_key_peek() == KEY_CTRL_C || HAL_GPIO_ReadPin(B1_Port, B1_Pin) == GPIO_PIN_RESET) {
        if (usb_key_peek() == KEY_CTRL_C) usb_key_pop();
        out_str("BREAK\n");
        break;
      }
    }
  }
}

const char *basic_get_text(int *out_len) {
  if (out_len) *out_len = s_prog_used;
  return s_prog;
}
