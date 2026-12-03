/*
 * Standalone Stride I2C driver for ip: "stm32.i2c.v2" (STM32F0/F3/F7/G0/L4/H7).
 * Compiled and linked on demand only when an active i2cPort uses stm32.i2c.v2.
 */

#include "stm32_i2c_common.h"

#define I2C_V2_CR2(b) STRIDE_REG((b) + 0x04UL)
#define I2C_V2_ISR(b) STRIDE_REG((b) + 0x18UL)
#define I2C_V2_ICR(b) STRIDE_REG((b) + 0x1CUL)
#define I2C_V2_RXDR(b) STRIDE_REG((b) + 0x24UL)
#define I2C_V2_TXDR(b) STRIDE_REG((b) + 0x28UL)

#define I2C_V2_CR2_RD_WRN (1UL << 10)
#define I2C_V2_CR2_START (1UL << 13)
#define I2C_V2_CR2_AUTOEND (1UL << 25)

#define I2C_V2_ISR_TXIS (1UL << 1)
#define I2C_V2_ISR_RXNE (1UL << 2)
#define I2C_V2_ISR_NACKF (1UL << 4)
#define I2C_V2_ISR_STOPF (1UL << 5)
#define I2C_V2_ISR_TC (1UL << 6)
#define I2C_V2_ISR_BERR (1UL << 8)
#define I2C_V2_ISR_ARLO (1UL << 9)
#define I2C_V2_ISR_BUSY (1UL << 15)
#define I2C_V2_ISR_ERRORS (I2C_V2_ISR_NACKF | I2C_V2_ISR_BERR | I2C_V2_ISR_ARLO)

#define I2C_V2_ICR_ALL \
  (I2C_V2_ISR_NACKF | I2C_V2_ISR_STOPF | I2C_V2_ISR_BERR | I2C_V2_ISR_ARLO)

static stride_status_t i2c_v2_wait_isr(const stride_i2c_bus_t *b, uint32_t flag,
                                       uint32_t start_ms) {
  const uint32_t base = b->base;
  while ((I2C_V2_ISR(base) & flag) == 0u) {
    uint32_t isr = I2C_V2_ISR(base);
    if ((isr & I2C_V2_ISR_ERRORS) != 0u) {
      I2C_V2_ICR(base) = I2C_V2_ICR_ALL;
      return STRIDE_STATUS_IO_ERROR;
    }
    if (stride_i2c_timed_out(start_ms, b->timeout_ms)) {
      __stride_stm32_i2c_recover_bus(b);
      return STRIDE_STATUS_TIMEOUT;
    }
  }
  return STRIDE_STATUS_OK;
}

stride_status_t __stride_stm32_i2c_v2_transfer(const stride_i2c_bus_t *b,
                                               uint8_t addr, const uint8_t *tx,
                                               uint32_t tx_len, uint8_t *rx,
                                               uint32_t rx_len) {
  const uint32_t base = b->base;
  const uint32_t start_ms = __stride_stm32_millis();

  bool recovered = false;
  while ((I2C_V2_ISR(base) & I2C_V2_ISR_BUSY) != 0u) {
    if (stride_i2c_timed_out(start_ms, b->timeout_ms)) {
      if (!recovered) {
        recovered = true;
        __stride_stm32_i2c_recover_bus(b);
        if ((I2C_V2_ISR(base) & I2C_V2_ISR_BUSY) == 0u) {
          break;
        }
      }
      return STRIDE_STATUS_UNAVAILABLE;
    }
  }

  I2C_V2_ICR(base) = I2C_V2_ICR_ALL;

  if (tx_len > 0u || rx_len == 0u) {
    uint32_t cr2 = (((uint32_t)addr << 1) & 0x3FFUL) |
                   ((tx_len & 0xFFUL) << 16) | I2C_V2_CR2_START |
                   (rx_len == 0u ? I2C_V2_CR2_AUTOEND : 0UL);
    I2C_V2_CR2(base) = cr2;

    for (uint32_t i = 0; i < tx_len; ++i) {
      stride_status_t st = i2c_v2_wait_isr(b, I2C_V2_ISR_TXIS, start_ms);
      if (st != STRIDE_STATUS_OK) {
        return st;
      }
      I2C_V2_TXDR(base) = tx[i];
    }

    if (rx_len == 0u) {
      stride_status_t st = i2c_v2_wait_isr(b, I2C_V2_ISR_STOPF, start_ms);
      if (st != STRIDE_STATUS_OK) {
        return st;
      }
      I2C_V2_ICR(base) = I2C_V2_ISR_STOPF;
      return STRIDE_STATUS_OK;
    } else {
      stride_status_t st = i2c_v2_wait_isr(b, I2C_V2_ISR_TC, start_ms);
      if (st != STRIDE_STATUS_OK) {
        return st;
      }
    }
  }

  /* Read phase */
  uint32_t cr2 = (((uint32_t)addr << 1) & 0x3FFUL) | I2C_V2_CR2_RD_WRN |
                 ((rx_len & 0xFFUL) << 16) | I2C_V2_CR2_START |
                 I2C_V2_CR2_AUTOEND;
  I2C_V2_CR2(base) = cr2;

  for (uint32_t i = 0; i < rx_len; ++i) {
    stride_status_t st = i2c_v2_wait_isr(b, I2C_V2_ISR_RXNE, start_ms);
    if (st != STRIDE_STATUS_OK) {
      return st;
    }
    rx[i] = (uint8_t)I2C_V2_RXDR(base);
  }
  stride_status_t st = i2c_v2_wait_isr(b, I2C_V2_ISR_STOPF, start_ms);
  if (st != STRIDE_STATUS_OK) {
    return st;
  }
  I2C_V2_ICR(base) = I2C_V2_ISR_STOPF;
  return STRIDE_STATUS_OK;
}
