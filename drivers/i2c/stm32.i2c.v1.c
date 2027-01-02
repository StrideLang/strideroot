/*
 * Standalone Stride I2C driver for ip: "stm32.i2c.v1" (STM32F1/F2/F4).
 * Compiled and linked on demand only when an active i2cPort uses stm32.i2c.v1.
 */

#include "stm32_i2c_common.h"

/* SCL = clock / (2 * CCR) up to 100 kHz and, with DUTY 0, clock / (3 * CCR)
 * above (RM0090 27.6.8). CCR is 12 bits, at least 4 below 100 kHz. */
#define I2C_V1_STANDARD(speed) ((speed) <= 100000UL)
#define I2C_V1_DIVIDER(speed) (I2C_V1_STANDARD(speed) ? 2UL : 3UL)
#define I2C_V1_CCR_VALUE(clock, speed) \
  (((clock) + I2C_V1_DIVIDER(speed) * (speed) / 2UL) / \
   (I2C_V1_DIVIDER(speed) * (speed)))

#define I2C_V1_CHECK(port, clock, speed) \
  _Static_assert((clock) >= 2000000UL && (clock) < 51000000UL, \
                 port ": stm32.i2c.v1 needs a clock of 2 to 50 MHz"); \
  _Static_assert((speed) > 0UL && (speed) <= 400000UL, \
                 port ": stm32.i2c.v1 runs at up to 400 kHz"); \
  _Static_assert(I2C_V1_STANDARD(speed) || (clock) >= 4000000UL, \
                 port ": stm32.i2c.v1 needs a clock of at least 4 MHz to " \
                      "run above 100 kHz"); \
  _Static_assert(I2C_V1_CCR_VALUE(clock, speed) <= 0xFFFUL, \
                 port ": stm32.i2c.v1 can't run this slowly from its clock");
#ifdef STRIDE_I2C_CHECK_stm32_i2c_v1
STRIDE_I2C_CHECK_stm32_i2c_v1(I2C_V1_CHECK)
#endif

#define I2C_V1_CR1(b) STRIDE_REG((b) + 0x00UL)
#define I2C_V1_CR2(b) STRIDE_REG((b) + 0x04UL)
#define I2C_V1_DR(b) STRIDE_REG((b) + 0x10UL)
#define I2C_V1_SR1(b) STRIDE_REG((b) + 0x14UL)
#define I2C_V1_SR2(b) STRIDE_REG((b) + 0x18UL)
#define I2C_V1_CCR(b) STRIDE_REG((b) + 0x1CUL)
#define I2C_V1_TRISE(b) STRIDE_REG((b) + 0x20UL)

#define I2C_V1_CR1_PE (1UL << 0)
#define I2C_V1_CR1_SWRST (1UL << 15)
#define I2C_V1_CCR_FAST (1UL << 15)

#define I2C_V1_CR1_START (1UL << 8)
#define I2C_V1_CR1_STOP (1UL << 9)
#define I2C_V1_CR1_ACK (1UL << 10)
#define I2C_V1_CR1_POS (1UL << 11)

#define I2C_V1_SR1_SB (1UL << 0)
#define I2C_V1_SR1_ADDR (1UL << 1)
#define I2C_V1_SR1_BTF (1UL << 2)
#define I2C_V1_SR1_RXNE (1UL << 6)
#define I2C_V1_SR1_TXE (1UL << 7)
#define I2C_V1_SR1_BERR (1UL << 8)
#define I2C_V1_SR1_ARLO (1UL << 9)
#define I2C_V1_SR1_AF (1UL << 10)
#define I2C_V1_SR1_ERRORS (I2C_V1_SR1_BERR | I2C_V1_SR1_ARLO | I2C_V1_SR1_AF)
#define I2C_V1_SR2_BUSY (1UL << 1)

static stride_status_t i2c_v1_wait_sr1(const stride_i2c_bus_t *b, uint32_t flag,
                                       uint32_t start_ms) {
  const uint32_t base = b->base;
  while ((I2C_V1_SR1(base) & flag) == 0u) {
    uint32_t sr1 = I2C_V1_SR1(base);
    if ((sr1 & I2C_V1_SR1_ERRORS) != 0u) {
      I2C_V1_SR1(base) = sr1 & ~I2C_V1_SR1_ERRORS;
      I2C_V1_CR1(base) |= I2C_V1_CR1_STOP;
      return STRIDE_STATUS_IO_ERROR;
    }
    if (stride_i2c_timed_out(start_ms, b->timeout_ms)) {
      __stride_stm32_i2c_recover_bus(b);
      return STRIDE_STATUS_TIMEOUT;
    }
  }
  return STRIDE_STATUS_OK;
}

static bool i2c_v1_configure(const stride_i2c_bus_t *b) {
  const uint32_t base = b->base;
  const uint32_t mhz = b->clock_hz / 1000000UL;
  const bool standard = I2C_V1_STANDARD(b->speed_hz);
  uint32_t ccr = I2C_V1_CCR_VALUE(b->clock_hz, b->speed_hz);
  const uint32_t least = standard ? 4UL : 1UL;
  if (ccr < least) {
    ccr = least;
  }
  /* The longest rise time the mode allows, in clocks, plus 1: 1000 ns up to
   * 100 kHz, 300 ns above. */
  uint32_t trise = (standard ? mhz : mhz * 300UL / 1000UL) + 1UL;
  if (trise > 63UL) {
    trise = 63UL;
  }
  I2C_V1_CR1(base) = I2C_V1_CR1_SWRST;
  __stride_stm32_i2c_delay_us(2);
  I2C_V1_CR1(base) = 0UL;
  I2C_V1_CR2(base) = mhz & 0x3FUL;
  I2C_V1_CCR(base) = ccr | (standard ? 0UL : I2C_V1_CCR_FAST);
  I2C_V1_TRISE(base) = trise;
  I2C_V1_CR1(base) = I2C_V1_CR1_PE;
  return true;
}

