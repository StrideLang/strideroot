/*
 * Standalone STM32 I2C bus table, 9-clock bus-stuck recovery, and per-IP
 * dispatch. Compiled and linked on demand only when a build has active I2C
 * buses, alongside the driver (<ip>.c) of each peripheral those buses use.
 */

#include "stm32_i2c_common.h"

#if defined(STRIDE_I2C_COUNT) && (STRIDE_I2C_COUNT > 0)

#define DECLARE_DRIVER(name) \
  extern const stride_i2c_driver_t stride_i2c_driver_##name;
STRIDE_I2C_DRIVERS(DECLARE_DRIVER)

#define BUS(driver, ...) {&stride_i2c_driver_##driver, __VA_ARGS__},
#define UNUSED_BUS() {0},
static const stride_i2c_bus_t s_i2c_buses[STRIDE_I2C_COUNT] = {
    STRIDE_I2C_BUSES(BUS, UNUSED_BUS)};

/* A bit per bus whose driver could start it. */
static uint32_t s_i2c_ready;

void __stride_stm32_i2c_delay_us(uint32_t us) {
  uint32_t iters = (uint32_t)(((uint64_t)STRIDE_CORE_CLOCK_HZ / 4000000ULL) * us);
  if (iters < 4u) {
    iters = 4u;
  }
  while (iters--) {
    __asm volatile("nop");
  }
}

static void gpio_set_od_af(uint32_t port, uint8_t pin, uint8_t af,
                           bool pullup) {
  const uint32_t shift2 = (uint32_t)pin * 2u;
  STRIDE_REG(port + 0x04UL) |= (1UL << pin);
  STRIDE_REG(port + 0x08UL) =
      (STRIDE_REG(port + 0x08UL) & ~(3UL << shift2)) | (2UL << shift2);
  STRIDE_REG(port + 0x0CUL) =
      (STRIDE_REG(port + 0x0CUL) & ~(3UL << shift2)) |
      ((pullup ? 1UL : 0UL) << shift2);
  volatile uint32_t *afr =
      &STRIDE_REG(port + 0x20UL + (pin >= 8u ? 4UL : 0UL));
  const uint32_t shift4 = ((uint32_t)pin & 7u) * 4u;
  *afr = (*afr & ~(0xFUL << shift4)) | ((uint32_t)af << shift4);
  STRIDE_REG(port + 0x00UL) =
      (STRIDE_REG(port + 0x00UL) & ~(3UL << shift2)) | (2UL << shift2);
}

static void gpio_set_od_output(uint32_t port, uint8_t pin, bool pullup,
                               bool high) {
  const uint32_t shift2 = (uint32_t)pin * 2u;
  STRIDE_REG(port + 0x04UL) |= (1UL << pin);
  STRIDE_REG(port + 0x0CUL) =
      (STRIDE_REG(port + 0x0CUL) & ~(3UL << shift2)) |
      ((pullup ? 1UL : 0UL) << shift2);
  STRIDE_REG(port + 0x18UL) = high ? (1UL << pin) : (1UL << (pin + 16u));
  STRIDE_REG(port + 0x00UL) =
      (STRIDE_REG(port + 0x00UL) & ~(3UL << shift2)) | (1UL << shift2);
}

static void gpio_set_input(uint32_t port, uint8_t pin, bool pullup) {
  const uint32_t shift2 = (uint32_t)pin * 2u;
  STRIDE_REG(port + 0x0CUL) =
      (STRIDE_REG(port + 0x0CUL) & ~(3UL << shift2)) |
      ((pullup ? 1UL : 0UL) << shift2);
  STRIDE_REG(port + 0x00UL) = STRIDE_REG(port + 0x00UL) & ~(3UL << shift2);
}

static bool gpio_read(uint32_t port, uint8_t pin) {
  return (STRIDE_REG(port + 0x10UL) & (1UL << pin)) != 0u;
}

void __stride_stm32_i2c_recover_bus(const stride_i2c_bus_t *b) {
  const bool pu = b->internal_pullup != 0u;

  STRIDE_REG(b->base + 0x00UL) &= ~1UL;

  gpio_set_input(b->sda_port, b->sda_pin, pu);
  gpio_set_od_output(b->scl_port, b->scl_pin, pu, true);
  __stride_stm32_i2c_delay_us(5);

  if (!gpio_read(b->sda_port, b->sda_pin)) {
    for (int i = 0; i < 9; ++i) {
      STRIDE_REG(b->scl_port + 0x18UL) = 1UL << (b->scl_pin + 16u);
      __stride_stm32_i2c_delay_us(5);
      STRIDE_REG(b->scl_port + 0x18UL) = 1UL << b->scl_pin;
      __stride_stm32_i2c_delay_us(5);
      if (gpio_read(b->sda_port, b->sda_pin)) {
        break;
      }
    }
    gpio_set_od_output(b->sda_port, b->sda_pin, pu, false);
    __stride_stm32_i2c_delay_us(5);
    STRIDE_REG(b->scl_port + 0x18UL) = 1UL << b->scl_pin;
    __stride_stm32_i2c_delay_us(5);
    STRIDE_REG(b->sda_port + 0x18UL) = 1UL << b->sda_pin;
    __stride_stm32_i2c_delay_us(5);
  }

  gpio_set_od_af(b->sda_port, b->sda_pin, b->sda_af, pu);
  gpio_set_od_af(b->scl_port, b->scl_pin, b->scl_af, pu);
  const uint32_t bit = 1UL << (uint32_t)(b - s_i2c_buses);
  if (b->driver->configure(b)) {
    s_i2c_ready |= bit;
  } else {
    s_i2c_ready &= ~bit;
  }
}

