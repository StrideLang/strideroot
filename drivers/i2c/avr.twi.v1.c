/*
 * Stride AVR TWI (I2C) driver — IP: avr.twi.v1 (ATmega328P, ATmega2560, etc.).
 *
 * Standalone on-demand driver: compiled and linked by stridec ONLY when a
 * program uses an I2C port backed by ip: "avr.twi.v1".
 *
 * Expects stride_board.h (via -include) to define:
 *   STRIDE_I2C_COUNT
 *   STRIDE_I2C_BUSES(BUS, UNUSED_BUS): BUS("<port>", base, clock Hz, SCL Hz,
 *     timeout ms, internal pull-up, then PORT, DDR, PIN and mask of SDA and of
 *     SCL) for each bus the program uses, UNUSED_BUS() for the others
 *
 * Register layout relative to base:
 *   base + 0 : TWBR  (Bit Rate Register)
 *   base + 1 : TWSR  (Status Register; bits 7:3 = status, bits 1:0 = prescaler)
 *   base + 2 : TWAR  (Address Register)
 *   base + 3 : TWDR  (Data Register)
 *   base + 4 : TWCR  (Control Register)
 *   base + 5 : TWAMR (Address Mask Register)
 *
 * Status codes reported via trailing uint8_t *status:
 *   0  = OK
 *   8  = Status::Unavailable (invalid/inactive bus)
 *   16 = Status::Timeout     (bus busy or hardware timeout; triggers 9-clock recovery)
 *   32 = Status::IoError     (NACK or arbitration lost)
 */

#include <avr/io.h>
#include <stdbool.h>
#include <stdint.h>

#define STRIDE_I2C_STATUS_OK          0u
#define STRIDE_I2C_STATUS_UNAVAILABLE 8u
#define STRIDE_I2C_STATUS_TIMEOUT     16u
#define STRIDE_I2C_STATUS_IO_ERROR    32u

extern uint32_t __stride_avr_millis(void);

typedef struct {
  uint8_t active;
  uint16_t base;        /* TWBR data-space address */
  uint8_t twbr;         /* compile-time TWBR value */
  uint8_t twsr_presc;   /* compile-time TWSR prescaler bits (0..3) */
  uint16_t timeout_ms;
  uint8_t internal_pu;
  uint16_t sda_port;    /* PORTx data-space address */
  uint16_t sda_ddr;     /* DDRx  data-space address */
  uint16_t sda_pin;     /* PINx  data-space address */
  uint8_t sda_mask;     /* (1 << bit) */
  uint16_t scl_port;    /* PORTx data-space address */
  uint16_t scl_ddr;     /* DDRx  data-space address */
  uint16_t scl_pin;     /* PINx  data-space address */
  uint8_t scl_mask;     /* (1 << bit) */
} stride_avr_i2c_bus_t;

#ifdef STRIDE_I2C_COUNT

/* SCL = clock / (16 + 2 * TWBR * prescaler), TWBR 0 to 255 and the prescaler
 * 1, 4, 16 or 64: the smallest prescaler that reaches the speed, rounding
 * TWBR up so SCL is never faster than asked. All of it is constant. */
#define TWI_TWBR_FOR(clock, scl, prescaler) \
  (((int32_t)((clock) / (scl)) - 16L + 2L * (prescaler) - 1L) / \
   (2L * (prescaler)))
#define TWI_FITS(clock, scl, prescaler) \
  (TWI_TWBR_FOR(clock, scl, prescaler) <= 255L)
#define TWI_TWPS(clock, scl) \
  (TWI_FITS(clock, scl, 1L) ? 0 : TWI_FITS(clock, scl, 4L) ? 1 \
   : TWI_FITS(clock, scl, 16L) ? 2 : 3)
#define TWI_TWBR_VALUE(clock, scl) \
  TWI_TWBR_FOR(clock, scl, 1L << (2 * TWI_TWPS(clock, scl)))

#define NO_BUS()
#define CHECK_BUS(port, base, clock, scl, ...) \
  _Static_assert((scl) > 0L && (clock) / (scl) >= 16L, \
                 port ": avr.twi.v1 can't run SCL this fast: its clock must " \
                      "be at least 16 times the speed"); \
  _Static_assert(TWI_FITS(clock, scl, 64L), \
                 port ": avr.twi.v1 can't run SCL this slowly from its clock");
STRIDE_I2C_BUSES(CHECK_BUS, NO_BUS)

