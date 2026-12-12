#ifndef VGA_H_
#define VGA_H_

#include <stdint.h>
#include <stdbool.h>

#define VGA_WIDTH   320
#define VGA_HEIGHT  240
#define VGA_STRIDE  (VGA_WIDTH / 2)

/* 3-bit RGB palette: bit0=Red (PC0), bit1=Green (PC1), bit2=Blue (PC2) */
typedef enum {
  VGA_BLACK   = 0,
  VGA_RED     = 1,
  VGA_GREEN   = 2,
  VGA_YELLOW  = 3,
  VGA_BLUE    = 4,
  VGA_MAGENTA = 5,
  VGA_CYAN    = 6,
  VGA_WHITE   = 7
} vga_color_t;

void vga_init(void);
void vga_set_cursor(int16_t x, int16_t y, bool visible);
uint32_t vga_get_frame_count(void);
void vga_wait_vsync(void);
bool vga_in_vblank(void);

/* 2D drawing primitives into 320x240 4bpp framebuffer */
void vga_clear(uint8_t color);
void vga_pixel(int16_t x, int16_t y, uint8_t color);
uint8_t vga_get_pixel(int16_t x, int16_t y);
void vga_hline(int16_t x, int16_t y, int16_t w, uint8_t color);
void vga_vline(int16_t x, int16_t y, int16_t h, uint8_t color);
void vga_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color);
void vga_fill_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t color);
void vga_stipple_rect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t c0, uint8_t c1);
void vga_line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color);
void vga_circle(int16_t cx, int16_t cy, int16_t r, uint8_t color);

/* 6x8 text rendering (transparent background if bg == 0xFF) */
void vga_draw_char(int16_t x, int16_t y, char c, uint8_t fg, uint8_t bg);
void vga_draw_str(int16_t x, int16_t y, const char *s, uint8_t fg, uint8_t bg);
void vga_draw_str_n(int16_t x, int16_t y, const char *s, int max_chars, uint8_t fg, uint8_t bg);

#endif /* VGA_H_ */