static stride_status_t i2c_dispatch(int32_t bus_id, int32_t addr,
                                    const uint8_t *tx, uint32_t tx_len,
                                    uint8_t *rx, uint32_t rx_len) {
  if (bus_id < 0 || bus_id >= STRIDE_I2C_COUNT) {
    return STRIDE_STATUS_OUT_OF_RANGE;
  }
  const stride_i2c_bus_t *b = &s_i2c_buses[bus_id];
  if (!b->driver || (s_i2c_ready & (1UL << (uint32_t)bus_id)) == 0u) {
    return STRIDE_STATUS_UNAVAILABLE;
  }
  return b->driver->transfer(b, (uint8_t)addr, tx, tx_len, rx, rx_len);
}

void __stride_stm32_i2c_init(void) {
  for (int i = 0; i < STRIDE_I2C_COUNT; ++i) {
    const stride_i2c_bus_t *b = &s_i2c_buses[i];
    if (!b->driver) {
      continue;
    }
    STRIDE_REG(b->sda_en_reg) |= 1UL << b->sda_en_bit;
    STRIDE_REG(b->scl_en_reg) |= 1UL << b->scl_en_bit;
    STRIDE_REG(b->enable_reg) |= 1UL << b->enable_bit;
    (void)STRIDE_REG(b->enable_reg);

    __stride_stm32_i2c_recover_bus(b);
  }
}

static inline int32_t i2c_handle_bus(int32_t dev) {
  return (dev >> 10) & 0x1F;
}

static inline int32_t i2c_handle_addr(int32_t dev) {
  return dev & 0x3FF;
}

// A module with no outputs returns its status; one with an output returns the
// output and reports its status through the trailing pointer. That is how the
// compiler lowers status: on calls.
stride_status_t __stride_stm32_i2c_write_byte(int32_t dev, int32_t byte) {
  uint8_t tx[1] = {(uint8_t)(byte & 0xFF)};
  return i2c_dispatch(i2c_handle_bus(dev), i2c_handle_addr(dev), tx, 1u,
                      (uint8_t *)0, 0u);
}

int32_t __stride_stm32_i2c_read_byte(int32_t dev, stride_status_t *status) {
  uint8_t rx[1] = {0};
  stride_status_t st = i2c_dispatch(i2c_handle_bus(dev), i2c_handle_addr(dev),
                                    (const uint8_t *)0, 0u, rx, 1u);
  if (status) *status = st;
  return (int32_t)rx[0];
}

stride_status_t __stride_stm32_i2c_write_reg8(int32_t dev, int32_t reg,
                                              int32_t value) {
  uint8_t tx[2] = {(uint8_t)(reg & 0xFF), (uint8_t)(value & 0xFF)};
  return i2c_dispatch(i2c_handle_bus(dev), i2c_handle_addr(dev), tx, 2u,
                      (uint8_t *)0, 0u);
}

int32_t __stride_stm32_i2c_read_reg8(int32_t dev, int32_t reg,
                                     stride_status_t *status) {
  uint8_t tx[1] = {(uint8_t)(reg & 0xFF)};
  uint8_t rx[1] = {0};
  stride_status_t st = i2c_dispatch(i2c_handle_bus(dev), i2c_handle_addr(dev),
                                    tx, 1u, rx, 1u);
  if (status) *status = st;
  return (int32_t)rx[0];
}

int32_t __stride_stm32_i2c_read_reg16(int32_t dev, int32_t reg,
                                      bool big_endian, bool is_signed,
                                      stride_status_t *status) {
  uint8_t tx[1] = {(uint8_t)(reg & 0xFF)};
  uint8_t rx[2] = {0, 0};
  stride_status_t st = i2c_dispatch(i2c_handle_bus(dev), i2c_handle_addr(dev),
                                    tx, 1u, rx, 2u);
  if (status) *status = st;
  uint16_t raw = big_endian
                     ? (uint16_t)(((uint16_t)rx[0] << 8) | (uint16_t)rx[1])
                     : (uint16_t)(((uint16_t)rx[1] << 8) | (uint16_t)rx[0]);
  return is_signed ? (int32_t)(int16_t)raw : (int32_t)raw;
}

#endif
