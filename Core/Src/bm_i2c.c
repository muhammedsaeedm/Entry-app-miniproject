#include "bm_i2c.h"
#include "stm32f4xx.h"

#define BM_SYSCLK_HZ      84000000u
#define BM_APB1_MHZ       42u
#define I2C_WAIT_CYCLES   400000u

static volatile uint32_t s_i2c_errors = 0u;

void bm_timer_dwt_init(void) {
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0u;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t bm_cycles(void) {
  return DWT->CYCCNT;
}

void bm_delay_us(uint32_t us) {
  if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0u) {
    bm_timer_dwt_init();
  }
  uint32_t start = DWT->CYCCNT;
  uint32_t ticks = us * (BM_SYSCLK_HZ / 1000000u);
  while ((uint32_t)(DWT->CYCCNT - start) < ticks) {
    __NOP();
  }
}

static bool wait_flag_set(volatile uint32_t *reg, uint32_t mask) {
  uint32_t start = DWT->CYCCNT;
  while (((*reg) & mask) == 0u) {
    if ((I2C1->SR1 & (I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO)) != 0u) {
      return false;
    }
    if ((uint32_t)(DWT->CYCCNT - start) > I2C_WAIT_CYCLES) {
      return false;
    }
  }
  return true;
}

static bool wait_busy_clear(void) {
  uint32_t start = DWT->CYCCNT;
  while ((I2C1->SR2 & I2C_SR2_BUSY) != 0u) {
    if ((uint32_t)(DWT->CYCCNT - start) > I2C_WAIT_CYCLES) {
      return false;
    }
  }
  return true;
}

static void i2c_config_pins_af(void) {
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
  (void)RCC->AHB1ENR;

  GPIOB->MODER   &= ~((3u << (8u * 2u)) | (3u << (9u * 2u)));
  GPIOB->MODER   |=  ((2u << (8u * 2u)) | (2u << (9u * 2u)));
  GPIOB->OTYPER  |=  ((1u << 8u) | (1u << 9u));
  GPIOB->OSPEEDR &= ~((3u << (8u * 2u)) | (3u << (9u * 2u)));
  GPIOB->PUPDR   &= ~((3u << (8u * 2u)) | (3u << (9u * 2u)));
  GPIOB->PUPDR   |=  ((1u << (8u * 2u)) | (1u << (9u * 2u)));
  GPIOB->AFR[1]  &= ~((0xFu << ((8u - 8u) * 4u)) | (0xFu << ((9u - 8u) * 4u)));
  GPIOB->AFR[1]  |=  ((4u   << ((8u - 8u) * 4u)) | (4u   << ((9u - 8u) * 4u)));
}

static void i2c_config_periph(void) {
  RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
  (void)RCC->APB1ENR;

  I2C1->CR1 = I2C_CR1_SWRST;
  bm_delay_us(10u);
  I2C1->CR1 = 0u;

  I2C1->CR2   = BM_APB1_MHZ;
  I2C1->CCR   = I2C_CCR_FS | 47u;
  I2C1->TRISE = 13u;
  I2C1->CR1   = I2C_CR1_PE;
}

void bm_i2c_recover(void) {
  I2C1->CR1 &= ~I2C_CR1_PE;
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;

  GPIOB->BSRR = (1u << 8u) | (1u << 9u);
  GPIOB->OTYPER |= (1u << 8u) | (1u << 9u);
  GPIOB->PUPDR  &= ~((3u << (8u * 2u)) | (3u << (9u * 2u)));
  GPIOB->PUPDR  |=  ((1u << (8u * 2u)) | (1u << (9u * 2u)));
  GPIOB->MODER  &= ~((3u << (8u * 2u)) | (3u << (9u * 2u)));
  GPIOB->MODER  |=  ((1u << (8u * 2u)) | (1u << (9u * 2u)));

  for (int i = 0; i < 9; i++) {
    if ((GPIOB->IDR & (1u << 9u)) != 0u) break;
    GPIOB->BSRR = (1u << (8u + 16u));
    bm_delay_us(6u);
    GPIOB->BSRR = (1u << 8u);
    bm_delay_us(6u);
  }

  GPIOB->BSRR = (1u << (9u + 16u));
  bm_delay_us(6u);
  GPIOB->BSRR = (1u << 8u);
  bm_delay_us(6u);
  GPIOB->BSRR = (1u << 9u);
  bm_delay_us(6u);

  i2c_config_pins_af();
  i2c_config_periph();
}

