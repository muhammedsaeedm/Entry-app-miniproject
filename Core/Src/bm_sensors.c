#include "bm_sensors.h"
#include "bm_i2c.h"
#include "stm32f4xx.h"
#include <string.h>

#define VREFINT_CAL_ADDR    ((const volatile uint16_t *)0x1FFF7A2Au)
#define TS_CAL1_ADDR        ((const volatile uint16_t *)0x1FFF7A2Cu)
#define TS_CAL2_ADDR        ((const volatile uint16_t *)0x1FFF7A2Eu)

#define ADC_CH_A2_PA4       4u
#define ADC_CH_A3_PB0       8u
#define ADC_CH_TEMP         16u
#define ADC_CH_VREFINT      17u

#define POLL_INTERVAL_CYC   (84000000u / 4u)
#define RESCAN_INTERVAL_CYC (84000000u * 3u)
#define SHT_CONV_CYC        (84000u * 22u)

typedef struct {
  uint16_t dig_T1;
  int16_t  dig_T2;
  int16_t  dig_T3;
  uint16_t dig_P1;
  int16_t  dig_P2;
  int16_t  dig_P3;
  int16_t  dig_P4;
  int16_t  dig_P5;
  int16_t  dig_P6;
  int16_t  dig_P7;
  int16_t  dig_P8;
  int16_t  dig_P9;
  int32_t  t_fine;
} bmp280_cal_t;

static bm_sensor_data_t s_data;
static bmp280_cal_t s_bmp_cal;
static uint32_t s_last_poll_cyc = 0u;
static uint32_t s_last_scan_cyc = 0u;
static uint32_t s_sht_trig_cyc  = 0u;

static void bm_adc_init(void) {
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
  RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
  (void)RCC->APB2ENR;

  GPIOA->MODER |=  (3u << (4u * 2u));
  GPIOA->PUPDR &= ~(3u << (4u * 2u));
  GPIOB->MODER |=  (3u << (0u * 2u));
  GPIOB->PUPDR &= ~(3u << (0u * 2u));

  ADC->CCR = ADC_CCR_ADCPRE_0 | ADC_CCR_TSVREFE;

  ADC1->CR1 = 0u;
  ADC1->CR2 = ADC_CR2_ADON;

  ADC1->SMPR2 |= (7u << (ADC_CH_A2_PA4 * 3u)) | (7u << (ADC_CH_A3_PB0 * 3u));
  ADC1->SMPR1 |= (7u << ((ADC_CH_TEMP - 10u) * 3u)) | (7u << ((ADC_CH_VREFINT - 10u) * 3u));

  bm_delay_us(20u);
  s_data.flags.bits.adc_ok = 1u;
}

static uint16_t bm_adc_read(uint8_t ch) {
  ADC1->SR = 0u;
  ADC1->SQR1 = 0u;
  ADC1->SQR3 = (uint32_t)(ch & 0x1Fu);
  ADC1->CR2 |= ADC_CR2_SWSTART;

  uint32_t start = bm_cycles();
  while ((ADC1->SR & ADC_SR_EOC) == 0u) {
    if ((uint32_t)(bm_cycles() - start) > 200000u) {
      return 0u;
    }
  }
  return (uint16_t)(ADC1->DR & 0x0FFFu);
}

static void sample_adc_channels(void) {
  uint16_t vref_raw = bm_adc_read(ADC_CH_VREFINT);
  uint16_t vref_cal = *VREFINT_CAL_ADDR;
  uint16_t vdda_mv = 3300u;

  if (vref_raw > 500u && vref_cal > 500u && vref_cal < 3500u) {
    vdda_mv = (uint16_t)((3300UL * (uint32_t)vref_cal) / (uint32_t)vref_raw);
    if (vdda_mv < 2500u || vdda_mv > 3700u) vdda_mv = 3300u;
  }
  s_data.vdda_mv = vdda_mv;

  uint16_t ts_raw = bm_adc_read(ADC_CH_TEMP);
  uint16_t ts_3v3 = (uint16_t)(((uint32_t)ts_raw * (uint32_t)vdda_mv) / 3300u);
  uint16_t cal1 = *TS_CAL1_ADDR;
  uint16_t cal2 = *TS_CAL2_ADDR;

  if (cal1 > 200u && cal2 > (cal1 + 100u) && cal2 < 4000u) {
    s_data.mcu_temp_dc = (int16_t)(300 + ((int32_t)ts_3v3 - (int32_t)cal1) * 800 / ((int32_t)cal2 - (int32_t)cal1));
  } else {
    int32_t vsense_mv = ((int32_t)ts_raw * (int32_t)vdda_mv) / 4095;
    s_data.mcu_temp_dc = (int16_t)(((vsense_mv - 760) * 4) + 250);
  }

  uint32_t sum2 = 0u, sum3 = 0u;
  for (int i = 0; i < 4; i++) {
    sum2 += bm_adc_read(ADC_CH_A2_PA4);
    sum3 += bm_adc_read(ADC_CH_A3_PB0);
  }
  s_data.a2_raw = (uint16_t)(sum2 >> 2);
  s_data.a3_raw = (uint16_t)(sum3 >> 2);
  s_data.a2_mv  = (uint16_t)(((uint32_t)s_data.a2_raw * vdda_mv) / 4095u);
  s_data.a3_mv  = (uint16_t)(((uint32_t)s_data.a3_raw * vdda_mv) / 4095u);
}