#define BUS(port, base, clock, scl, ...) \
  {1u, base, (uint8_t)TWI_TWBR_VALUE(clock, scl), \
   (uint8_t)TWI_TWPS(clock, scl), __VA_ARGS__},
#define UNUSED_BUS() {0},

static const stride_avr_i2c_bus_t s_buses[STRIDE_I2C_COUNT] = {
    STRIDE_I2C_BUSES(BUS, UNUSED_BUS)};

#define REG8(addr) (*(volatile uint8_t *)(uintptr_t)(addr))

#define TWI_TWBR(b) REG8((b)->base + 0u)
#define TWI_TWSR(b) REG8((b)->base + 1u)
#define TWI_TWDR(b) REG8((b)->base + 3u)
#define TWI_TWCR(b) REG8((b)->base + 4u)

/* TWCR bits */
#define TWI_TWINT (1u << 7)
#define TWI_TWEA  (1u << 6)
#define TWI_TWSTA (1u << 5)
#define TWI_TWSTO (1u << 4)
#define TWI_TWEN  (1u << 2)

/* TWSR status codes (masked with 0xF8) */
#define TWI_ST_START        0x08u
#define TWI_ST_REP_START    0x10u
#define TWI_ST_MT_SLA_ACK   0x18u
#define TWI_ST_MT_DATA_ACK  0x28u
#define TWI_ST_MR_SLA_ACK   0x40u
#define TWI_ST_MR_DATA_ACK  0x50u
#define TWI_ST_MR_DATA_NACK 0x58u

static void twi_delay_short(void) {
  for (volatile uint8_t i = 0; i < 40u; ++i) {
    __asm__ volatile("" ::: "memory");
  }
}

static void twi_configure_pins(const stride_avr_i2c_bus_t *b) {
  /* Release SDA/SCL as inputs; enable internal pull-ups only if requested. */
  REG8(b->sda_ddr) &= (uint8_t)~b->sda_mask;
  REG8(b->scl_ddr) &= (uint8_t)~b->scl_mask;
  if (b->internal_pu) {
    REG8(b->sda_port) |= b->sda_mask;
    REG8(b->scl_port) |= b->scl_mask;
  } else {
    REG8(b->sda_port) &= (uint8_t)~b->sda_mask;
    REG8(b->scl_port) &= (uint8_t)~b->scl_mask;
  }
}

/* 9-clock bus recovery when a target holds SDA low after a reset or timeout. */
static void twi_recover_bus(const stride_avr_i2c_bus_t *b) {
  TWI_TWCR(b) = 0u;
  twi_configure_pins(b);

  /* Drive open-drain via DDR (PORT bit low when DDR=1, released when DDR=0). */
  for (uint8_t i = 0; i < 9u; ++i) {
    if ((REG8(b->sda_pin) & b->sda_mask) != 0u) {
      break;
    }
    REG8(b->scl_port) &= (uint8_t)~b->scl_mask;
    REG8(b->scl_ddr) |= b->scl_mask; /* SCL low */
    twi_delay_short();
    REG8(b->scl_ddr) &= (uint8_t)~b->scl_mask; /* SCL high */
    if (b->internal_pu) {
      REG8(b->scl_port) |= b->scl_mask;
    }
    twi_delay_short();
  }

  /* Issue STOP: SDA low -> SCL high -> SDA high. */
  REG8(b->sda_port) &= (uint8_t)~b->sda_mask;
  REG8(b->sda_ddr) |= b->sda_mask;
  twi_delay_short();
  REG8(b->scl_ddr) &= (uint8_t)~b->scl_mask;
  if (b->internal_pu) {
    REG8(b->scl_port) |= b->scl_mask;
  }
  twi_delay_short();
  twi_configure_pins(b);

  TWI_TWSR(b) = b->twsr_presc & 0x03u;
  TWI_TWBR(b) = b->twbr;
  TWI_TWCR(b) = TWI_TWEN;
}

static bool twi_wait_twint(const stride_avr_i2c_bus_t *b) {
  uint32_t start = __stride_avr_millis();
  while ((TWI_TWCR(b) & TWI_TWINT) == 0u) {
    if ((uint32_t)(__stride_avr_millis() - start) >= (uint32_t)b->timeout_ms) {
      return false;
    }
  }
  return true;
}

