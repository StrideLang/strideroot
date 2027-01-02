# Adding devices and boards

Read this before you add or change anything under `hardware/`.
The design behind it is in `doc/hardware_model.md` (peripherals, generated
device files), `doc/clocking.md` (clocks) and `doc/hardware_components.md`
(distribution, lifecycle).

## The rule

**Facts about hardware live in Stride files, never in C++ or in a runtime.**
The compiler, `stride build` and the runtimes read the data and act on it.
They may know a *register design* (an `ip`, such as `stm32.usart.v1`), but
never a chip, family or board name. If you need `if (chip == ...)` anywhere,
the data is missing a property: add the property to the schema
(`library/1.0/Framework.stride`, `Gpio.stride`, `Peripheral.stride`,
`Flasher.stride`) instead.

Every key must be one the schema declares. The compiler checks each hardware
file against those types and reports an unknown key, such as `analog:` on a
`pin`, as an error with its file and line.

## Where files go

Hardware is grouped by family, not by platform: `hardware/<family>/boards/`,
`devices/` and `cores/` (`hardware/stm32f4/devices/STM32F407VG.stride`). A
family may hold only cores (`hardware/cortex-m/cores/`). Names are unique
across families: the compiler reports a name two families declare.

No board, device or core says which platform runs it, so don't write
`platform:`. A platform lists the chips it runs in its
`platforms/<P>/Platform.stride` (`supportedDevices`), and a board runs on the
platforms that list one of its layers. A new chip needs that line, or no
platform builds for it.

## Layers

Each layer `overlays` the one below. Properties merge upward: a record merges
key by key, a list of named entries merges by name (an entry of the same
name and type merges key by key; another type replaces it), and anything else is
replaced. So each layer states only what is new or different.