void bm_i2c_init(void) {
  bm_timer_dwt_init();
  i2c_config_pins_af();
  i2c_config_periph();
  if ((I2C1->SR2 & I2C_SR2_BUSY) != 0u) {
    bm_i2c_recover();
  }
}

static void i2c_abort(bool count_error) {
  I2C1->CR1 |= I2C_CR1_STOP;
  I2C1->CR1 &= ~I2C_CR1_POS;
  I2C1->SR1 &= ~(I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR);
  if (count_error) {
    s_i2c_errors++;
  }
}

static inline void i2c_lock_low_irqs(void) {

  __set_BASEPRI(2u << (8u - __NVIC_PRIO_BITS));
}

static inline void i2c_unlock_low_irqs(void) {
  __set_BASEPRI(0u);
}

static bool i2c_start_addr(uint8_t addr7, bool read_dir, bool count_err_on_nack) {
  if (!wait_busy_clear()) {
    bm_i2c_recover();
    if (!wait_busy_clear()) {
      if (count_err_on_nack) s_i2c_errors++;
      return false;
    }
  }

  I2C1->SR1 &= ~(I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR);
  I2C1->CR1 &= ~I2C_CR1_POS;
  I2C1->CR1 |= I2C_CR1_ACK | I2C_CR1_START;

  if (!wait_flag_set(&I2C1->SR1, I2C_SR1_SB)) {
    i2c_abort(count_err_on_nack);
    return false;
  }

  (void)I2C1->SR1;
  I2C1->DR = (uint8_t)((addr7 << 1) | (read_dir ? 1u : 0u));

  if (!wait_flag_set(&I2C1->SR1, I2C_SR1_ADDR)) {
    i2c_abort(count_err_on_nack);
    return false;
  }
  return true;
}

bool bm_i2c_probe(uint8_t addr7) {
  if (!i2c_start_addr(addr7, false, false)) {
    return false;
  }
  (void)I2C1->SR1;
  (void)I2C1->SR2;
  I2C1->CR1 |= I2C_CR1_STOP;
  (void)wait_busy_clear();
  return true;
}

bool bm_i2c_write(uint8_t addr7, const uint8_t *data, size_t len) {
  if (!i2c_start_addr(addr7, false, true)) {
    return false;
  }
  (void)I2C1->SR1;
  (void)I2C1->SR2;

  for (size_t i = 0; i < len; i++) {
    if (!wait_flag_set(&I2C1->SR1, I2C_SR1_TXE)) {
      i2c_abort(true);
      return false;
    }
    I2C1->DR = data[i];
  }

  if (len > 0u) {
    if (!wait_flag_set(&I2C1->SR1, I2C_SR1_BTF)) {
      i2c_abort(true);
      return false;
    }
  }

  I2C1->CR1 |= I2C_CR1_STOP;
  (void)wait_busy_clear();
  return true;
}

