#include "vga.h"
#include "main.h"
#include "font6x8.h"
#include <string.h>

/* ============================================================================
 * Hardware-Synchronized 3-Bit VGA Engine (STM32F401RE @ 84 MHz)
 *   - 640x480 @ 60 Hz signal timing (2670 ticks/line = 31.786us, 525 lines)
 *   - 320x240 4bpp framebuffer (38,400 bytes) doubled vertically & horizontally
 *   - TIM2 CH1 (PA0) drives HSYNC in hardware; TIM2 CH2 OC2REF triggers TIM1
 *   - TIM1 (ARR=5 -> 14.0 MHz pixel clock) triggers DMA2_Stream5 (Ch6)
 *   - DMA2 writes 324 bytes (320 pixels + 4 trailing black) -> GPIOC->ODR[7:0]
 *   - Zero CPU interrupt jitter; mouse cursor composited live on scanlines
 * ========================================================================== */

#define LINE_TICKS          2670u
#define HSYNC_TICKS         320u
#define ACTIVE_START_TICK   587u
#define PIXEL_CYCLES        6u
#define DMA_LINE_BYTES      324u

#define V_ACTIVE_LINES      480u
#define V_FP_LINES          10u
#define V_SYNC_LINES        2u
#define V_TOTAL_LINES       525u

/* 320 x 240 x 4bpp packed (low nibble = even x, high nibble = odd x) */
static uint8_t s_fb[VGA_HEIGHT][VGA_STRIDE];

/* Double-buffered scanline DMA output (4-byte aligned for DMA2 FIFO word reads) */
static uint8_t s_linebuf[2][DMA_LINE_BYTES] __attribute__((aligned(4)));

/* 256-entry nibble -> 2 RGB bytes unpack lookup table */
static uint16_t s_unpack_lut[256];

/* Live mouse cursor overlay (zero framebuffer flicker) */
static volatile int16_t s_cur_x = 160;
static volatile int16_t s_cur_y = 120;
static volatile bool s_cur_vis = true;

/* 10x14 classic arrow pointer: 0=transparent, 1=black outline, 2=white fill */
#define CUR_W 10
#define CUR_H 14
static const uint8_t s_cursor_bmp[CUR_H][CUR_W] = {
  {1,0,0,0,0,0,0,0,0,0},
  {1,1,0,0,0,0,0,0,0,0},
  {1,2,1,0,0,0,0,0,0,0},
  {1,2,2,1,0,0,0,0,0,0},
  {1,2,2,2,1,0,0,0,0,0},
  {1,2,2,2,2,1,0,0,0,0},
  {1,2,2,2,2,2,1,0,0,0},
  {1,2,2,2,2,2,2,1,0,0},
  {1,2,2,2,2,2,2,2,1,0},
  {1,2,2,2,2,1,1,1,1,1},
  {1,2,1,1,2,1,0,0,0,0},
  {1,1,0,0,1,2,1,0,0,0},
  {0,0,0,0,1,2,1,0,0,0},
  {0,0,0,0,0,1,0,0,0,0},
};

static volatile uint16_t s_vga_line = 0;
static volatile uint32_t s_frame_count = 0;

/* Fast unpack of 160 packed bytes -> 320 RGB bytes + optional cursor overlay */
static void prepare_scanline(uint16_t row, uint8_t *dst) {
  const uint8_t *src = s_fb[row];
  uint16_t *dst16 = (uint16_t *)dst;

  for (int i = 0; i < VGA_STRIDE; i += 4) {
    dst16[i + 0] = s_unpack_lut[src[i + 0]];
    dst16[i + 1] = s_unpack_lut[src[i + 1]];
    dst16[i + 2] = s_unpack_lut[src[i + 2]];
    dst16[i + 3] = s_unpack_lut[src[i + 3]];
  }

  /* Overlay mouse cursor on the fly */
  if (s_cur_vis) {
    int16_t cy = s_cur_y;
    int16_t dy = (int16_t)row - cy;
    if (dy >= 0 && dy < CUR_H) {
      int16_t cx = s_cur_x;
      const uint8_t *crow = s_cursor_bmp[dy];
      for (int16_t dx = 0; dx < CUR_W; dx++) {
        uint8_t p = crow[dx];
        if (p != 0) {
          int16_t px = cx + dx;
          if (px >= 0 && px < VGA_WIDTH) {
            dst[px] = (p == 2) ? VGA_WHITE : VGA_BLACK;
          }
        }
      }
    }
  }
}