| Layer | Example | Holds |
|---|---|---|
| core | `hardware/cortex-m/cores/CortexM4.stride` | triple, pointer width, types, FPU present, codegen |
| family | `hardware/stm32f4/devices/STM32F4xx.stride` | cpu, fpu, clock, clockTree, clockSettings, coreClock and clockSequence, gpioLayout, ports, peripherals, flashers (OpenOCD's target), resources |
| chip | `hardware/stm32f4/devices/STM32F407VG.stride` | memory, what differs from the family (fpu, clock, clockTree limits), flashers (probe-rs' chip) |
| board | `hardware/stm32f4/boards/STM32F4Discovery.stride` | pins and their names, console, crystal (clockTree: crystalInput Hse { frequency: }), flashers (probe, speed), defaultFlasher, usb ids, image, toolchain |
| project rig | `examples/PortableBlink/BlinkRigSTM32F4Discovery.stride` | gpioPins: how the project uses the board's pins; clockSettings changes |

A family layer is a `device` that other devices overlay. List it in the
platform file's imports, but not in `supportedDevices` (it is not a chip you
can buy).

## Writing a family

- **Ports**: give each port its base address with `@`, and put the register
  offsets every port shares in one `gpioLayout` record:
  ```stride
  gpioLayout: { width: 32 input: 0x10 output: 0x14 outputSet: 0x18 ... fields: [...] }
  ports: [
      gpioPort GPIOA @ 0x40020000 { clockGate: { register: 0x40023830 bit: 0 } },
      ...
  ]
  ```
  A port that states a register itself overrides the layout.
- **Peripherals**: one entry per instance, at its base address, in the kind's
  vocabulary from `library/1.0/Peripheral.stride` (`uart`, `spi`, `i2c`,
  `i2s`, `sai`, `timer`, `adc`, `dac`, `dma`, `can`, `usb`):
  ```stride
  uart USART2 @ 0x40004400 { ip: "stm32.usart.v1" clock: Pclk1 clockGate: { register: 0x40023840 bit: 17 } }
  ```
  - The kind says what the peripheral does.
  - `ip` names its register design, so drivers are written per `ip`. Two
    instances share an `ip` only if one driver runs both unchanged.
  - An STM32 family also lists its `clockController` (RCC), `flashInterface`
    and `power` controller, the blocks its `clockSequence` writes to.
  - `clock` names the `clockTree` node that clocks it (`Pclk1`). Baud
    rates and timer periods are computed from that node's frequency.
  - If an instance can do a second job, list that kind in `alsoAs`
    (for example STM32 `SPI2` with `alsoAs: ["i2s"]`).
- **Analog pins**: give each pin's ADC input and DAC output in the device's
  `pinFeatures`, not on board pins. A board's pins pick them up by port and
  bit:
  ```stride
  pinFeatures PA4 { port: GPIOA bit: 4 adc: 4 dac: 1 }
  pinFeatures PF10 { port: GPIOF bit: 10 adc: { unit: ADC3 channel: 8 } }
  ```
  A plain number is a channel of the device's first `adc` (or `dac`)
  peripheral. Name the unit for a channel that only another unit reads; it
  must be one of the device's peripherals of that kind.
- **Pins a program can't use, or must take care with**, in `pinFeatures`:
  - `reservedBy: "Flash"`: what holds the pin. A `gpioPin` on it is an error.
  - `caution: Gpio::CautionStrapping` (or `CautionDebug`), with an optional
    `cautionNote`: a `gpioPin` on it gets a warning but builds.
  - `limits: { mode: [Gpio::PinInput, Gpio::PinAnalog] pull: [Gpio::PullNone] }`:
    what the pin allows, where it is less than the device (an input-only
    pin). `modes` can only add.

  Put each fact in the layer that owns it. A module, such as a WROVER
  module's PSRAM pins, is a device over the chip: give its entries the
  chip's names so they merge (`pinFeatures GPIO16 { port: GPIO bit: 16
  reservedBy: "Psram" }`).
- **Drivers**: a peripheral's `ip` names its driver. An I2C peripheral with
  `ip: "a.b.c"` is driven by `drivers/i2c/a.b.c.c`, and the build finds it by
  that name: a new one needs a file there, and nothing in the compiler. The
  driver makes the peripheral's timing from the clock and speed that
  `stride_board.h` gives it, and refuses the ones it can't reach with
  `_Static_assert`. See `drivers/i2c/stm32_i2c_common.h` for what an STM32
  driver defines and `drivers/i2c/avr.twi.v1.c` for an AVR one.
- **Identity**: `debugId: { register: mask: value: }` says how a debug probe
  recognizes the chip, which is how `stride devices` and the check before
  flashing tell boards behind the same kind of probe apart. The family gives
  `register` and `mask`, and each chip its `value`.
- **Clocks**: describe them as a `clockTree` of nodes with `clockSettings`,
  name the core's node in `coreClock`, and give the order they start in as
  a `clockSequence` (`library/1.0/ClockTree.stride`, `doc/clocking.md`).
  Leave `clock` out: the core clock is the `coreClock` node's frequency,
  and a layer that states `clock` must agree with it.
  - Describe what the chip has, not only the default path: every source a
    mux can pick, and PLL outputs that are off (`enable: off`).
  - Default to the internal oscillator, so the family works on any board.
  - Give the supply: `supplies: { vdd: <nominal mV> }` and `supplyLimits:
    { vdd: { min: max: } }`. Copy the datasheet's speed grades as node
    `ratings` and its wait-state rows as `waitStateTable`s. Enter only rows
    you have checked; a board outside them is then an error, not a guess.
  - Name nodes as the reference manual does (`Hsi`, `MainPll`, `Sysclk`,
    `Pclk1`).
  - Copy the limits from the datasheet, and the register fields from the
    reference manual (or the SVD). Give each factor's codes with `encode`
    or `offset`.
  - Write the sequence in the order the reference manual gives:
    - the regulator before the PLL;
    - the PLL's factors only while it is off;
    - the wait states before the clock goes up;
    - the switch last.

    A step for a node that isn't used does nothing, so list `startClock`
    for every crystal input. The build checks the order: every used node
    started and set, nothing switched to before it is set up, and wait
    states before the clock goes up.
  - When the framework's SDK starts the clocks (pico-sdk), the sequence is
    `sdkDefine` steps that hand the tree's settings to the SDK by its own
    names (`sdkDefine { name: "SYS_CLK_HZ" node: ClkSys }`). The SDK's names
    belong in the device file, never in stridec.
- **No interrupts yet**: don't declare interrupt capabilities until the
  runtime has vectors for them (`doc/hardware_model.md`, "Later").

## Writing a chip

Overlay the family, and add only `memory`, the chip's probe-rs name
(`flashers: [probeRs ProbeRs { chip: }]`), its resources (for example the FPU precision) and anything that
differs from the family. Name the package in the header comment.

## Writing a board

- Overlay the chip.
- List `pins`, using both the silkscreen names and the chip names.
- Add `console: { peripheral: tx: rx: select: baud: }` when the board has a
  serial port wired to USB or a header. `select` is the pins' alternate
  function number. The console's pins are reserved: a project's `gpioPin`
  on them is an error.
- Say what the board wires to its pins, on the `pin` entry. Use `reservedBy`
  when a program can't use the pin, and `caution: Gpio::CautionBoardWired`
  with a `cautionNote` ("BOOT button to ground") when it shares the pin with
  what is wired. Either one applies to every label of the chip pin.
- Give the crystal as a node of the device's tree, even when the default
  clocks don't use it: `clockTree: [crystalInput Hse { frequency: <Hz> }]`.
  Add `bypass: on` when it is a clock signal (an ST-LINK's MCO) rather than
  a crystal. Give the voltage the board feeds the chip when it isn't the
  device's nominal one: `supplies: { vdd: 3000 }`.
- Say how it is flashed in `flashers`, using the same entry names as the
  device so they merge: `openocd OpenOCD { interface: "interface/stlink.cfg"
  speed: 2000 }`. Leave out `transport` unless the probe needs one; OpenOCD's
  interface script picks it. When the device lists another tool first, name
  the one `stride flash` uses: `defaultFlasher: Picotool`. The kinds and
  their options are in `library/1.0/Flasher.stride`. For any other tool,
  write a `commandFlasher` with its program and command line, rather than a
  new kind: the device gives the program, the arguments and the chip's
  `values`, and the board adds its own `values` (a baud rate).
- Say in the header comment which board revisions the file covers and what
  differs between them (for example, which revisions have a USB serial port).

A user's own board is the same file in their project folder (it is searched
first) or in their own component (`doc/hardware_components.md`).

## Where values come from

Copy addresses and limits from the vendor's reference manual and datasheet,
and cite the section in a comment. The goal is to generate family and chip
files instead of writing them by hand (`doc/hardware_model.md`, "Generated
device files"):

- CMSIS-SVD gives peripheral base addresses, registers and interrupts.
- The vendor's pin database gives packages, pins and each pin's alternate
  functions. For STM32 that is `STM32_open_pin_data`;
  `platforms/ST/stm32f4.stride` is an older hand-made table of the same data.
- The datasheet's electrical characteristics give clock limits, flash wait
  states and voltage ranges. No machine-readable source exists for these, so
  they stay hand-written in a small overrides file that the generator merges.

`stride devicegen` does this for clock register fields so far
(`doc/clocking.md`, "Generated device files"). A file it wrote starts with
`# Generated by stride devicegen from sources/<Name>.stride and <file>.` Don't
edit it: change `hardware/<family>/sources/<Name>.stride`, run
`stride devicegen` and commit both.

## Checks before you finish

1. `HardwareResolver` resolves the board, and the values you added come out
   right. Add a test to `stridegen/tests/hardwareresolver_tests.cpp`.
2. For an STM32 board, `resolveStm32Board` accepts it and the clocks are the
   ones you expect. Add a test to `stridelang/tests/cli_test.cpp`. For a new
   family, check its `clockSequence`'s operations write for write against
   the reference manual's procedure, as `ClockTree.Stm32SequencesMatchTheOldRuntime`
   does (`stridegen/tests/clocktree_tests.cpp`).
3. `stride build examples/PortableBlink/PortableBlink.stride -D Board::<Board>`
   links. Then check the ELF with `arm-none-eabi-readelf -A` (CPU and FPU),
   look at the vector table (`objdump -s -j .isr_vector`: the initial stack
   pointer is at the top of RAM), and disassemble the console code to confirm
   its register addresses.
4. Write down what has not been tried on hardware.