static uint8_t twi_start(const stride_avr_i2c_bus_t *b) {
  TWI_TWCR(b) = TWI_TWINT | TWI_TWSTA | TWI_TWEN;
  if (!twi_wait_twint(b)) {
    twi_recover_bus(b);
    return STRIDE_I2C_STATUS_TIMEOUT;
  }
  uint8_t st = TWI_TWSR(b) & 0xF8u;
  if (st != TWI_ST_START && st != TWI_ST_REP_START) {
    return STRIDE_I2C_STATUS_IO_ERROR;
  }
  return STRIDE_I2C_STATUS_OK;
}

static void twi_stop(const stride_avr_i2c_bus_t *b) {
  TWI_TWCR(b) = TWI_TWINT | TWI_TWSTO | TWI_TWEN;
  uint32_t start = __stride_avr_millis();
  while ((TWI_TWCR(b) & TWI_TWSTO) != 0u) {
    if ((uint32_t)(__stride_avr_millis() - start) >= (uint32_t)b->timeout_ms) {
      twi_recover_bus(b);
      return;
    }
  }
}

static uint8_t twi_write_byte(const stride_avr_i2c_bus_t *b, uint8_t data,
                              uint8_t expected_status) {
  TWI_TWDR(b) = data;
  TWI_TWCR(b) = TWI_TWINT | TWI_TWEN;
  if (!twi_wait_twint(b)) {
    twi_recover_bus(b);
    return STRIDE_I2C_STATUS_TIMEOUT;
  }
  if ((TWI_TWSR(b) & 0xF8u) != expected_status) {
    return STRIDE_I2C_STATUS_IO_ERROR;
  }
  return STRIDE_I2C_STATUS_OK;
}

static uint8_t twi_read_byte(const stride_avr_i2c_bus_t *b, bool ack,
                             uint8_t *out) {
  TWI_TWCR(b) = (uint8_t)(TWI_TWINT | TWI_TWEN | (ack ? TWI_TWEA : 0u));
  if (!twi_wait_twint(b)) {
    twi_recover_bus(b);
    return STRIDE_I2C_STATUS_TIMEOUT;
  }
  uint8_t st = TWI_TWSR(b) & 0xF8u;
  uint8_t want = ack ? TWI_ST_MR_DATA_ACK : TWI_ST_MR_DATA_NACK;
  if (st != want) {
    return STRIDE_I2C_STATUS_IO_ERROR;
  }
  *out = TWI_TWDR(b);
  return STRIDE_I2C_STATUS_OK;
}

static uint8_t twi_xfer(const stride_avr_i2c_bus_t *b, uint8_t addr7,
                        const uint8_t *tx, uint8_t tx_len, uint8_t *rx,
                        uint8_t rx_len) {
  uint8_t st = STRIDE_I2C_STATUS_OK;

  if (tx_len > 0u) {
    st = twi_start(b);
    if (st != STRIDE_I2C_STATUS_OK) {
      return st;
    }
    st = twi_write_byte(b, (uint8_t)((addr7 << 1) | 0u), TWI_ST_MT_SLA_ACK);
    if (st != STRIDE_I2C_STATUS_OK) {
      twi_stop(b);
      return st;
    }
    for (uint8_t i = 0u; i < tx_len; ++i) {
      st = twi_write_byte(b, tx[i], TWI_ST_MT_DATA_ACK);
      if (st != STRIDE_I2C_STATUS_OK) {
        twi_stop(b);
        return st;
      }
    }
  }

  if (rx_len > 0u) {
    st = twi_start(b);
    if (st != STRIDE_I2C_STATUS_OK) {
      return st;
    }
    st = twi_write_byte(b, (uint8_t)((addr7 << 1) | 1u), TWI_ST_MR_SLA_ACK);
    if (st != STRIDE_I2C_STATUS_OK) {
      twi_stop(b);
      return st;
    }
    for (uint8_t i = 0u; i < rx_len; ++i) {
      bool send_ack = (i + 1u) < rx_len;
      st = twi_read_byte(b, send_ack, &rx[i]);
      if (st != STRIDE_I2C_STATUS_OK) {
        twi_stop(b);
        return st;
      }
    }
  }

  twi_stop(b);
  return STRIDE_I2C_STATUS_OK;
}