static inline void arm_line_dma(uint8_t *buf) {
  /* Ensure TIM1 is halted and reset before re-arming */
  TIM1->CR1 &= ~TIM_CR1_CEN;
  TIM1->CNT = 0;
  TIM1->SR = 0;

  /* Disable DMA2 Stream5 cleanly */
  DMA2_Stream5->CR &= ~DMA_SxCR_EN;
  while (DMA2_Stream5->CR & DMA_SxCR_EN) {}

  /* Clear all Stream 5 flags */
  DMA2->HIFCR = DMA_HIFCR_CTCIF5 | DMA_HIFCR_CHTIF5 | DMA_HIFCR_CTEIF5 |
                DMA_HIFCR_CDMEIF5 | DMA_HIFCR_CFEIF5;

  DMA2_Stream5->M0AR = (uint32_t)buf;
  DMA2_Stream5->NDTR = DMA_LINE_BYTES;
  DMA2_Stream5->CR |= DMA_SxCR_EN;

  /* TIM1 will start on TIM2_TRGO rising edge at tick ACTIVE_START_TICK */
  TIM1->DIER |= TIM_DIER_UDE;
}

void vga_tim2_irq_handler(void) {
  if ((TIM2->SR & TIM_SR_UIF) == 0u) return;
  TIM2->SR = ~TIM_SR_UIF;

  uint16_t line = s_vga_line + 1u;
  if (line >= V_TOTAL_LINES) {
    line = 0u;
    s_frame_count++;
  }
  s_vga_line = line;

  /* VSYNC active-low pulse on lines 490..491 */
  if (line == (V_ACTIVE_LINES + V_FP_LINES)) {
    VGA_VSYNC_Port->BSRR = (uint32_t)VGA_VSYNC_Pin << 16;
  } else if (line == (V_ACTIVE_LINES + V_FP_LINES + V_SYNC_LINES)) {
    VGA_VSYNC_Port->BSRR = VGA_VSYNC_Pin;
  }

  if (line < V_ACTIVE_LINES) {
    uint16_t row = line >> 1;
    arm_line_dma(s_linebuf[row & 1u]);

    /* Unpack next row during odd line (while identical even line buffer plays) */
    if ((line & 1u) && (row + 1u) < VGA_HEIGHT) {
      prepare_scanline(row + 1u, s_linebuf[(row + 1u) & 1u]);
    }
  } else if (line == (V_TOTAL_LINES - 1u)) {
    /* Preload row 0 before active frame begins */
    prepare_scanline(0u, s_linebuf[0]);
  }
}

void vga_dma_irq_handler(void) {
  if (DMA2->HISR & DMA_HISR_TCIF5) {
    DMA2->HIFCR = DMA_HIFCR_CTCIF5;
    TIM1->CR1 &= ~TIM_CR1_CEN;
    TIM1->DIER &= ~TIM_DIER_UDE;
    /* Keep RGB lines black during blanking */
    *(volatile uint8_t *)&VGA_RGB_Port->ODR = 0u;
  }
}