static bool bmp280_try_init(uint8_t addr) {
  uint8_t id = 0u;
  if (!bm_i2c_read_reg(addr, 0xD0u, &id, 1u)) return false;
  if (id != 0x58u && id != 0x60u && id != 0x56u && id != 0x57u) return false;

  uint8_t cal[24];
  if (!bm_i2c_read_reg(addr, 0x88u, cal, 24u)) return false;

  s_bmp_cal.dig_T1 = (uint16_t)(cal[0]  | ((uint16_t)cal[1] << 8));
  s_bmp_cal.dig_T2 = (int16_t) (cal[2]  | ((uint16_t)cal[3] << 8));
  s_bmp_cal.dig_T3 = (int16_t) (cal[4]  | ((uint16_t)cal[5] << 8));
  s_bmp_cal.dig_P1 = (uint16_t)(cal[6]  | ((uint16_t)cal[7] << 8));
  s_bmp_cal.dig_P2 = (int16_t) (cal[8]  | ((uint16_t)cal[9] << 8));
  s_bmp_cal.dig_P3 = (int16_t) (cal[10] | ((uint16_t)cal[11] << 8));
  s_bmp_cal.dig_P4 = (int16_t) (cal[12] | ((uint16_t)cal[13] << 8));
  s_bmp_cal.dig_P5 = (int16_t) (cal[14] | ((uint16_t)cal[15] << 8));
  s_bmp_cal.dig_P6 = (int16_t) (cal[16] | ((uint16_t)cal[17] << 8));
  s_bmp_cal.dig_P7 = (int16_t) (cal[18] | ((uint16_t)cal[19] << 8));
  s_bmp_cal.dig_P8 = (int16_t) (cal[20] | ((uint16_t)cal[21] << 8));
  s_bmp_cal.dig_P9 = (int16_t) (cal[22] | ((uint16_t)cal[23] << 8));

  (void)bm_i2c_write_reg(addr, 0xF5u, 0x48u);
  if (!bm_i2c_write_reg(addr, 0xF4u, 0x57u)) return false;

  s_data.bmp_addr = addr;
  s_data.flags.bits.bmp_ok = 1u;
  s_data.flags.bits.bmp_is_bme = (id == 0x60u) ? 1u : 0u;
  return true;
}

