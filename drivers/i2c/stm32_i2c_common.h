/*
 * Shared definitions and 9-clock bus-stuck recovery for standalone STM32 I2C
 * per-IP drivers (stm32.i2c.v1.c and stm32.i2c.v2.c).
 */
#ifndef STRIDE_STM32_I2C_COMMON_H
#define STRIDE_STM32_I2C_COMMON_H

#include <stdbool.h>
#include <stdint.h>

#include "stride/stridejit/stride_status.h"

#ifndef STRIDE_BOARD_H
#error "compile with -include stride_board.h (stride build writes it)"
#endif

extern uint32_t __stride_stm32_millis(void);

#define STRIDE_REG(address) (*(volatile uint32_t *)(address))

typedef struct {
  uint8_t active;
  uint8_t ip_version;
  uint32_t base;
  uint32_t enable_reg;
  uint8_t enable_bit;
  uint32_t v1_freq_mhz;
  uint32_t v1_ccr;
  uint32_t v1_trise;
  uint32_t v2_timingr;
  uint32_t timeout_ms;
  uint8_t internal_pullup;
  uint32_t sda_port;
  uint8_t sda_pin;
  uint32_t sda_en_reg;
  uint8_t sda_en_bit;
  uint8_t sda_af;
  uint32_t scl_port;
  uint8_t scl_pin;
  uint32_t scl_en_reg;
  uint8_t scl_en_bit;
  uint8_t scl_af;
} stride_i2c_bus_t;

void __stride_stm32_i2c_recover_bus(const stride_i2c_bus_t *b);

static inline bool stride_i2c_timed_out(uint32_t start_ms,
                                        uint32_t timeout_ms) {
  return (uint32_t)(__stride_stm32_millis() - start_ms) >= timeout_ms;
}

/* Per-IP transfer entry points (weakly referenced by stm32_i2c_dispatch.c so
 * only the IP drivers used by active buses are compiled and linked). */
stride_status_t __stride_stm32_i2c_v1_transfer(const stride_i2c_bus_t *b,
                                               uint8_t addr, const uint8_t *tx,
                                               uint32_t tx_len, uint8_t *rx,
                                               uint32_t rx_len)
    __attribute__((weak));

stride_status_t __stride_stm32_i2c_v2_transfer(const stride_i2c_bus_t *b,
                                               uint8_t addr, const uint8_t *tx,
                                               uint32_t tx_len, uint8_t *rx,
                                               uint32_t rx_len)
    __attribute__((weak));

#endif /* STRIDE_STM32_I2C_COMMON_H */
