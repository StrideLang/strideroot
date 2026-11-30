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
| family | `hardware/stm32f4/devices/STM32F4xx.stride` | cpu, fpu, clocks and clockLimits, gpioLayout, ports, peripherals, flashers (OpenOCD's target), resources |
| chip | `hardware/stm32f4/devices/STM32F407VG.stride` | memory, what differs from the family (fpu, clock, clockLimits), flashers (probe-rs' chip) |
| board | `hardware/stm32f4/boards/STM32F4Discovery.stride` | pins and their names, console, crystal (clocks.hse), flashers (probe, speed), defaultFlasher, usb ids, image, toolchain |
| project rig | `examples/PortableBlink/BlinkRigSTM32F4Discovery.stride` | gpioPins: how the project uses the board's pins; clock changes |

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
  uart USART2 @ 0x40004400 { ip: "stm32.usart.v1" bus: "apb1" clockGate: { register: 0x40023840 bit: 17 } }
  ```
  - The kind says what the peripheral does.
  - `ip` names its register design, so drivers are written per `ip`. Two
    instances share an `ip` only if one driver runs both unchanged.
  - An STM32 family also lists its `clockController` (RCC), `flashInterface`
    and `power` controller. The clock controller's `ip` (`stm32.rcc.f4`,
    `stm32.rcc.g0`) picks how the runtime makes the clocks
    (`doc/clocking.md`).
  - `bus` names the clock that feeds it, using a name from the clocks.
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
- **Clocks**: `clock` is the core clock the runtime sets up, `clocks` says how
  it is made, and `clockLimits` says what the silicon allows. `stride build`
  checks that `clocks` stays within `clockLimits` and that the result equals
  `clock`. Default to the internal oscillator, so the family works on any
  board. See `doc/clocking.md`.
  - Also describe the clocks as a `clockTree` of nodes, with
    `clockSettings` and `coreClock` (`library/1.0/ClockTree.stride`).
    Describe what the chip has, not only the default path: every source a
    mux can pick, and PLL outputs that are off (`enable: off`).
  - Name nodes as the reference manual does (`Hsi`, `MainPll`, `Sysclk`,
    `Pclk1`). Copy the limits from the datasheet, as for `clockLimits`.
  - On STM32 the tree must give the same frequencies as `clocks` until
    the build switches to it. The stridelang test
    `Stm32ClockTreeMatchesClocks` checks that.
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
  a crystal. On STM32 also give it as `clocks: { hse: <Hz> }` while the
  build still reads `clocks`.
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

When the generator exists, a generated file starts with
`# Generated by tools/devicegen from <sources>. Do not edit.`, and fixes go in
the overrides file.

## Checks before you finish

1. `HardwareResolver` resolves the board, and the values you added come out
   right. Add a test to `stridegen/tests/hardwareresolver_tests.cpp`.
2. For an STM32 board, `resolveStm32Board` accepts it and the clocks are the
   ones you expect. Add a test to `stridelang/tests/cli_test.cpp`.
3. `stride build examples/PortableBlink/PortableBlink.stride -D Board::<Board>`
   links. Then check the ELF with `arm-none-eabi-readelf -A` (CPU and FPU),
   look at the vector table (`objdump -s -j .isr_vector`: the initial stack
   pointer is at the top of RAM), and disassemble the console code to confirm
   its register addresses.
4. Write down what has not been tried on hardware.
