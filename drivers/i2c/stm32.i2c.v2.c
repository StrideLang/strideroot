/*
 * Standalone Stride I2C driver for ip: "stm32.i2c.v2" (STM32F0/F3/F7/G0/L4/H7).
 * Compiled and linked on demand only when an active i2cPort uses stm32.i2c.v2.
 */

#include "stm32_i2c_common.h"

/* The timing of SCL, in picoseconds (RM0385 30.4.9, I2C specification table
 * 10). One clock of c Hz, and the period of s Hz: */
#define I2C_V2_PS(hz) (1000000000UL / ((hz) / 1000UL))
/* The shortest low and high times, the data setup time and an estimate of the
 * rise and fall times of each mode: to 100 kHz, to 400 kHz, and above. */
#define I2C_V2_MODE(speed, standard, fast, fast_plus) \
  ((speed) > 400000UL ? (fast_plus) : (speed) > 100000UL ? (fast) : (standard))
#define I2C_V2_LOW_MIN(speed) I2C_V2_MODE(speed, 4700000UL, 1300000UL, 500000UL)
#define I2C_V2_HIGH_MIN(speed) I2C_V2_MODE(speed, 4000000UL, 600000UL, 260000UL)
#define I2C_V2_SETUP(speed) I2C_V2_MODE(speed, 250000UL, 100000UL, 50000UL)
#define I2C_V2_EDGES(speed) I2C_V2_MODE(speed, 150000UL, 100000UL, 60000UL)
/* What the analog filter (about 50 ns) and the 2 to 3 clocks of
 * synchronization add to each half of a period. */
#define I2C_V2_OVERHEAD(clock, speed) \
  (100000UL + 5UL * I2C_V2_PS(clock) + I2C_V2_EDGES(speed))
#define I2C_V2_CLOCKS(time, clock) \
  (((time) + I2C_V2_PS(clock) - 1UL) / I2C_V2_PS(clock))
/* The shortest period it can make that respects the low and high times. */
#define I2C_V2_SHORTEST(clock, speed) \
  (I2C_V2_OVERHEAD(clock, speed) + \
   I2C_V2_PS(clock) * (I2C_V2_CLOCKS(I2C_V2_LOW_MIN(speed), clock) + \
                       I2C_V2_CLOCKS(I2C_V2_HIGH_MIN(speed), clock)))

/* A speed counts as reached within 15%. The last check, like the one before
 * it, leaves the cases next to the limit to i2c_v2_timing. */
#define I2C_V2_CHECK(port, clock, speed) \
  _Static_assert((speed) >= 1000UL && (speed) <= 1000000UL, \
                 port ": stm32.i2c.v2 runs at 1 kHz to 1 MHz"); \
  _Static_assert(I2C_V2_SHORTEST(clock, speed) <= \
                     I2C_V2_PS(speed) + \
                         I2C_V2_SHORTEST(clock, speed) / 100UL * 15UL, \
                 port ": stm32.i2c.v2 can't run this fast from its clock"); \
  _Static_assert((clock) / (speed) <= 7600UL, \
                 port ": stm32.i2c.v2 can't run this slowly from its clock");
#ifdef STRIDE_I2C_CHECK_stm32_i2c_v2
STRIDE_I2C_CHECK_stm32_i2c_v2(I2C_V2_CHECK)
#endif

#define I2C_V2_CR1(b) STRIDE_REG((b) + 0x00UL)
#define I2C_V2_CR2(b) STRIDE_REG((b) + 0x04UL)
#define I2C_V2_TIMINGR(b) STRIDE_REG((b) + 0x10UL)
#define I2C_V2_ISR(b) STRIDE_REG((b) + 0x18UL)
#define I2C_V2_ICR(b) STRIDE_REG((b) + 0x1CUL)
#define I2C_V2_RXDR(b) STRIDE_REG((b) + 0x24UL)
#define I2C_V2_TXDR(b) STRIDE_REG((b) + 0x28UL)

#define I2C_V2_CR1_PE (1UL << 0)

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

/* TIMINGR for the SCL period nearest to the one asked for, trying each
 * prescaler. 0 when none comes within 15%. */
static uint32_t i2c_v2_timing(uint32_t clock_hz, uint32_t speed_hz) {
  const uint32_t clock_ps = I2C_V2_PS(clock_hz);
  const uint32_t period = I2C_V2_PS(speed_hz);
  const uint32_t overhead = I2C_V2_OVERHEAD(clock_hz, speed_hz);
  const uint32_t low_percent = I2C_V2_MODE(speed_hz, 53UL, 64UL, 64UL);
  uint32_t best = 0u;
  uint32_t best_error = 0u;
  uint32_t best_period = 1u;
  for (uint32_t presc = 0u; presc < 16u; ++presc) {
    const uint32_t tick = (presc + 1u) * clock_ps;
    if (period <= overhead + 2u * tick) {
      break; /* a larger prescaler only leaves less */
    }
    const uint32_t low_ps = (period - overhead) / 100u * low_percent;
    const uint32_t high_ps = period - overhead - low_ps;
    /* The fields hold one less than these counts. */
    uint32_t low = (low_ps + tick / 2u) / tick;
    uint32_t high = (high_ps + tick / 2u) / tick;
    const uint32_t low_min = (I2C_V2_LOW_MIN(speed_hz) + tick - 1u) / tick;
    const uint32_t high_min = (I2C_V2_HIGH_MIN(speed_hz) + tick - 1u) / tick;
    if (low < low_min) {
      low = low_min;
    }
    if (high < high_min) {
      high = high_min;
    }
    uint32_t setup =
        (I2C_V2_SETUP(speed_hz) + 100000u + tick - 1u) / tick - 1u;
    if (setup < 1u) {
      setup = 1u;
    }
    if (low > 256u || high > 256u || setup > 15u) {
      continue;
    }
    uint32_t hold = (I2C_V2_SETUP(speed_hz) + tick) / (2u * tick);
    if (hold < 1u) {
      hold = 1u;
    } else if (hold > 15u) {
      hold = 15u;
    }
    const uint32_t actual = overhead + (low + high) * tick;
    const uint32_t error = actual > period ? actual - period : period - actual;
    if (best == 0u ||
        (uint64_t)error * best_period < (uint64_t)best_error * actual) {
      best_error = error;
      best_period = actual;
      best = (presc << 28) | (setup << 20) | (hold << 16) |
             ((high - 1u) << 8) | (low - 1u);
    }
  }
  return (uint64_t)best_error * 100u <= (uint64_t)best_period * 15u ? best : 0u;
}

static bool i2c_v2_configure(const stride_i2c_bus_t *b) {
  const uint32_t timing = i2c_v2_timing(b->clock_hz, b->speed_hz);
  if (timing == 0u) {
    return false;
  }
  I2C_V2_CR1(b->base) &= ~I2C_V2_CR1_PE;
  __stride_stm32_i2c_delay_us(2);
  I2C_V2_TIMINGR(b->base) = timing;
  I2C_V2_CR1(b->base) |= I2C_V2_CR1_PE;
  return true;
}

static stride_status_t i2c_v2_transfer(const stride_i2c_bus_t *b, uint8_t addr,
                                       const uint8_t *tx, uint32_t tx_len,
                                       uint8_t *rx, uint32_t rx_len) {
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

const stride_i2c_driver_t stride_i2c_driver_stm32_i2c_v2 = {i2c_v2_configure,
                                                            i2c_v2_transfer};