static stride_status_t i2c_v1_transfer(const stride_i2c_bus_t *b, uint8_t addr,
                                       const uint8_t *tx, uint32_t tx_len,
                                       uint8_t *rx, uint32_t rx_len) {
  const uint32_t base = b->base;
  const uint32_t start_ms = __stride_stm32_millis();

  /* Wait for bus idle; attempt 9-clock recovery once if stuck BUSY. */
  bool recovered = false;
  while ((I2C_V1_SR2(base) & I2C_V1_SR2_BUSY) != 0u) {
    if (stride_i2c_timed_out(start_ms, b->timeout_ms)) {
      if (!recovered) {
        recovered = true;
        __stride_stm32_i2c_recover_bus(b);
        if ((I2C_V1_SR2(base) & I2C_V1_SR2_BUSY) == 0u) {
          break;
        }
      }
      return STRIDE_STATUS_UNAVAILABLE;
    }
  }

  I2C_V1_CR1(base) &= ~I2C_V1_CR1_POS;

  /* Write phase */
  if (tx_len > 0u || rx_len == 0u) {
    I2C_V1_CR1(base) |= I2C_V1_CR1_START;
    stride_status_t st = i2c_v1_wait_sr1(b, I2C_V1_SR1_SB, start_ms);
    if (st != STRIDE_STATUS_OK) {
      return st;
    }
    I2C_V1_DR(base) = (uint32_t)(addr << 1);
    st = i2c_v1_wait_sr1(b, I2C_V1_SR1_ADDR, start_ms);
    if (st != STRIDE_STATUS_OK) {
      return st;
    }
    (void)I2C_V1_SR1(base);
    (void)I2C_V1_SR2(base);

    for (uint32_t i = 0; i < tx_len; ++i) {
      st = i2c_v1_wait_sr1(b, I2C_V1_SR1_TXE, start_ms);
      if (st != STRIDE_STATUS_OK) {
        return st;
      }
      I2C_V1_DR(base) = tx[i];
    }
    if (tx_len > 0u) {
      st = i2c_v1_wait_sr1(b, I2C_V1_SR1_BTF, start_ms);
      if (st != STRIDE_STATUS_OK) {
        return st;
      }
    }
    if (rx_len == 0u) {
      I2C_V1_CR1(base) |= I2C_V1_CR1_STOP;
      return STRIDE_STATUS_OK;
    }
  }

  /* Read phase (with repeated START if preceded by write phase) */
  I2C_V1_CR1(base) |= I2C_V1_CR1_START | I2C_V1_CR1_ACK;
  stride_status_t st = i2c_v1_wait_sr1(b, I2C_V1_SR1_SB, start_ms);
  if (st != STRIDE_STATUS_OK) {
    return st;
  }
  I2C_V1_DR(base) = (uint32_t)((addr << 1) | 1u);
  st = i2c_v1_wait_sr1(b, I2C_V1_SR1_ADDR, start_ms);
  if (st != STRIDE_STATUS_OK) {
    return st;
  }

  if (rx_len == 1u) {
    I2C_V1_CR1(base) &= ~I2C_V1_CR1_ACK;
    (void)I2C_V1_SR1(base);
    (void)I2C_V1_SR2(base);
    I2C_V1_CR1(base) |= I2C_V1_CR1_STOP;
    st = i2c_v1_wait_sr1(b, I2C_V1_SR1_RXNE, start_ms);
    if (st != STRIDE_STATUS_OK) {
      return st;
    }
    rx[0] = (uint8_t)I2C_V1_DR(base);
  } else if (rx_len == 2u) {
    I2C_V1_CR1(base) &= ~I2C_V1_CR1_ACK;
    I2C_V1_CR1(base) |= I2C_V1_CR1_POS;
    (void)I2C_V1_SR1(base);
    (void)I2C_V1_SR2(base);
    st = i2c_v1_wait_sr1(b, I2C_V1_SR1_BTF, start_ms);
    if (st != STRIDE_STATUS_OK) {
      return st;
    }
    I2C_V1_CR1(base) |= I2C_V1_CR1_STOP;
    rx[0] = (uint8_t)I2C_V1_DR(base);
    rx[1] = (uint8_t)I2C_V1_DR(base);
    I2C_V1_CR1(base) &= ~I2C_V1_CR1_POS;
  } else {
    (void)I2C_V1_SR1(base);
    (void)I2C_V1_SR2(base);
    for (uint32_t i = 0; i < rx_len; ++i) {
      if (i + 1u == rx_len) {
        I2C_V1_CR1(base) &= ~I2C_V1_CR1_ACK;
        I2C_V1_CR1(base) |= I2C_V1_CR1_STOP;
      }
      st = i2c_v1_wait_sr1(b, I2C_V1_SR1_RXNE, start_ms);
      if (st != STRIDE_STATUS_OK) {
        return st;
      }
      rx[i] = (uint8_t)I2C_V1_DR(base);
    }
  }
  return STRIDE_STATUS_OK;
}

const stride_i2c_driver_t stride_i2c_driver_stm32_i2c_v1 = {i2c_v1_configure,
                                                            i2c_v1_transfer};
