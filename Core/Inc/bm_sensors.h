#ifndef BM_SENSORS_H_
#define BM_SENSORS_H_

#include <stdint.h>
#include <stdbool.h>

#define SENSOR_HIST_LEN 64u

typedef union {
  struct {
    uint16_t adc_ok      : 1;
    uint16_t bmp_ok      : 1;
    uint16_t bmp_is_bme  : 1;
    uint16_t sht_ok      : 1;
    uint16_t oled_ok     : 1;
    uint16_t sht_waiting : 1;
    uint16_t crc_fault   : 1;
    uint16_t temp_alarm  : 1;
    uint16_t reserved    : 8;
  } bits;
  uint16_t raw;
} bm_sensor_flags_t;

typedef struct {
  bm_sensor_flags_t flags;

  uint16_t vdda_mv;
  int16_t  mcu_temp_dc;
  uint16_t a2_raw;
  uint16_t a2_mv;
  uint16_t a3_raw;
  uint16_t a3_mv;

  uint8_t  bmp_addr;
  int16_t  bmp_temp_dc;
  uint32_t bmp_press_pa;
  int16_t  bmp_alt_m;

  uint8_t  sht_addr;
  int16_t  sht_temp_dc;
  uint16_t sht_rh_dp;
  int16_t  sht_dew_dc;
  uint32_t sht_crc_errs;

  uint8_t  i2c_addrs[16];
  uint8_t  i2c_count;
  uint32_t sample_count;
  int16_t  alarm_thresh_dc;

  int16_t  hist_temp_dc[SENSOR_HIST_LEN];
  uint16_t hist_rh_dp[SENSOR_HIST_LEN];
  uint8_t  hist_head;
  uint8_t  hist_count;
} bm_sensor_data_t;

void bm_sensors_init(void);
void bm_sensors_rescan(void);
bool bm_sensors_poll(void);
void bm_sensors_set_oled_present(bool ok);
void bm_sensors_set_alarm_dc(int16_t thresh_dc);
const bm_sensor_data_t *bm_sensors_get(void);
int16_t bm_sensors_best_temp_dc(void);

#endif
