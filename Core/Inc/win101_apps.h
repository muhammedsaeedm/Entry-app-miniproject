#ifndef WIN101_APPS_H_
#define WIN101_APPS_H_

#include <stdint.h>
#include <stdbool.h>

typedef struct {
  int16_t x, y, w, h;
} win_rect_t;

void w1_clock_draw(const win_rect_t *r);

void w1_calc_init(void);
void w1_calc_draw(const win_rect_t *r);
bool w1_calc_click(const win_rect_t *r, int16_t mx, int16_t my);
bool w1_calc_key(uint16_t k);

void w1_reversi_init(void);
void w1_reversi_draw(const win_rect_t *r);
bool w1_reversi_click(const win_rect_t *r, int16_t mx, int16_t my);
bool w1_reversi_key(uint16_t k);

void w1_gpio_set(uint8_t ch, bool on);
bool w1_gpio_get(uint8_t ch);
void w1_gpio_step(void);
void w1_gpio_draw(const win_rect_t *r);
bool w1_gpio_click(const win_rect_t *r, int16_t mx, int16_t my);
bool w1_gpio_key(uint16_t k);

void w1_halos_draw(const win_rect_t *r, bool sd_ok, uint32_t sd_mb);

void w1_sensors_step(void);
void w1_sensors_draw(const win_rect_t *r);
bool w1_sensors_click(const win_rect_t *r, int16_t mx, int16_t my);
bool w1_sensors_key(uint16_t k);

#endif
