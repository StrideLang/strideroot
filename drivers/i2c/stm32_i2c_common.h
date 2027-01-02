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

#ifndef STRIDE_REG /* a test gives its own */
#define STRIDE_REG(address) (*(volatile uint32_t *)(address))
#endif

struct stride_i2c_driver;

/* One bus of the board. stride_board.h lists them (STRIDE_I2C_BUSES) with what
 * the board's Stride data says; how a peripheral makes its SCL from clock_hz
 * is its driver's knowledge. */
typedef struct {
  const struct stride_i2c_driver *driver; /* 0: the program doesn't use it */
  uint32_t base;
  uint32_t clock_hz; /* the peripheral's kernel clock */
  uint32_t speed_hz; /* the SCL the port asks for */
  uint32_t enable_reg;
  uint8_t enable_bit;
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

/* What a driver gives the dispatcher. The driver for ip "a.b.c" is the file
 * a.b.c.c and defines `const stride_i2c_driver_t stride_i2c_driver_a_b_c`, so
 * a new one needs no change here or in the compiler. It also checks, when it
 * is compiled, that its buses can run at their speed: STRIDE_I2C_CHECK_a_b_c(X)
 * is X("<port>", <clock_hz>, <speed_hz>) for each bus it drives. */
typedef struct stride_i2c_driver {
  /* Resets the peripheral and starts it at speed_hz. False when it can't make
   * that speed from clock_hz: the bus then reports Unavailable. */
  bool (*configure)(const stride_i2c_bus_t *b);
  stride_status_t (*transfer)(const stride_i2c_bus_t *b, uint8_t addr,
                              const uint8_t *tx, uint32_t tx_len, uint8_t *rx,
                              uint32_t rx_len);
} stride_i2c_driver_t;

void __stride_stm32_i2c_recover_bus(const stride_i2c_bus_t *b);
void __stride_stm32_i2c_delay_us(uint32_t us);

static inline bool stride_i2c_timed_out(uint32_t start_ms,
                                        uint32_t timeout_ms) {
  return (uint32_t)(__stride_stm32_millis() - start_ms) >= timeout_ms;
}

#endif /* STRIDE_STM32_I2C_COMMON_H */
