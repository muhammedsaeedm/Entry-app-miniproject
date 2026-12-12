#ifndef BM_I2C_H_
#define BM_I2C_H_

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

void     bm_timer_dwt_init(void);
void     bm_delay_us(uint32_t us);
uint32_t bm_cycles(void);

void     bm_i2c_init(void);
void     bm_i2c_recover(void);
bool     bm_i2c_probe(uint8_t addr7);
bool     bm_i2c_write(uint8_t addr7, const uint8_t *data, size_t len);
bool     bm_i2c_read(uint8_t addr7, uint8_t *data, size_t len);
bool     bm_i2c_write_reg(uint8_t addr7, uint8_t reg, uint8_t val);
bool     bm_i2c_read_reg(uint8_t addr7, uint8_t reg, uint8_t *buf, size_t len);
uint8_t  bm_i2c_scan(uint8_t *found_addrs, uint8_t max_count);
uint32_t bm_i2c_get_error_count(void);

#endif