static bool bmp280_read(void) {
  if (!s_data.flags.bits.bmp_ok || s_data.bmp_addr == 0u) return false;
  uint8_t buf[6];
  if (!bm_i2c_read_reg(s_data.bmp_addr, 0xF7u, buf, 6u)) {
    s_data.flags.bits.bmp_ok = 0u;
    s_data.bmp_addr = 0u;
    return false;
  }

  int32_t adc_P = ((int32_t)buf[0] << 12) | ((int32_t)buf[1] << 4) | ((int32_t)buf[2] >> 4);
  int32_t adc_T = ((int32_t)buf[3] << 12) | ((int32_t)buf[4] << 4) | ((int32_t)buf[5] >> 4);

  int32_t v1 = ((((adc_T >> 3) - ((int32_t)s_bmp_cal.dig_T1 << 1))) *
                ((int32_t)s_bmp_cal.dig_T2)) >> 11;
  int32_t v2 = (((((adc_T >> 4) - ((int32_t)s_bmp_cal.dig_T1)) *
                  ((adc_T >> 4) - ((int32_t)s_bmp_cal.dig_T1))) >> 12) *
                ((int32_t)s_bmp_cal.dig_T3)) >> 14;
  s_bmp_cal.t_fine = v1 + v2;
  int32_t temp_c100 = (s_bmp_cal.t_fine * 5 + 128) >> 8;
  s_data.bmp_temp_dc = (int16_t)(temp_c100 / 10);

  int64_t p1 = (int64_t)s_bmp_cal.t_fine - 128000;
  int64_t p2 = p1 * p1 * (int64_t)s_bmp_cal.dig_P6;
  p2 = p2 + ((p1 * (int64_t)s_bmp_cal.dig_P5) << 17);
  p2 = p2 + (((int64_t)s_bmp_cal.dig_P4) << 35);
  p1 = ((p1 * p1 * (int64_t)s_bmp_cal.dig_P3) >> 8) + ((p1 * (int64_t)s_bmp_cal.dig_P2) << 12);
  p1 = (((((int64_t)1) << 47) + p1) * (int64_t)s_bmp_cal.dig_P1) >> 33;

  if (p1 == 0) return false;
  int64_t p = 1048576 - adc_P;
  p = (((p << 31) - p2) * 3125) / p1;
  p1 = (((int64_t)s_bmp_cal.dig_P9) * (p >> 13) * (p >> 13)) >> 25;
  p2 = (((int64_t)s_bmp_cal.dig_P8) * p) >> 19;
  p = ((p + p1 + p2) >> 8) + (((int64_t)s_bmp_cal.dig_P7) << 4);

  uint32_t pa = (uint32_t)(p >> 8);
  s_data.bmp_press_pa = pa;
  s_data.bmp_alt_m = (int16_t)(((int32_t)101325 - (int32_t)pa) * 843 / 10000);
  return true;
}

static uint8_t sht3x_crc8(const uint8_t *d, size_t len) {
  uint8_t crc = 0xFFu;
  for (size_t i = 0; i < len; i++) {
    crc ^= d[i];
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x31u) : (uint8_t)(crc << 1);
    }
  }
  return crc;
}

static bool sht3x_trigger(uint8_t addr) {
  const uint8_t cmd[2] = { 0x24u, 0x00u };
  return bm_i2c_write(addr, cmd, 2u);
}

static bool sht3x_try_init(uint8_t addr) {
  if (!bm_i2c_probe(addr)) return false;
  if (!sht3x_trigger(addr)) return false;
  bm_delay_us(18000u);

  uint8_t raw[6];
  if (!bm_i2c_read(addr, raw, 6u)) return false;
  if (sht3x_crc8(&raw[0], 2u) != raw[2] || sht3x_crc8(&raw[3], 2u) != raw[5]) {
    return false;
  }

  uint16_t rt  = ((uint16_t)raw[0] << 8) | raw[1];
  uint16_t rrh = ((uint16_t)raw[3] << 8) | raw[4];
  s_data.sht_addr    = addr;
  s_data.sht_temp_dc = (int16_t)(((int32_t)rt * 1750 / 65535) - 450);
  uint32_t rh = ((uint32_t)rrh * 1000u) / 65535u;
  s_data.sht_rh_dp   = (uint16_t)(rh > 1000u ? 1000u : rh);
  s_data.sht_dew_dc  = (int16_t)(s_data.sht_temp_dc - ((1000 - (int32_t)s_data.sht_rh_dp) / 5));
  s_data.flags.bits.sht_ok = 1u;
  s_data.flags.bits.sht_waiting = 0u;
  return true;
}

static void sht3x_step(void) {
  if (!s_data.flags.bits.sht_ok || s_data.sht_addr == 0u) return;

  if (!s_data.flags.bits.sht_waiting) {
    if (sht3x_trigger(s_data.sht_addr)) {
      s_sht_trig_cyc = bm_cycles();
      s_data.flags.bits.sht_waiting = 1u;
    } else {
      s_data.flags.bits.sht_ok = 0u;
      s_data.sht_addr = 0u;
    }
    return;
  }

  if ((uint32_t)(bm_cycles() - s_sht_trig_cyc) < SHT_CONV_CYC) {
    return;
  }
  s_data.flags.bits.sht_waiting = 0u;

  uint8_t raw[6];
  if (!bm_i2c_read(s_data.sht_addr, raw, 6u)) {
    s_data.flags.bits.sht_ok = 0u;
    s_data.sht_addr = 0u;
    return;
  }

  if (sht3x_crc8(&raw[0], 2u) != raw[2] || sht3x_crc8(&raw[3], 2u) != raw[5]) {
    s_data.sht_crc_errs++;
    s_data.flags.bits.crc_fault = 1u;
    return;
  }
  s_data.flags.bits.crc_fault = 0u;

  uint16_t rt  = ((uint16_t)raw[0] << 8) | raw[1];
  uint16_t rrh = ((uint16_t)raw[3] << 8) | raw[4];
  s_data.sht_temp_dc = (int16_t)(((int32_t)rt * 1750 / 65535) - 450);
  uint32_t rh = ((uint32_t)rrh * 1000u) / 65535u;
  s_data.sht_rh_dp   = (uint16_t)(rh > 1000u ? 1000u : rh);
  s_data.sht_dew_dc  = (int16_t)(s_data.sht_temp_dc - ((1000 - (int32_t)s_data.sht_rh_dp) / 5));
}