void vga_init(void) {
  /* Build 256-entry nibble unpack LUT */
  for (int i = 0; i < 256; i++) {
    uint8_t lo = (uint8_t)(i & 0x07);
    uint8_t hi = (uint8_t)((i >> 4) & 0x07);
    s_unpack_lut[i] = (uint16_t)lo | ((uint16_t)hi << 8);
  }

  memset(s_fb, 0, sizeof(s_fb));
  memset(s_linebuf, 0, sizeof(s_linebuf));

  /* Enable clocks */
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_TIM1_CLK_ENABLE();
  __HAL_RCC_TIM2_CLK_ENABLE();
  __HAL_RCC_DMA2_CLK_ENABLE();

  /* Configure PC0, PC1, PC2 as push-pull outputs (R, G, B) */
  GPIO_InitTypeDef gpio = {0};
  gpio.Pin = VGA_R_Pin | VGA_G_Pin | VGA_B_Pin;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  HAL_GPIO_Init(VGA_RGB_Port, &gpio);
  *(volatile uint8_t *)&VGA_RGB_Port->ODR = 0u;

  /* Configure PA0 as TIM2_CH1 (HSYNC) */
  gpio.Pin = VGA_HSYNC_Pin;
  gpio.Mode = GPIO_MODE_AF_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  gpio.Alternate = GPIO_AF1_TIM2;
  HAL_GPIO_Init(VGA_HSYNC_Port, &gpio);

  /* Configure PA1 as VSYNC output (idle HIGH) */
  gpio.Pin = VGA_VSYNC_Pin;
  gpio.Mode = GPIO_MODE_OUTPUT_PP;
  gpio.Pull = GPIO_NOPULL;
  gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  HAL_GPIO_Init(VGA_VSYNC_Port, &gpio);
  HAL_GPIO_WritePin(VGA_VSYNC_Port, VGA_VSYNC_Pin, GPIO_PIN_SET);

  /* Configure DMA2 Stream 5 Channel 6 (TIM1_UP -> low byte of GPIOC->ODR) */
  DMA2_Stream5->CR = 0u;
  while (DMA2_Stream5->CR & DMA_SxCR_EN) {}
  DMA2_Stream5->PAR  = (uint32_t)(&VGA_RGB_Port->ODR);
  DMA2_Stream5->M0AR = (uint32_t)s_linebuf[0];
  DMA2_Stream5->NDTR = DMA_LINE_BYTES;
  DMA2_Stream5->FCR  = DMA_SxFCR_DMDIS | DMA_SxFCR_FTH_0; /* FIFO enabled, 1/2 full */
  DMA2_Stream5->CR   = (6u << DMA_SxCR_CHSEL_Pos) |       /* Channel 6 = TIM1_UP */
                       DMA_SxCR_PL_0 | DMA_SxCR_PL_1 |    /* Very high priority */
                       DMA_SxCR_MSIZE_1 |                 /* Memory 32-bit word */
                       DMA_SxCR_MINC |                    /* Increment memory */
                       DMA_SxCR_DIR_0 |                   /* Memory to peripheral */
                       DMA_SxCR_TCIE;                     /* Transfer complete IRQ */

  NVIC_SetPriority(DMA2_Stream5_IRQn, 1u);
  NVIC_EnableIRQ(DMA2_Stream5_IRQn);

  /* Configure TIM1 as Slave Trigger Mode on ITR1 (TIM2_TRGO), 14 MHz pixel rate */
  TIM1->CR1   = 0u;
  TIM1->PSC   = 0u;
  TIM1->ARR   = PIXEL_CYCLES - 1u; /* 6 cycles @ 84 MHz = 14.0 MHz */
  TIM1->RCR   = 0u;
  TIM1->SMCR  = TIM_TS_ITR1 | TIM_SLAVEMODE_TRIGGER;
  TIM1->EGR   = TIM_EGR_UG;
  TIM1->SR    = 0u;

  /* Configure TIM2: 2670 ticks/line (31.46 kHz), CH1=HSYNC, CH2=TRGO at tick 587 */
  TIM2->CR1   = 0u;
  TIM2->PSC   = 0u;
  TIM2->ARR   = LINE_TICKS - 1u;
  TIM2->CCR1  = HSYNC_TICKS;
  TIM2->CCR2  = ACTIVE_START_TICK;
  /* CH1 = PWM2 (LOW during 0..319, HIGH 320..2669), CH2 = PWM2 (rising edge at 587) */
  TIM2->CCMR1 = (TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1M_0 | TIM_CCMR1_OC1PE) |
                (TIM_CCMR1_OC2M_2 | TIM_CCMR1_OC2M_1 | TIM_CCMR1_OC2M_0 | TIM_CCMR1_OC2PE);
  TIM2->CCER  = TIM_CCER_CC1E;
  TIM2->CR2   = TIM_TRGO_OC2REF;
  TIM2->EGR   = TIM_EGR_UG;
  TIM2->SR    = 0u;
  TIM2->DIER  = TIM_DIER_UIE;

  NVIC_SetPriority(TIM2_IRQn, 0u);
  NVIC_EnableIRQ(TIM2_IRQn);

  prepare_scanline(0u, s_linebuf[0]);
  s_vga_line = V_TOTAL_LINES - 1u;
  TIM2->CR1 |= TIM_CR1_CEN;
}

