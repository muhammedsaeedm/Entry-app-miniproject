#ifndef BM_OLED_H_
#define BM_OLED_H_

#include <stdint.h>
#include <stdbool.h>

void    bm_oled_init(void);
void    bm_oled_step(void);
bool    bm_oled_is_present(void);
uint8_t bm_oled_get_addr(void);
void    bm_oled_set_page(uint8_t page);
uint8_t bm_oled_get_page(void);
void    bm_oled_next_page(void);
void    bm_oled_set_sh1106(bool is_sh1106);
bool    bm_oled_is_sh1106(void);

#endif
