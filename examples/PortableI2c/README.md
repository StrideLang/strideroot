# PortableI2c

Wakes an external **MPU-6050** 6-axis IMU (**GY-521** breakout) over I2C, polls
its `WHO_AM_I` register, Z-axis acceleration (`g`) and on-die temperature (`°C`)
once a second, checks the transaction status via Stride's internal status word
(`WhoAmI.status`), and prints the result to the serial console.

It shows how a single Stride program runs across boards with different I2C
register designs (`stm32.i2c.v1` on STM32F4 and `stm32.i2c.v2` on STM32F7)
using `feature` variants, `i2cPort` bus declarations, and `i2cDevice` bindings
in hardware rig files.

| File | What it is |
|---|---|
| `PortableI2c.stride` | The program. Calls only `I2cRig::ReadTemperature()` and `I2cRig::ReadAccelZ()` plus `Format`/`PrintLn` in `PlatformLoopDomain` — it names no pins, controllers, addresses, registers, or sensor chips. |
| `Mpu6050.stride` | Reusable I2C peripheral driver for the InvenSense **MPU-6050** (GY-521): `WhoAmI`, `AccelZ`, and `Temperature` (with wake-up). |
| `Lm75a.stride` | Drop-in alternative driver for an **LM75A** digital temperature sensor (`Temperature`), showing how a rig can swap sensors without changing application code. |
| `I2cRigSTM32F4Discovery.stride` | Hardware rig for STM32F4DISCOVERY (`STM32F4Discovery`, `stm32.i2c.v1`). Declares both an on-board bus (`AudioI2c` / `AudioDac`, CS43L22 at `0x4A`, lazily inactive) and an external `SensorBus` (`I2C2`) binding `Mpu6050` to `Imu`. |
| `I2cRigSTM32F746GDiscovery.stride` | Hardware rig for STM32F746G-DISCO (`STM32F746GDiscovery`, `stm32.i2c.v2`). Declares `SensorBus` on the Arduino header (`I2C1`, `D15`/`D14`) binding `Mpu6050` to `Imu`. |
| `I2cRigArduinoUno.stride` | Hardware rig for Arduino Uno (`ArduinoUno`, `avr.twi.v1`). Declares `SensorBus` on `Twi0` (`A5`/`A4`) binding `Mpu6050` to `Imu`. |
| `wiring-stm32f4-discovery.svg`, `wiring-stm32f746g-discovery.svg`, `wiring-arduino-uno.svg` | Wiring diagrams connecting the GY-521 (MPU-6050) breakout to each board. |

## External peripheral

`Imu` is a standard **MPU-6050** (**GY-521**) 6-axis accelerometer + gyroscope +
temperature breakout board:

- **I2C address**: `0x68` when `AD0` is tied to `GND` (default on GY-521
  breakouts), or `0x69` when `AD0` is tied to `3V3`. If your breakout uses
  `0x69`, change `address: 0x68` to `0x69` in the rig file — the program does
  not change.
- **Pull-ups**: GY-521 breakouts include pull-up resistors on SDA and SCL, so
  the rigs set `pullUps: I2c::ExternalPullUp`.
- **Registers used**:
  - `0x6B` (`PWR_MGMT_1`): the MPU-6050 powers up in SLEEP mode; writing `0x00`
    wakes it so sensor registers update continuously.
  - `0x75` (`WHO_AM_I`): returns `104` (`0x68`).
  - `0x3F` (`ACCEL_ZOUT_H`/`L`): signed 16-bit big-endian Z acceleration
    (`16384 LSB/g` at the default ±2g range, so `~1.0 g` sitting flat).
  - `0x41` (`TEMP_OUT_H`/`L`): signed 16-bit big-endian on-die temperature
    (`TempC = Raw / 340.0 + 36.53`).

## Wiring

Each rig maps `Imu` onto that board's I2C bus. Wire VCC to **3.3 V** and GND to
GND (leaving `AD0` unconnected or tied to `GND` selects `0x68`).

| Signal | STM32F4DISCOVERY (`I2C2`, 400 kHz) | STM32F746G-DISCO (`I2C1`, 400 kHz) | Arduino Uno (`Twi0`, 400 kHz) | GY-521 (MPU-6050) Pin |
|---|---|---|---|---|
| `SCL` | `PB10` (P1 header) | `D15` (`PB8`, Arduino header) | `A5` (`PC5`, or `SCL`) | `SCL` |
| `SDA` | `PB11` (P1 header) | `D14` (`PB9`, Arduino header) | `A4` (`PC4`, or `SDA`) | `SDA` |
| Power | `3V` | `3V3` | `5V` (GY-521 on-board 3.3V LDO) | `VCC` |
| Ground | `GND` | `GND` | `GND` | `GND` |

### STM32F4DISCOVERY

![Wiring on STM32F4DISCOVERY](wiring-stm32f4-discovery.svg)

### STM32F746G-DISCO