void vga_set_cursor(int16_t x, int16_t y, bool visible) {
  if (x < 0) x = 0;
  if (x >= VGA_WIDTH) x = VGA_WIDTH - 1;
  if (y < 0) y = 0;
  if (y >= VGA_HEIGHT) y = VGA_HEIGHT - 1;
  s_cur_x = x;
  s_cur_y = y;
  s_cur_vis = visible;
}

uint32_t vga_get_frame_count(void) {
  return s_frame_count;
}

void vga_wait_vsync(void) {
  uint32_t f = s_frame_count;
  while (s_frame_count == f) {
    __WFI();
  }
}

bool vga_in_vblank(void) {
  /* Active lines 0..479; line 524 preloads row 0. Lines 480..496 give >=890us quiet I2C window */
  uint16_t line = s_vga_line;
  return (line >= 480u && line <= 496u);
}

void vga_clear(uint8_t color) {
  uint8_t c = color & 0x07u;
  uint8_t packed = (uint8_t)(c | (c << 4));
  memset(s_fb, packed, sizeof(s_fb));
}

void vga_pixel(int16_t x, int16_t y, uint8_t color) {
  if ((uint16_t)x >= VGA_WIDTH || (uint16_t)y >= VGA_HEIGHT) return;
  uint8_t c = color & 0x07u;
  uint8_t *p = &s_fb[y][x >> 1];
  if (x & 1) {
    *p = (uint8_t)((*p & 0x0Fu) | (c << 4));
  } else {
    *p = (uint8_t)((*p & 0xF0u) | c);
  }
}

uint8_t vga_get_pixel(int16_t x, int16_t y) {
  if ((uint16_t)x >= VGA_WIDTH || (uint16_t)y >= VGA_HEIGHT) return 0u;
  uint8_t b = s_fb[y][x >> 1];
  return (x & 1) ? ((b >> 4) & 0x07u) : (b & 0x07u);
}

void vga_hline(int16_t x, int16_t y, int16_t w, uint8_t color) {
  if ((uint16_t)y >= VGA_HEIGHT || w <= 0) return;
  int16_t x2 = x + w;
  if (x < 0) x = 0;
  if (x2 > VGA_WIDTH) x2 = VGA_WIDTH;
  if (x >= x2) return;

  uint8_t c = color & 0x07u;
  uint8_t packed = (uint8_t)(c | (c << 4));
  uint8_t *row = s_fb[y];

  if (x & 1) {
    vga_pixel(x, y, c);
    x++;
  }
  int16_t pairs = (x2 - x) >> 1;
  if (pairs > 0) {
    memset(&row[x >> 1], packed, (size_t)pairs);
    x += (int16_t)(pairs << 1);
  }
  if (x < x2) {
    vga_pixel(x, y, c);
  }
}

void vga_vline(int16_t x, int16_t y, int16_t h, uint8_t color) {
  if ((uint16_t)x >= VGA_WIDTH || h <= 0) return;
  int16_t y2 = y + h;
  if (y < 0) y = 0;
  if (y2 > VGA_HEIGHT) y2 = VGA_HEIGHT;
  uint8_t c = color & 0x07u;
  uint8_t mask = (x & 1) ? 0x0Fu : 0xF0u;
  uint8_t val  = (x & 1) ? (uint8_t)(c << 4) : c;
  int16_t bx = x >> 1;
  for (int16_t yy = y; yy < y2; yy++) {
    s_fb[yy][bx] = (uint8_t)((s_fb[yy][bx] & mask) | val);
  }
}