static const stride_avr_i2c_bus_t *lookup_bus(int16_t device, uint8_t *addr7,
                                              uint8_t *status) {
  uint8_t bus_id = (uint8_t)((device >> 10) & 0x1F);
  *addr7 = (uint8_t)(device & 0x7F);
  if (bus_id >= STRIDE_I2C_COUNT || !s_buses[bus_id].active) {
    if (status) {
      *status |= STRIDE_I2C_STATUS_UNAVAILABLE;
    }
    return 0;
  }
  return &s_buses[bus_id];
}

void __stride_avr_i2c_init(void) {
  for (uint8_t i = 0u; i < STRIDE_I2C_COUNT; ++i) {
    const stride_avr_i2c_bus_t *b = &s_buses[i];
    if (!b->active) {
      continue;
    }
    twi_configure_pins(b);
    if ((REG8(b->sda_pin) & b->sda_mask) == 0u) {
      twi_recover_bus(b);
    } else {
      TWI_TWSR(b) = b->twsr_presc & 0x03u;
      TWI_TWBR(b) = b->twbr;
      TWI_TWCR(b) = TWI_TWEN;
    }
  }
}

// A module with no outputs returns its status (stride_status_t); one with an
// output returns the output and reports its status through the trailing
// pointer. That is how the compiler lowers status: on calls.
uint8_t __stride_avr_i2c_write_byte(int16_t device, int16_t byte_val) {
  uint8_t status = STRIDE_I2C_STATUS_OK;
  uint8_t addr7 = 0u;
  const stride_avr_i2c_bus_t *b = lookup_bus(device, &addr7, &status);
  if (!b) {
    return status;
  }
  uint8_t tx = (uint8_t)(byte_val & 0xFF);
  return twi_xfer(b, addr7, &tx, 1u, 0, 0u);
}

int16_t __stride_avr_i2c_read_byte(int16_t device, uint8_t *status) {
  uint8_t addr7 = 0u;
  const stride_avr_i2c_bus_t *b = lookup_bus(device, &addr7, status);
  if (!b) {
    return 0;
  }
  uint8_t rx = 0u;
  uint8_t st = twi_xfer(b, addr7, 0, 0u, &rx, 1u);
  if (st != STRIDE_I2C_STATUS_OK) {
    if (status) {
      *status |= st;
    }
    return 0;
  }
  return (int16_t)rx;
}

uint8_t __stride_avr_i2c_write_reg8(int16_t device, int16_t reg,
                                    int16_t byte_val) {
  uint8_t status = STRIDE_I2C_STATUS_OK;
  uint8_t addr7 = 0u;
  const stride_avr_i2c_bus_t *b = lookup_bus(device, &addr7, &status);
  if (!b) {
    return status;
  }
  uint8_t tx[2] = {(uint8_t)(reg & 0xFF), (uint8_t)(byte_val & 0xFF)};
  return twi_xfer(b, addr7, tx, 2u, 0, 0u);
}

int16_t __stride_avr_i2c_read_reg8(int16_t device, int16_t reg,
                                   uint8_t *status) {
  uint8_t addr7 = 0u;
  const stride_avr_i2c_bus_t *b = lookup_bus(device, &addr7, status);
  if (!b) {
    return 0;
  }
  uint8_t tx = (uint8_t)(reg & 0xFF);
  uint8_t rx = 0u;
  uint8_t st = twi_xfer(b, addr7, &tx, 1u, &rx, 1u);
  if (st != STRIDE_I2C_STATUS_OK) {
    if (status) {
      *status |= st;
    }
    return 0;
  }
  return (int16_t)rx;
}

int16_t __stride_avr_i2c_read_reg16(int16_t device, int16_t reg,
                                    bool big_endian, bool is_signed,
                                    uint8_t *status) {
  uint8_t addr7 = 0u;
  const stride_avr_i2c_bus_t *b = lookup_bus(device, &addr7, status);
  if (!b) {
    return 0;
  }
  uint8_t tx = (uint8_t)(reg & 0xFF);
  uint8_t rx[2] = {0u, 0u};
  uint8_t st = twi_xfer(b, addr7, &tx, 1u, rx, 2u);
  if (st != STRIDE_I2C_STATUS_OK) {
    if (status) {
      *status |= st;
    }
    return 0;
  }
  uint16_t raw = big_endian ? (uint16_t)(((uint16_t)rx[0] << 8) | rx[1])
                            : (uint16_t)(((uint16_t)rx[1] << 8) | rx[0]);
  (void)is_signed;
  return (int16_t)raw;
}

#endif /* STRIDE_I2C_COUNT */
