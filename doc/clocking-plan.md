# Clocking: plan for what remains

`clocking.md` describes what exists. This file plans the rest, in the order
it should be built. Each stage says what it adds to the schema, the
compiler and the data, how it is tested, and when it is done.

## Rules every stage follows

- **Facts about hardware are Stride data.** Chips, families, boards and
  SDKs are described in `.stride` files. stridec, stridegen and the runtimes
  stay generic executors: they know node kinds and step kinds, never a chip,
  a controller design or an SDK's names. If a stage seems to need `if (chip
  == ...)`, the schema is missing a property; add it.
- **New behaviour is a new declarative kind, which the compiler can check.**
  A new kind of node, step, rating or requirement can be checked; general
  code can't. An escape hatch to hand-written code is a last resort, and it
  must show in the data (a step that names it).
- **Every stage is tested on a made-up device as well as real ones,** to
  show that the rules don't depend on a vendor. Real devices are tested
  against their reference manual's procedure, write for write.
- **What can't be verified is written down.** Hardware that hasn't been
  flashed, a datasheet table only partly entered, or an assumption about a
  board goes in the device file's comments and in the stage's notes below.

## Where things stand

Done:

- the tree, its settings and register fields;
- the start sequence and its order checks;
- the core clock from the tree on every platform;
- pico-sdk fed from the tree;
- supply rails, with limits and wait-state tables that depend on them;
- whether a board's crystal is fitted (`fitted`), clock accuracy, and
  `externalClock` nodes (stage 1);
- peripherals' needs from their clocks (`clockNeeds`), and one lookup for
  a peripheral's clock (`peripheralClock`), which the STM32 console and I2C
  ports use (part of stage 2);
- crystal ranges on every device, and speed grades checked against the
  datasheets. This corrected the ATmega2560 to 4.5 to 5.5 V only;
- power levels: STM32 voltage scaling and over-drive, the RP2 core
  regulator (stage 3);
- the compiler emits the start-up, and no runtime has clock code
  (stage 4);
- `timedWrite`, `delay` and `callDriver` steps, the AVR prescaler written
  at start-up, and the CKSEL fuses checked before flashing (stage 5);
- `clockRequests` and the solver that chooses the settings for them
  (stage 6);
- every clock register field checked against the vendor's SVD or ATDF,
  `stride check-registers` (the first part of stage 8).

Checked on hardware (2026-12-02), with the clocks as shipped:
STM32F4DISCOVERY, STM32F746G-DISCO, NUCLEO-G0B1RE, Raspberry Pi Pico 2 and
Arduino Uno. Not yet checked:
- the STM32 sequences that run from HSE;
- Pico (RP2040), NUCLEO-F767ZI, Saturn M7 and the Mega.

## Stage 0: verify on hardware (before building more on it)

**Done** for the boards above with their stock clocks. Their board files
note it. Left: an HSE rig on each STM32 board (`CrystalF4` in
`clocktree_tests.cpp` is one), and the boards not yet at hand.

Flash PortableBlink (`stride flash ... -D Board::<Board>`) on each board we
have. Check that:

- the LED blinks at the expected rate. The tick is SysTick from
  `STRIDE_CORE_CLOCK_HZ` on STM32, and the SDK timer on Pico.
- the console prints readably at 115200 baud, which shows that the
  console's clock node is right;
- on STM32, a debugger reading RCC_CFGR.SWS, RCC_PLLCFGR and FLASH_ACR
  shows the values in `stride_board.h`.

Order: STM32F746G-DISCO first (it covers over-drive and 7 wait states),
then NUCLEO-G0B1RE (it must never wait for HSE), then STM32F4DISCOVERY, Pico
and Pico 2.

Done when every board that is at hand has been checked and the result is
noted in its board file. If a board fails, fix the data, then add a test
that would have caught it.

## Stage 1: board facts beyond the supply

**Goal.** The rest of what a board says about its clocks can be checked:
whether a crystal is really there, how accurate it is, and which clock pins
it drives.

**Done:**

- `fitted` (on, off, or a condition that warns), with tests on a made-up
  chip and on NUCLEO-G0B1RE, whose bridges were checked against UM2324;
- `accuracy` on sources, carried down the tree and counted in `clockNeed`
  tolerances;
- `externalClock` nodes;
- the RC oscillators' accuracy from the datasheets: STM32F4/F7 HSI 80000
  ppm, G0 HSI16 28500 ppm, AVR 8 MHz RC 100000 ppm.

**Left:**

- the boards' crystal ppm, which needs the crystals' own datasheets (Pico
  2: Abracon ABM8-272-T3);
- `externalClock` entries in devices that have such pins (STM32F4
  I2S_CKIN), when a peripheral uses them.

**Schema** (`ClockTree.stride`, `crystalInput` and `oscillator`):

- **`fitted` on `crystalInput`:** `on` (the default when a frequency is
  given), `off`, or a string saying what connects it ("solder bridge SB17").
  A used node whose `fitted` is a string is a warning naming the condition.
  When it is `off`, the node has no clock.
- **`accuracy`:** in ppm, on `oscillator` and `crystalInput`. The board
  gives the crystal's; the device gives its RC oscillators'.
- **`externalClock`:** a new kind of node, a pin a board can drive with a
  clock (I2S_CKIN, MCO from another chip). Its data is `frequency` and the
  pin. A board gives the frequency, just as for a crystal.

**Compiler.** The evaluator carries the worst-case accuracy down every path.
Through a PLL or divider, the ppm of the input carries over unchanged.
`ClockNode` gets `accuracyPpm`.

**Data.**

- NUCLEO-G0B1RE: `fitted: "SB17/SB19 closed (UM2324)"`. Check the bridge
  numbers against UM2324 before writing them.
- The boards' crystals: their ppm, where their schematics say.
- STM32 HSI accuracy from the datasheets (HSI16 ±1% is ±10000 ppm).

**Tests.**

- A board whose HSE depends on a bridge, run from HSE, warns.
- A board with HSE `fitted: off`, run from HSE, is an error.
- Accuracy carries through a PLL.

**Done when** no fact a board's documentation gives about its clocks has
to live in a comment.

## Stage 2: consumers (peripherals' needs, kernel clocks, timers, constants)

**Goal.** Every peripheral gets its clock from a node, with checks for what
its kind needs, and programs read frequencies as constants.

**Done:**

- `clockNeed { min: max: frequency: tolerance: why: }` records in a
  peripheral instance's `clockNeeds`;
- `peripheralClock(hw, tree, name)`, which checks those needs and the
  conditions of crystals on the clock's path. The STM32 console and I2C ports
  use it.
- The F4 I2C blocks need 2 to 50 MHz.

- `multiplier` nodes with `when`, for the STM32 APB timer clocks
  (`Apb1Timers`, `Apb2Timers`, the G0's `Timpclk`), and the timer
  peripherals that run from them;
- `kernelClock` on peripherals: the G0's RCC_CCIPR muxes and RP2's
  clk_peri. `selectInput` takes `nodes:` to write several muxes in one
  write per register;
- needs that scale with use, `clockNeed { per: "baud" atLeast: 16 }`, on
  every uart, checked for the console at the board's baud rate on every
  platform;
- `PlatformClocks::<Node>` constants for every clock of the tree;
- the RP2 devices' UART, SPI and I2C, and the AVR USARTs, as peripherals
  with their clocks.

**Left:**

- needs on a kind (the defaults the instance narrows). This needs the
  hardware schema outside the resolver.
- the baud error as a per-ip need;
- G0 kernel muxes that share a field (I2C2 with I2S1), and TIM1SEL and
  TIM15SEL;
- USB peripherals with their 48 MHz need. Their accuracy check already
  works.

**Schema.**

- **`kernelClock` on `_PeripheralType`:** a node, usually a mux, for
  peripherals with their own clock source (G0 USART1SEL, the H7 kernel
  clocks). Without one, the kernel clock is `clock`.
- **`clockNeeds` on each peripheral kind:** a list of requirement records,
  checked like ratings:
  - `clockNeed { frequency: 48000000 tolerance: 2500 }` (ppm, USB);
  - `clockNeed { max: 36000000 }` (ADC);
  - `clockNeed { multipleOf: ... }` (I2S MCLK).

  The kind gives defaults (the USB kind always needs 48 MHz), and the
  device's instance can narrow them.
- **The uart's needs come from the program's baud rate:** clock ≥ 16 ×
  baud, and a baud error under 2%. They are checked where the baud rate is
  known: the console now, and the program's uart configuration later.
- **`multiplier` as a node kind:** `input`, `factor`, and `when: {
  node: Pclk1 notEqual: 1 }` for the STM32 rule that APB timers run at
  twice the bus clock. `when` takes a node's divide setting, so it stays
  data.
- **Timer clocks:** each timer peripheral gets `clock: Apb1Timers`.

**Compiler.**

- **Checking needs:** `evaluateClockTree` checks every peripheral's needs
  against its node's frequency and accuracy (stage 1). A need applies only
  to peripherals the program uses, or ones a board role claims, such as
  the console.
- **Constants for programs:** `PlatformInitializer` declares one constant
  per used node, `PlatformClocks::<Node>` in Hz, besides
  `PlatformClockFrequency`. `Timer.stride`'s helpers take the timer's node
  constant instead of the core clock.
- **One way to look up a peripheral's clock:** the console code in
  `stm32_board.cpp` and in the AVR/Pico builders all ask
  `peripheralClock(hw, name)`.

**Data.**

- `clock:` on every peripheral of the RP2 devices (ClkPeri for the UARTs,
  ClkSys for the rest) and of the AVRs (Clkpr). Their peripherals are
  listed as `uartRx/uartTx` pin functions today. First list the instances
  as `uart` peripherals, as on STM32.
- `Apb1Timers`/`Apb2Timers` multiplier nodes on the F4 and F7, and a `Tim`
  multiplier on the G0.
- USB peripherals on the F4 and F7 with their 48 MHz need. This depends on
  stage 1 for accuracy: HSI can't meet ±0.25%.

**Tests.**

- A board using USB from a clock that isn't 48 MHz is an error.
- A baud rate the console's clock can't make is an error, and its message
  names the node.
- `PlatformClocks::Pclk1` exists and is 42 MHz on STM32F4DISCOVERY.
- The timer clock is twice Pclk1 when Pclk1 / 4, and equal when Pclk1 / 1.

**Done when** no peripheral in the library has a clock the compiler can't
name, and the timer helpers take their clock from the tree.

## Stage 3: power levels

**Goal.** Voltage scaling, over-drive and regulator levels become data with
checks. The build picks the lowest level that runs the clocks, instead of
`writeRegister` and `whenFaster`.

**Done** (December 2026):

- a `regulator` node with `powerLevel` entries (`value`, `steps`,
  `finish`), `clockRating { level: }` and `waitStateTable { level: }`;
- the evaluator picks the lowest level whose ratings hold, or the one
  `clockSetting Vos { level: }` names. Its error names the node that rules
  out each level.
- `setPowerLevel` and `finishPowerLevel`, with order checks: the level is
  entered before the clocks it limits change. The F7's over-drive needs
  two steps, because RM0385 puts VOS before the PLL and over-drive after
  it.
- `sdkDefine` takes `factor: "value"` for a regulator and a fixed `value:`.
- **Data:**
  - STM32F405/F407 scales 1 and 2;
  - STM32F7 scales 3 to 1 and over-drive (from 2.1 V);
  - STM32G0 ranges 1 and 2, with their wait-state tables and the PLL and
    HSE limits of RM0444 table 36;
  - RP2040 at 1.10 V (133 MHz) and 1.15 V (200 MHz);
  - RP2350 at 1.10 V (150 MHz).
- No device writes its regulator with a bare `writeRegister` step. The F7's
  over-drive bits are still `writeRegister` and `waitRegister`, but inside
  its level's `finish`.
- **Tests:**
  - a made-up chip;
  - the F7 at 216, 168 and 144 MHz, write for write against RM0385;
  - the F4 at 144 MHz;
  - the G0 at 16 MHz in range 2;
  - the RP2040 at 200 MHz, which gives pico-sdk 1.15 V.

**Left:**

- **Not checked on hardware:**
  - the G0's new PWR clock and VOS writes (the stock board stays in range
    1);
  - range 2;
  - the F7 below 216 MHz;
  - the RP2040 at 200 MHz.
- **Not described yet:**
  - the F42x/F43x/F446 levels;
  - the F7's scale 2 with over-drive;
  - the F7's APB limits for each scale (datasheet).
- Every node with a clock counts toward the level, used or not. Counting
  only the nodes the sequence starts would need the planner's notion of
  "used" in the evaluator.
- Over-drive could become typed (an enable and a ready bit, twice) instead
  of register steps.

The plan as it was written:

**Schema.**

- **A `regulator` node:** not a clock, but listed in the tree so steps can
  name it. Its `levels` are a list of `powerLevel { name: code: ratings:
  [...] steps: [...] }`. A level's ratings say which node frequencies it
  allows, with the same `clockRating` record as for supplies. Its steps
  enter it (the VOS field, over-drive's enable and ready bits).
- **Ratings keyed by level:** `clockRating { level: "scale1" max: ... }`,
  alongside `supply:`. Wait-state tables can be keyed by level too (the G0's
  range 1 and range 2).
- **A `setPowerLevel { node: Regulator }` step:** enters the chosen level,
  running that level's steps.

**Compiler.** The evaluator tries the levels in order, lowest first, and
keeps the first whose ratings hold for every node. Its error, when none
does, lists each level and the node that rules it out. The planner's
order check also requires `setPowerLevel` to come before any change to a
node whose rating depends on the level.

**Data.**

- **F4:** VOS scale 1 and 2. The F407 has one VOS bit; the F42x/F446 have
  two bits and over-drive. Give each chip its own levels.
- **F7:** VOS scales 1 to 3, plus over-drive.
- **G0:** range 1 and range 2, with their wait-state tables.
- **RP2040 and RP2350:** the core regulator voltages, VREG 0.85 to 1.30 V,
  with clk_sys limits. The SDK sets them from `SYS_CLK_VREG_VOLTAGE_MIN`,
  so the sequence passes that through `sdkDefine`. 200 MHz on RP2040 then
  becomes a valid setting.
- Remove the F7's `writeRegister` VOS step and its `whenFaster`.

**Tests.**

- The F7 at 216 MHz picks scale 1 with over-drive, and at 144 MHz picks
  scale 2 without it. Both are checked write for write against RM0385.
- A clock no level allows names the node.
- RP2040 at 200 MHz sets VREG 1.15 V.

**Done when** no device uses `writeRegister` for its regulator.

## Stage 4: the compiler emits the start-up

**Goal.** No runtime has clock code. The compiler puts the start-up into
the program for every framework, and the JIT and the C++ generator get it
too.

**Done** (December 2026):

- `strd::emitClockStart` (`stridejit/src/clockstart.cpp`) emits
  `__stride_clocks_start()` from the plan, as volatile read-modify-writes
  and polling loops. It is a free function on an `llvm::Module`, so it is
  tested on a bare module. `StrideEnvironment::emitClockStart` puts it in
  the program's module.
- `stride build` emits it for every board whose sequence has operations,
  just before the program object is written (`board_builder.cpp`). The
  register width comes from a new core property, `registerBits` (32 on the
  Cortex-M cores, 8 on AVR). A board with operations and no `registerBits`
  is an error.
- The STM32, AVR and Pico runtimes declare it weak and call it first in
  `main()`. The STM32 runtime's `clock_init()`, `STRIDE_CLOCK_MODIFY` and
  `STRIDE_CLOCK_WAIT` are gone. `stride_board.h` has no
  `STRIDE_CLOCK_STEPS`.
- **Tests:**
  - `ClockStart.*`: the STM32F4DISCOVERY function read back from its IR is
    the plan's 13 operations in order. Also 8-bit registers, an empty
    sequence, and the refusals (too wide, address out of range, a second
    definition);
  - the STM32 header test checks the header has no clock steps;
  - PortableBlink builds for F4Disco (13 operations), F746Disco (17),
    NucleoG0B1 and SaturnM7 (17). Each ELF defines
    `__stride_clocks_start`, and the F4's disassembly is the 13 operations
    in order. Uno, Pico and Pico 2 still link without it.

**Left:**

- **Hardware:** stage 0 again on one board per family (F4, F7, G0). The
  start-up now runs from the program, not the runtime.
- **The C++ generator:** no hardware builds through `Codegen::Cpp` yet, so
  it has no start-up to write. When it does, it writes the same operations
  as a C function with the same name.
- `llvm::gpio wait` was not needed: the emitter builds the loops itself,
  not through Stride code.

The plan as it was written:

**Compiler.**

- **The function:** a codegen pass emits `__stride_clocks_start()` from the
  plan, as volatile read-modify-writes and polling loops. This is the GPIO
  setup's `llvm::gpio modify` plus a new `llvm::gpio wait`. It isn't part
  of a domain, because it must run before the console and the tick start.
- **Entry point:** each runtime's `main()` calls it first; it is weak, so
  hardware without a sequence links. The C runtime's `STRIDE_CLOCK_STEPS`
  goes away.
- **C++ generator:** writes the same operations as a C function.
- **The JIT and hosted targets:** no operations; constants only.

**Tests.**

- The emitted IR for STM32F4DISCOVERY has the 13 operations in order.
- PortableBlink builds and links on every STM32 board, and its
  `clock_init` disassembly matches the header's operations, as checked by
  hand in step 2.
- Then stage 0 again on one board per family.

**Done when** `stride_stm32_runtime.c` has no clock code and the header
has no `STRIDE_CLOCK_STEPS`.

## Stage 5: more step kinds, and AVR clocks at run time

**Goal.** The step vocabulary covers the designs that need more than a
write and a wait.

**Done** (December 2026):

- **Steps:**
  - `timedWrite { register: unlock: value: nodes: within: }`. It writes
    `unlock`, then `value` plus the codes of `nodes`, as two constant
    stores. The register comes from the nodes' fields when it is left out.
    Its nodes count as written for the order checks.
  - `delay { cycles: }` or `delay { us: }`. Microseconds are counted at the
    core's `max`, so the wait is never shorter. It is emitted as a loop
    over a volatile 32-bit counter.
  - `callDriver { function: nodes: }`. It calls `void function(void)`. Its
    nodes count as started and written.
- **Operations:** `ClockOperation` has `TimedWrite`, `Delay` and `Call`, and
  the emitter makes them.
- **AVR:**
  - CLKPR has its field (0x61, bits 3..0, codes 0 to 8). The ATmega328P
    and ATmega2560 sequences are `timedWrite { nodes: [Clkpr] unlock: 0x80
    within: 4 }`.
  - On the Uno and the Mega it compiles to `ldi r24, 0x80; sts 0x61, r24;
    sts 0x61, r1`, 2 cycles between the writes.
  - CKDIV8 no longer matters.
- **Fuses:**
  - The `SystemClock` mux has a `fuseField` with each CKSEL code's input,
    crystal range and bypass (datasheet tables 13-1 to 13-5 and 10-1 to
    10-5).
  - `checkClockFuse` compares a fuse byte with the settings.
  - `stride flash` reads each fuse with `avrdude -U lfuse:r:<file>:h` and
    refuses on a mismatch. It does so only when the avrdude flasher has
    `readsFuses: on`, and it never writes fuses.
- **Tests:**
  - `ClockTree.StepsBeyondWritesAndWaits` (a made-up chip) and
    `ClockTree.AvrPrescalerIsWrittenAtStartUp`;
  - `ClockTree.AvrFusesAreChecked`: the stock 0xFF, the RC, the wrong
    crystal range, external clock against a crystal, and a reserved code;
  - `ClockStart.AvrPrescalerIsATimedWrite` (two stores and nothing
    between) and `ClockStart.DelaysAndDriverCalls`;
  - `AvrdudeFuses.ReadsTheHexFormat`.

**Left:**

- **Hardware:** an Uno flashed with PortableBlink. It should blink as
  before (CLKPR written to 1, as it was). A rig with `divide: 8` should
  blink at the same rate, since `F_CPU` follows.
- **The fuse check on a programmer:** it has not been run against avrdude.
  The test reads avrdude's file format, but not through a fake avrdude,
  since `findAvrTool` can't be pointed at one. It needs an ISP programmer
  and `--port=usb`.
- **The Mega's bootloader** (stk500v2) may read the real fuses. If it does,
  the Mega's flasher can turn `readsFuses` on. Not checked.
- **SUT and CKOUT** are not described: they don't change the frequency.
- A `delay` counts loop iterations, each more than one cycle, so it waits
  longer than asked: several times longer on a Cortex-M.

The plan as it was written:

**Schema.**

- **`timedWrite { register: unlock: value: within: 4 }`:** a protected
  write, CLKPCE then CLKPR within 4 cycles on AVR. The emitter (stage 4)
  generates the two stores back to back with interrupts off. A runtime
  can't express that, which is why it waits for stage 4.
- **`delay { cycles: }` or `delay { us: }`:** for oscillators that need a
  start-up time instead of a ready bit.
- **`waitRegister`:** already exists. SAMD's sync-busy bits use it.
- **`callDriver { function: "..." }`:** the escape hatch: a C function the
  framework provides. The order checks treat it as starting and setting
  every node it lists in `nodes:`.

**Data.**

- **AVR:** `clockSequence: [timedWrite { register: CLKPR ... }]`. CLKPR
  gets its register fields, and the divider becomes settable at run time.
- **AVR fuses:** a `fuses` record on the device (CKSEL, CKDIV8, with their
  codes). `stride flash` reads the fuses with avrdude before writing and
  refuses when they don't match the tree's SystemClock choice. It never
  writes fuses.

**Tests.**

- The AVR CLKPR sequence emits the two stores with nothing between them.
- A fuse mismatch is reported, using a fake avrdude in the test, as the
  `commandFlasher` tests do.

## Stage 6: the solver and clock requests

**Goal.** A project names the frequencies it needs and the compiler finds
the settings.

**Done** (December 2026), as `clocking.md` "Clock requests" describes:

- `clockRequest { node: frequency: tolerance: }` on any hardware layer.
  `frequency: ClockTree::FastestFrequency` asks for as fast as possible. `tolerance` is in ppm and
  counts the source's accuracy, as a `clockNeed` does.
- **Free and fixed settings:** the settings of the layer that gives the
  requests, and of the layers above it, are fixed. Those below are free.
- **The search:** mux combinations, then a depth-first search over the
  factors with interval bounds. Of the candidates, only those the evaluator,
  the order checks and the console's needs accept count. Nodes nothing
  needs are turned off.
- **The ranking:** the plan's order, refined:
  1. misses past tolerance;
  2. `max` frequencies;
  3. exactness;
  4. phase-detector input;
  5. power level;
  6. fewest changes.
- **Output:** `stride build -v` prints the chosen settings.
- **Tests:**
  - a made-up chip: max, exact, jitter before level, fixed settings, accuracy
    against tolerance, unmeetable, the printed settings round-tripping;
  - F4: 168 MHz with PllQ 48 MHz from HSE, and HSI's accuracy failing USB;
  - G0: 48 MHz in range 1, and 16 MHz from HSISYS in range 2 with the PLL
    off.

**Left:**

- **Needs of other peripherals as requests:** only the console's count
  now. The program's peripherals (I2C ports, timers) could count once the
  build knows which the program uses before it evaluates the tree.
- **Range requests:** `frequency: min` (as slow as possible, for low power),
  and requests with a `min:`/`max:` range.
- **Muxes off the requested paths:** they keep their given input. One whose
  input breaks a limit after the solver changes a clock is an error, not a
  choice.
- **Larger designs:** the search is exponential in the free muxes on the
  requested paths. Independent PLLs (H7's three) multiply. Splitting the
  search where paths share no free setting would keep them apart.
- **The ranking:** it doesn't weigh a crystal over an RC oscillator when
  both meet a request. Accuracy could be its own tie-break.

**Schema.** `clockRequests: [clockRequest { node: Hclk frequency:
ClockTree::FastestFrequency }, clockRequest { node: PllQ frequency:
48000000 tolerance: 2500 }]` on the board or the project's rig. Peripherals' needs from stage 2 act as
requests too.

**Compiler.**

- **Search:** over every free setting (factors, mux choices, power levels)
  within its limits, keeping only candidates the evaluator accepts. A PLL
  has about 10^5 to 10^6 factor combinations, which is quick at compile
  time.
- **Ranking:** how far each request misses, then lower VCO jitter (a
  higher phase-detector input), then the lower power level.
- **Settings the project fixed stay fixed.**
- **Output:** a `clockSettings` list, the same thing a project writes by
  hand. Everything after it (evaluation, planning, emitting) is unchanged.
  `stride build -v` prints the chosen settings so they can be pasted into a
  rig.

**Tests.**

- F4: `Hclk max` with USB gives 168 MHz with Q = 48 MHz.
- G0: `Hclk 48 MHz` picks the lowest power level.
- A request no setting meets is an error, naming the closest candidate.

## Stage 7: more designs

Each design should need only data. If one needs C++, that is a schema gap,
and it is fixed in the schema first.

| Design | Needs from earlier stages | New data |
|---|---|---|
| STM32H7 | fractional PLL factors (`clockField { fraction: { bits: 13 } }`), power levels, kernel clocks | three PLLs with P, Q and R outputs, the D1/D2/D3 domains |
| SAMD21/51 | `waitRegister` for sync-busy, muxes in front of each consumer | GCLK generators as mux + divider pairs; DFLL48M as a PLL with a reference |
| nRF52 | none | HFINT and HFXO as a mux; LFCLK |
| i.MX RT | a factor that is a numerator over the register value (PFD: 18 / N) | PLLs, PFDs, clock roots |
| ESP32 | `sdkDefine` or `callDriver` | CPU frequency presets |
| RP2 without the SDK | glitchless and aux muxes as two steps | only if a project needs settings the SDK can't make |
| Multi-core chips (RT595) | a `coreClock` per core | one per `coreInstance` |

For each design:

1. Write the tree, settings and sequence.
2. Test the sequence write for write against the vendor's own start-up
   code.
3. Add PortableBlink support and build it.
4. Run stage 0 when the board is at hand.

## Stage 8: generating devices

Writing register fields by hand is the slowest and most error-prone part
of each family.

- **Generate the register data:** `tools/devicegen` (`hardware_model.md`)
  should generate the trees' register data from CMSIS-SVD: the field
  positions and widths, and the enable and ready bits.
- **Keep the rest hand-written:** limits, ratings, wait-state tables and
  sequences, in an overrides file that the generator merges.
- **A check that works today:** compare every field in a hand-written tree
  with the SVD's, so register mistakes surface without hardware.

**Done, the check** (December 2026), as `clocking.md` "Checking registers
against the vendor's" describes:

- `stride check-registers` compares the clock tree's fields, the sequence's
  register fields, the clock gates and the fuse fields with the file a
  device names in `registerDescription: vendorFile { file: url: sha256: }`.
  It downloads the file into `local/vendor/` and checks its sha256.
- It reads CMSIS-SVD and Microchip ATDF, so the AVR devices are checked
  too.
- `vendorErratum` records where the vendor's file is wrong, with the
  manual's section; an erratum nothing needs is reported.
- **Found:** the STM32F4's FLASH_ACR LATENCY was a bit too wide (fixed);
  the F407 SVD lacks PWR_CR VOS and the G0B1 SVD makes PLLN a bit too wide
  (errata).
- **Tests:** `RegisterCheck.*`: a made-up SVD and chip (fields that agree,
  a wrong shift, width and address, a field spanning two, clock gates in a
  `dim` cluster, `derivedFrom`), a made-up ATDF with fuses, errata, and
  every stock device against its file when it has been downloaded.

**Done, generating** (December 2026), as `clocking.md` "Generated device
files" describes. It is `stride devicegen` rather than a separate
`tools/devicegen`, since it reuses the check's SVD and ATDF reader:

- **The source is the overrides file:** `hardware/<family>/sources/<Name>.stride`
  is the device file with `vendorBit`, `vendorField` and `vendorMask` naming
  the vendor's fields where the bits were. Limits, ratings, wait-state
  tables, sequences, errata and comments are written by hand there and
  copied. A key the record gives itself wins over the vendor's.
- **The output is committed:** `devices/<Name>.stride`, headed "Generated
  by stride devicegen ... Do not edit". `--check` fails on a difference.
- **STM32F7:** `STM32F7xx` is generated, 66 fields from `STM32F7x6.svd`.
  The generated file is the hand-written one plus the header and the
  family's `registerDescription`: every field came out as it was typed, so
  the tree, the operations and the emitted start-up are unchanged.
- **STM32F4 and STM32G0:** `STM32F4xx` (53 fields), `STM32F407VG` (3, its
  ADC2, ADC3 and DAC clock gates) and `STM32G0xx` (61) are generated too.
  Every field came out as it was typed. The F4's VOS bit stays typed,
  since the SVD lacks it, and the G0's PLLN gives `width: 7` over the
  SVD's 8. Their errata moved from the chips to the families, which the
  chips inherit.
- **Tests:** `RegisterGen.*`: fields from a made-up SVD (split fields
  included), what the source gives winning, errors that name the device,
  line, node and field, the output's folder and line endings, and every
  stock source regenerated against its committed file.

**Left:**

- **The AVRs:** ATDF names need a convention for fuse fields
  (`FUSE.LOW.CKSEL`), which `vendorField` doesn't have yet.
- **Errata per file:** a chip inherits its family's errata even when it
  names another vendor file. A chip whose own file is right there would
  have the erratum reported as not needed. No stock chip does so far; an
  erratum could name the file it is about.
- **Base addresses:** peripheral and port addresses (`RCC @ 0x40023800`)
  are still typed; they could name the SVD's peripheral the same way.
- **Masks built from several fields:** `alsoSet: 0x0300` (PRFTEN | ARTEN)
  is still a number.
- **Generating from the vendor's file alone:** nodes, limits and sequences
  stay hand-written; only register positions are generated.
- **The rest of the device:** peripheral base addresses, GPIO registers and
  interrupt numbers can be checked the same way; only the clocks are now.
- **Field meaning:** the check sees bits, not meaning. An enable bit typed
  where the ready bit is would pass; `--list` shows the vendor's names to
  read. A device could name each field's vendor name to make this a check.
- **RP2:** its trees have no register fields until Stride starts its clocks
  without the SDK.
- **The F42x/F43x, F401 and F411:** they need their own chip files, with
  LATENCY and VOS as their manuals give them.

## Stage 9: changing clocks at run time

Low-power modes and switching audio rates: a device lists alternative
settings, and a Stride state machine decides when to switch. The compiler
generates each switch's operations and its constants, so programs never
write clock registers. This is out of scope until domains can change rate.

## Order and dependencies

```text
0 hardware check ─┐
1 board facts ────┼─> 2 consumers ─> 6 solver
3 power levels ───┘        │
4 emitted start-up ─> 5 step kinds (timedWrite needs 4)
7 designs: after 2-5 for what each needs; 8 helps every design
9 run-time changes: last
```

Stages 1 to 3 are each a few days of work and independent of one another.
Stage 4 touches the LLVM backend and is the largest. Stage 6 needs 2 and 3
so that its search space is right.