void vga_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color) {
  if (w <= 0 || h <= 0) return;
  vga_hline(x, y, w, color);
  vga_hline(x, y + h - 1, w, color);
  vga_vline(x, y, h, color);
  vga_vline(x + w - 1, y, h, color);
}

void vga_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color) {
  if (w <= 0 || h <= 0) return;
  int16_t y2 = y + h;
  if (y < 0) y = 0;
  if (y2 > VGA_HEIGHT) y2 = VGA_HEIGHT;
  for (int16_t yy = y; yy < y2; yy++) {
    vga_hline(x, yy, w, color);
  }
}

void vga_stipple_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t c0, uint8_t c1) {
  if (w <= 0 || h <= 0) return;
  int16_t x2 = x + w, y2 = y + h;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x2 > VGA_WIDTH) x2 = VGA_WIDTH;
  if (y2 > VGA_HEIGHT) y2 = VGA_HEIGHT;
  c0 &= 0x07u;
  c1 &= 0x07u;
  uint8_t even_row = (uint8_t)(c0 | (c1 << 4));
  uint8_t odd_row  = (uint8_t)(c1 | (c0 << 4));

  for (int16_t yy = y; yy < y2; yy++) {
    int16_t xx = x;
    if (xx & 1) {
      vga_pixel(xx, yy, ((xx ^ yy) & 1) ? c1 : c0);
      xx++;
    }
    int16_t pairs = (x2 - xx) >> 1;
    if (pairs > 0) {
      memset(&s_fb[yy][xx >> 1], (yy & 1) ? odd_row : even_row, (size_t)pairs);
      xx += (int16_t)(pairs << 1);
    }
    if (xx < x2) {
      vga_pixel(xx, yy, ((xx ^ yy) & 1) ? c1 : c0);
    }
  }
}

void vga_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color) {
  int16_t dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
  int16_t sx = (x0 < x1) ? 1 : -1;
  int16_t dy = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
  int16_t sy = (y0 < y1) ? 1 : -1;
  int16_t err = dx + dy;
  for (;;) {
    vga_pixel(x0, y0, color);
    if (x0 == x1 && y0 == y1) break;
    int16_t e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void vga_circle(int16_t cx, int16_t cy, int16_t r, uint8_t color) {
  int16_t x = r, y = 0, err = 1 - r;
  while (x >= y) {
    vga_pixel(cx + x, cy + y, color);
    vga_pixel(cx + y, cy + x, color);
    vga_pixel(cx - y, cy + x, color);
    vga_pixel(cx - x, cy + y, color);
    vga_pixel(cx - x, cy - y, color);
    vga_pixel(cx - y, cy - x, color);
    vga_pixel(cx + y, cy - x, color);
    vga_pixel(cx + x, cy - y, color);
    y++;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      x--;
      err += 2 * (y - x + 1);
    }
  }
}

void vga_draw_char(int16_t x, int16_t y, char c, uint8_t fg, uint8_t bg) {
  if (c < 32 || c > 127) c = '?';
  const uint8_t *glyph = font6x8[(uint8_t)c - 32];
  for (int col = 0; col < 6; col++) {
    uint8_t bits = (col < 5) ? glyph[col] : 0u;
    for (int row = 0; row < 8; row++) {
      if (bits & (1u << row)) {
        vga_pixel(x + col, y + row, fg);
      } else if (bg != 0xFFu) {
        vga_pixel(x + col, y + row, bg);
      }
    }
  }
}

void vga_draw_str(int16_t x, int16_t y, const char *s, uint8_t fg, uint8_t bg) {
  while (*s) {
    vga_draw_char(x, y, *s++, fg, bg);
    x += 6;
  }
}

void vga_draw_str_n(int16_t x, int16_t y, const char *s, int max_chars, uint8_t fg, uint8_t bg) {
  for (int i = 0; i < max_chars && s[i]; i++) {
    vga_draw_char(x, y, s[i], fg, bg);
    x += 6;
  }
}