![Wiring on STM32F746G-DISCO](wiring-stm32f746g-discovery.svg)

### Arduino Uno

![Wiring on Arduino Uno](wiring-arduino-uno.svg)

The serial output prints on the board's ST-LINK USB serial port at 115200 baud:

```text
id: 104 az: 1.01 g temp: 26.4 C status: 0
```

If no sensor is connected (or `AD0` is high so the chip is at `0x69`), `status`
reports `32` (`Status::IoError`, I2C NACK); if SDA/SCL is shorted low, the
driver runs a 9-clock bus recovery and reports `16` (`Status::Timeout`).

## Integrated vs. external peripherals

`I2cRigSTM32F4Discovery.stride` also shows how an integrated board peripheral
(`i2cPort AudioI2c` + `i2cDevice AudioDac` inside `hardwareBoard { buses: [...]
busDevices: [...] }`) coexists with an external rig peripheral (`i2cDevice Imu`
at rig package scope):

- Because `PortableI2c.stride` never references `AudioDac`, `AudioI2c` is
  **lazily left inactive**: no init code runs for `I2C1`, and `PB6`/`PB9`/`PD4`
  stay free for other uses.
- A rig can also re-export an integrated board device under a portable project
  name with `i2cDevice MainDac { aliases: STM32F4Discovery::AudioDac }`, so
  application code is identical whether the chip is soldered on the PCB or wired
  externally.

## Build and flash

Select the target board with `-D Board::<Variant>` (`F4Disco` is the default):

```sh
stride build PortableI2c.stride                     # STM32F4DISCOVERY (.bin / .hex / .elf)
stride build PortableI2c.stride -D Board::F746Disco # STM32F746G-DISCO (.bin / .hex / .elf)
stride build PortableI2c.stride -D Board::Uno       # Arduino Uno (.hex / .elf)

stride flash PortableI2c.stride                     # Flash STM32F4DISCOVERY via ST-Link (OpenOCD)
stride flash PortableI2c.stride -D Board::F746Disco # Flash STM32F746G-DISCO via ST-Link (OpenOCD)
stride flash PortableI2c.stride -D Board::Uno --port=COM3 # Flash Arduino Uno via serial
```

## What the compiler does with it

- **Validates wiring, controllers, addresses and speeds at compile time.**
  Claiming a non-I2C peripheral, colliding with `console` or `gpioPin` pins
  (even across aliases like `D14` vs `PB9`), duplicating an I2C address on the
  same bus, or running a bus faster than `device.maxSpeed` are all compile-time
  errors.
- **Enforces single-domain bus ownership.** Accessing the same `i2cPort` from
  two different runtime domains (e.g., `PlatformLoopDomain` and
  `PlatformTimerDomain`) is rejected at compile time to prevent concurrent bus
  corruption.
- **Gives the driver the clock from the chip's `ClockTree`.** The build writes
  each bus's clock and speed to `stride_board.h`, and the driver
  (`drivers/i2c/<ip>.c`) makes its peripheral's timing from them: on STM32F4
  (`stm32.i2c.v1`, 42 MHz `Pclk1`) `CCR=0x8023` and `TRISE=13` (exact 400 kHz),
  on STM32F7 (`stm32.i2c.v2`, 54 MHz `Pclk1`) `TIMINGR=0x00A32A4B`. A speed the
  peripheral can't reach from its clock stops the build. The STM32 drivers work
  the values out once, when the program starts; the AVR's are constants.
- **Recovers stuck buses.** If a target holds SDA low after a reset or a
  timeout, the runtime switches SCL/SDA to open-drain GPIO, clocks SCL up to 9
  times, issues a STOP condition, and resets the I2C controller before restoring
  alternate-function mode.
- **Reports errors through Stride's internal status word.** All `I2c::*`
  platform modules set `status: on`, so NACK (`Status::IoError = 32`), timeout
  (`Status::Timeout = 16`), and busy-bus (`Status::Unavailable = 8`) appear in
  `<Var>.status` and `<Domain>.status` automatically.

## Swapping peripherals or porting to another board

Because the peripheral driver is factored out (`Mpu6050.stride`, `Lm75a.stride`)
and bound inside the rig (`module ReadTemperature` / `module ReadAccelZ`):

- **Swap the sensor chip** (e.g. MPU-6050 -> LM75A): change `import Mpu6050` to
  `import Lm75a` in the rig file, update `address: 0x48`, and call
  `Lm75a::Temperature(device: TempSensor)` inside `ReadTemperature` —
  `PortableI2c.stride` stays unchanged.
- **Move pins, bus, or address (`0x69`)**: edit only the rig file.
- **Target another STM32 board** (such as `NucleoG0B1RE` or `SaturnM7`): copy
  `I2cRigSTM32F746GDiscovery.stride`, overlay the new board, pick an `i2c`
  peripheral and its SDA/SCL pins, and add a `@with(Board::...)` variant in
  `PortableI2c.stride`.