static void probe_missing_sensors(void) {
  s_last_scan_cyc = bm_cycles();
  bool found_new = false;
  if (!s_data.flags.bits.bmp_ok) {
    if (bmp280_try_init(0x76u) || bmp280_try_init(0x77u)) found_new = true;
  }
  if (!s_data.flags.bits.sht_ok) {
    if (sht3x_try_init(0x44u) || sht3x_try_init(0x45u)) found_new = true;
  }
  if (found_new) {
    s_data.i2c_count = bm_i2c_scan(s_data.i2c_addrs, 16u);
  }
}

void bm_sensors_rescan(void) {
  s_data.i2c_count = bm_i2c_scan(s_data.i2c_addrs, 16u);
  s_last_scan_cyc = bm_cycles();

  if (!s_data.flags.bits.bmp_ok) {
    if (!bmp280_try_init(0x76u)) {
      (void)bmp280_try_init(0x77u);
    }
  }
  if (!s_data.flags.bits.sht_ok) {
    if (!sht3x_try_init(0x44u)) {
      (void)sht3x_try_init(0x45u);
    }
  }
}

void bm_sensors_init(void) {
  memset(&s_data, 0, sizeof(s_data));
  s_data.alarm_thresh_dc = 350;

  bm_i2c_init();
  bm_adc_init();
  bm_sensors_rescan();
  sample_adc_channels();
  (void)bmp280_read();
  s_last_poll_cyc = bm_cycles();
}

void bm_sensors_set_oled_present(bool ok) {
  s_data.flags.bits.oled_ok = ok ? 1u : 0u;
}

void bm_sensors_set_alarm_dc(int16_t thresh_dc) {
  s_data.alarm_thresh_dc = thresh_dc;
}

int16_t bm_sensors_best_temp_dc(void) {
  if (s_data.flags.bits.sht_ok) return s_data.sht_temp_dc;
  if (s_data.flags.bits.bmp_ok) return s_data.bmp_temp_dc;
  return s_data.mcu_temp_dc;
}

bool bm_sensors_poll(void) {
  uint32_t now = bm_cycles();

  if (s_data.flags.bits.sht_ok && s_data.flags.bits.sht_waiting) {
    if ((uint32_t)(now - s_sht_trig_cyc) >= SHT_CONV_CYC) {
      sht3x_step();
      return true;
    }
    return false;
  }

  if ((!s_data.flags.bits.bmp_ok || !s_data.flags.bits.sht_ok) &&
      (uint32_t)(now - s_last_scan_cyc) >= RESCAN_INTERVAL_CYC) {
    probe_missing_sensors();
    return true;
  }

  if ((uint32_t)(now - s_last_poll_cyc) < (POLL_INTERVAL_CYC * 2u)) {
    return false;
  }
  s_last_poll_cyc = now;

  sample_adc_channels();
  bool did_i2c = bmp280_read();
  if (s_data.flags.bits.sht_ok && !s_data.flags.bits.sht_waiting) {
    sht3x_step();
    did_i2c = true;
  }

  int16_t best_t = bm_sensors_best_temp_dc();
  s_data.flags.bits.temp_alarm = (best_t >= s_data.alarm_thresh_dc) ? 1u : 0u;

  s_data.hist_temp_dc[s_data.hist_head] = best_t;
  s_data.hist_rh_dp[s_data.hist_head]   = s_data.flags.bits.sht_ok ? s_data.sht_rh_dp : (s_data.a2_mv / 4u);
  s_data.hist_head = (uint8_t)((s_data.hist_head + 1u) % SENSOR_HIST_LEN);
  if (s_data.hist_count < SENSOR_HIST_LEN) s_data.hist_count++;
  s_data.sample_count++;
  return did_i2c;
}

const bm_sensor_data_t *bm_sensors_get(void) {
  return &s_data;
}