bool bm_i2c_read(uint8_t addr7, uint8_t *data, size_t len) {
  if (len == 0u || data == NULL) return false;

  if (!wait_busy_clear()) {
    bm_i2c_recover();
    if (!wait_busy_clear()) {
      s_i2c_errors++;
      return false;
    }
  }

  I2C1->SR1 &= ~(I2C_SR1_AF | I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_OVR);
  I2C1->CR1 &= ~I2C_CR1_POS;
  I2C1->CR1 |= I2C_CR1_ACK | I2C_CR1_START;

  if (!wait_flag_set(&I2C1->SR1, I2C_SR1_SB)) {
    i2c_abort(true);
    return false;
  }

  (void)I2C1->SR1;
  I2C1->DR = (uint8_t)((addr7 << 1) | 1u);

  if (len == 2u) {
    I2C1->CR1 |= I2C_CR1_POS;
  }

  if (!wait_flag_set(&I2C1->SR1, I2C_SR1_ADDR)) {
    i2c_abort(true);
    return false;
  }

  if (len == 1u) {
    I2C1->CR1 &= ~I2C_CR1_ACK;
    i2c_lock_low_irqs();
    (void)I2C1->SR1;
    (void)I2C1->SR2;
    I2C1->CR1 |= I2C_CR1_STOP;
    i2c_unlock_low_irqs();

    if (!wait_flag_set(&I2C1->SR1, I2C_SR1_RXNE)) {
      i2c_abort(true);
      return false;
    }
    data[0] = (uint8_t)I2C1->DR;
  } else if (len == 2u) {
    i2c_lock_low_irqs();
    (void)I2C1->SR1;
    (void)I2C1->SR2;
    I2C1->CR1 &= ~I2C_CR1_ACK;
    i2c_unlock_low_irqs();

    if (!wait_flag_set(&I2C1->SR1, I2C_SR1_BTF)) {
      i2c_abort(true);
      return false;
    }
    i2c_lock_low_irqs();
    I2C1->CR1 |= I2C_CR1_STOP;
    data[0] = (uint8_t)I2C1->DR;
    i2c_unlock_low_irqs();
    data[1] = (uint8_t)I2C1->DR;
    I2C1->CR1 &= ~I2C_CR1_POS;
  } else {
    (void)I2C1->SR1;
    (void)I2C1->SR2;

    size_t i = 0u;
    while (i + 3u < len) {
      if (!wait_flag_set(&I2C1->SR1, I2C_SR1_RXNE)) {
        i2c_abort(true);
        return false;
      }
      data[i++] = (uint8_t)I2C1->DR;
    }

    if (!wait_flag_set(&I2C1->SR1, I2C_SR1_BTF)) {
      i2c_abort(true);
      return false;
    }
    I2C1->CR1 &= ~I2C_CR1_ACK;
    i2c_lock_low_irqs();
    data[i++] = (uint8_t)I2C1->DR;
    I2C1->CR1 |= I2C_CR1_STOP;
    i2c_unlock_low_irqs();
    data[i++] = (uint8_t)I2C1->DR;

    if (!wait_flag_set(&I2C1->SR1, I2C_SR1_RXNE)) {
      i2c_abort(true);
      return false;
    }
    data[i++] = (uint8_t)I2C1->DR;
  }

  (void)wait_busy_clear();
  return true;
}

bool bm_i2c_write_reg(uint8_t addr7, uint8_t reg, uint8_t val) {
  uint8_t buf[2] = { reg, val };
  return bm_i2c_write(addr7, buf, 2u);
}

bool bm_i2c_read_reg(uint8_t addr7, uint8_t reg, uint8_t *buf, size_t len) {

  if (!bm_i2c_write(addr7, &reg, 1u)) {
    return false;
  }
  return bm_i2c_read(addr7, buf, len);
}

uint8_t bm_i2c_scan(uint8_t *found_addrs, uint8_t max_count) {
  uint8_t count = 0u;
  for (uint8_t addr = 0x03u; addr <= 0x77u; addr++) {
    if (bm_i2c_probe(addr)) {
      if (found_addrs && count < max_count) {
        found_addrs[count] = addr;
      }
      count++;
    }
  }
  return count;
}

uint32_t bm_i2c_get_error_count(void) {
  return s_i2c_errors;
}
