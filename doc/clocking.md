# Clocking in Stride

Status: done for STM32F4, F7 and G0, where the clock tree, its registers and
the order the clocks start in are all data. `stride build` checks them, and
the STM32 runtime runs the register writes it generates. The RP2040, RP2350
and AVR trees are described only. The rest (peripherals' needs, power levels,
the solver, emitting the steps from the LLVM backend) is design.

## Why

A program's timing, baud rates, timer periods, audio sample rates and flash
wait states all follow from the clocks. A device states `clock: <Hz>`, and
the runtime has to make that true. Until November 2026 the STM32 runtime
didn't: it ran at the 16 MHz reset clock while the program was told 168 MHz.

The goal is that clocks are:

1. **Described** as data: what the chip can do, what the board adds
   (crystals, external clocks), and what the project asks for.
2. **Validated** at compile time against the chip's limits, with errors that
   name the clock and the limit.
3. **Solved**: a project asks for frequencies ("core as fast as possible, USB
   at 48 MHz, I2S at 48 kHz × 256"), and the compiler finds the settings.
4. **Generated** as register writes that each backend emits in its own form.
5. **Known to programs and to other passes**: the frequencies become
   compile-time constants for timers, baud rates and sample rates.

## The clock tree

`library/1.0/ClockTree.stride` defines the schema. A device describes its
clocks with four properties:

- `clockTree`: the nodes, and the registers each one is set in.
- `clockSettings`: how each node is set.
- `coreClock`: the node the core runs from. Its frequency must equal
  `clock`.
- `clockSequence`: the order the registers are written in.

```stride
coreClock: Hclk
clockTree: [
    oscillator Hsi { frequency: 16000000 },
    crystalInput Hse {
        min: 4000000 max: 26000000
        enableBit: { register: 0x40023800 bit: 16 }
        readyBit: { register: 0x40023800 bit: 17 }
        bypassBit: { register: 0x40023800 bit: 18 }
    },
    mux PllSource {
        inputs: [Hsi, Hse]
        selectField: clockField { register: 0x40023804 shift: 22 width: 1 encode: [0, 1] }
    },
    pll MainPll {
        input: PllSource
        refDivider: clockField { min: 2 max: 63 register: 0x40023804 shift: 0 width: 6 }
        multiplier: clockField { min: 50 max: 432 register: 0x40023804 shift: 6 width: 9 }
        vcoIn: { min: 950000 max: 2100000 }
        vcoOut: { min: 100000000 max: 432000000 }
        enableBit: { register: 0x40023800 bit: 24 }
        readyBit: { register: 0x40023800 bit: 25 }
    },
    divider PllP {
        input: MainPll
        divide: clockField { values: [2, 4, 6, 8] encode: [0, 1, 2, 3] register: 0x40023804 shift: 16 width: 2 }
    },
    mux Sysclk {
        inputs: [Hsi, Hse, PllP]
        max: 168000000
        selectField: clockField { register: 0x40023808 shift: 0 width: 2 encode: [0, 1, 2] }
        statusField: clockField { register: 0x40023808 shift: 2 width: 2 }
    },
    ...
]
clockSettings: [
    clockSetting PllSource { select: Hsi },
    clockSetting MainPll { refDivider: 16 multiplier: 336 },
    clockSetting PllP { divide: 2 },
    clockSetting Sysclk { select: PllP },
    ...
]
```

| Kind | What it is | Its data | Its setting |
|---|---|---|---|
| `oscillator` | Fixed source inside the chip | `frequency` | `enable` |
| `crystalInput` | Pins for a crystal or a clock signal | `min`, `max`, `bypassBit`; the board gives `frequency` and `bypass` | `enable` |
| `pll` | input / refDivider × multiplier | `input`, `refDivider`, `multiplier`, `vcoIn`, `vcoOut` | `refDivider`, `multiplier`, `enable` |
| `divider` | Prescaler or PLL output divider | `input`, `divide` | `divide`, `enable` |
| `mux` | Picks one input | `inputs`, `selectField`, `statusField` | `select`, `enable` |

The rules:

- **Limits and output frequency:** every node may give `min` and `max` for
  its output frequency, and may have an `enableBit` and a `readyBit`,
  written `{ register: bit: }`.
- **Factors:** a factor is a `clockField`. It gives the limits of the
  setting (`min`, `max`, `values`) and where its code goes (`register`,
  `shift`, `width`). The code is `encode[i]` for `values[i]`, or the value
  minus `offset`, so a register that holds M − 1 has `offset: 1`.
  - These are the same values-and-codes pattern as `gpioField { options:
    codes: }`.
  - Register addresses are absolute, as in `clockGate`.
  - A factor without a register is described only.
- **PLL outputs:** a PLL's frequency is its VCO's, and each output is a
  `divider` node. An output with its own enable has an `enableBit`, and
  `clockSetting { enable: off }` turns it off.
- **Who writes what:** the tree holds what the chip can do and the settings
  what it does. Both are named lists, so each layer changes them by name and
  key.
  - A board gives its crystal: `clockTree: [crystalInput Hse { frequency:
    8000000 bypass: on }]`.
  - A project changes a factor: `clockSettings: [clockSetting MainPll {
    multiplier: 400 }]`.
  - Settings can't be a record keyed by node name, because record keys must
    start lowercase.

## Starting the clocks

`clockSequence` lists steps, each a typed record without a name:

| Step | What it does |
|---|---|
| `startClock { node: Hse }` | Sets `bypassBit` when the board bypasses it, then `enableBit`, then waits for `readyBit` |
| `configurePll { node: MainPll with: [PllSource, PllP, PllQ] }` | Turns the PLL off and waits. Writes its factors and the `with` nodes' fields: a mux's choice, a divider's code and `enableBit` (cleared when it is off). Turns it on and waits for lock. |
| `setWaitStates { clock: Hclk upTo: [...] field: clockField { ... } alsoSet: 0x0300 }` | Writes the number of wait states the clock needs (the first `upTo` it doesn't exceed) and waits until they read back. `alsoSet` sets prefetch and cache bits in the same register. |
| `setDividers { nodes: [Hclk, Pclk1, Pclk2] }` | Writes the dividers' codes |
| `selectInput { node: Sysclk }` | Writes the mux's choice and waits for `statusField` to read it back |
| `enableClockGate { peripheral: PWR }` | Turns on a peripheral's `clockGate` and waits until it reads back |
| `writeRegister { register: mask: value: meta: }`, `waitRegister { ... }` | A write or a wait the tree has no node for yet, such as the voltage scale |
| `whenFaster { clock: Hclk above: 180000000 steps: [...] }` | Steps only some speeds need, such as STM32F7 over-drive |

A step for a node that isn't used does nothing. A node is used when a path
reaches it from `coreClock`, or from a node that `setDividers` or
`selectInput` names. That path follows each mux's selected input. So a
board's crystal is started only when something runs from it.

This matters on NUCLEO-G0B1RE, whose HSE signal may not be wired: waiting
for it would hang.

`planClockStart` (`stridegen/include/stride/stridegen/clocktree.hpp`) turns
the sequence into operations:

- `Modify(address, clear, set)`: a read-modify-write. Writes to one register
  within a step merge into one.
- `Wait(address, mask, value)`: polls until the register reads that value.

`stride build` (`stridelang/src/stm32_board.cpp`) writes them into
`stride_board.h`, together with `STRIDE_CORE_CLOCK_HZ` and a comment listing
every node's frequency:

```c
#define STRIDE_CLOCK_STEPS \
  STRIDE_CLOCK_MODIFY(0x40022000UL, 0x00000307UL, 0x00000302UL) /* flash: 2 wait states for 64 MHz */ \
  STRIDE_CLOCK_WAIT(0x40022000UL, 0x00000007UL, 0x00000002UL) /* flash: wait until they apply */ \
  ...
  STRIDE_CLOCK_WAIT(0x40021008UL, 0x00000038UL, 0x00000010UL) /* Sysclk: wait until it runs from PllR */
```

The STM32 runtime's `clock_init()` is that list and nothing else, so the
runtime knows no clock controller. The `clockController`, `flashInterface`
and `power` peripherals stay in the device as a description of the blocks.

The operations match what the hand-written `clock_init()` did before,
write for write (`ClockTree.Stm32SequencesMatchTheOldRuntime`). They have
not been run on hardware since this change.

## What the build checks

On the tree itself, whatever the settings:

- every code a field can be given fits its width;
- `encode` lists match their `values`, or a mux's `inputs`;
- no two fields that are written share a bit;
- every input names a node;
- every peripheral's `clock` names a node.

On the settings:

- each one is within its node's limits;
- every node's frequency is within its `min` and `max`, including the PLL's
  input and VCO ranges;
- each mux selects one of its inputs;
- each setting names a node and uses keys its kind takes;
- the tree has no loop;
- the core clock has a clock, is a whole number of Hz, and equals `clock`.

On the sequence:

- every node a step names exists and has the right kind and register data;
- the wait states cover the clock: "Hclk runs at 200 MHz, faster than
  setWaitStates allows (up to 168 MHz)".

The schema check (`checkHardware`) catches unknown keys, including inside
`clockField`.

Frequencies are exact fractions inside the evaluator: 400 MHz / 7 is a real
clock. A node may have no clock because it is off, a mux selects nothing, or
the board fits no crystal. That is an error only for something that needs
the node, and the error says why: "the core clock Hclk has no clock: Hse has
no frequency ...".

## Trees so far

- **STM32F4, F7 and G0:** complete, with registers and sequences.
  - The F7 sequence switches to over-drive above 180 MHz.
  - The G0 tree has HSISYS, LSI and LSE, and PLL outputs P and Q that are
    off. LSI and LSE have no registers yet.
- **RP2040 and RP2350:** described only: XOSC, PLL_SYS and PLL_USB with
  their two post dividers in a row, clk_ref, clk_sys and clk_peri.
- **ATmega328P and ATmega2560:** described only: the RC oscillators, the
  crystal, the CKSEL mux (fuses) and the CLKPR divider.

## Peripherals and other consumers

A peripheral names the node that clocks it: `uart USART2 @ 0x40004400 {
clock: Pclk1 ... }`. The console's baud rate comes from that node's
frequency, and a name that isn't in the tree is an error.

Still to come:

- **Each kind's needs**, checked like limits:
  - a uart: clock ≥ 16 × baud, with the baud error under a limit;
  - USB: 48 MHz ± 0.25%;
  - an ADC: a maximum clock;
  - I2S: a master clock that is a multiple of the sample rate.
- **Kernel clocks:** a peripheral with its own clock mux (G0 USART1SEL, the
  H7 kernel clocks) names that mux.
- **Timer clocks:** a `multiplier` node for the STM32 rule that APB timers
  run at twice the bus clock when its divider isn't 1.
- **Constants:** programs see each node's frequency as a compile-time
  constant, so the timer helpers in `Timer.stride` and baud-rate checks take
  the right clock instead of the core clock.

## What other designs need

The node kinds were chosen so that these designs need data, not new C++.

| Design | What it needs | How the tree takes it |
|---|---|---|
| AVR | Source chosen by fuses (CKSEL, CKDIV8). CLKPR needs a timed write (CLKPCE, then the value within 4 cycles). | A field that a fuse writes. A timed-write step. |
| STM32F4/F7 | AHB codes that aren't linear (no ÷32). APB timer clocks run at twice the APB clock when its divider isn't 1. | `values` with `encode` (done). A `multiplier` node whose factor depends on a condition. |
| STM32H7 | Fractional PLL N. An enable on each output. Limits that depend on the voltage scale. Kernel-clock muxes in peripherals. | Fractional factors, limits per power level, peripherals that refer to a mux |
| RP2040/RP2350 | Two post dividers in a row. Glitchless plus aux muxes. int.frac dividers. | Two dividers (done). The order the muxes switch in, as steps. Fractional factors. |
| SAMD21/51 | GCLK generators: any source to any generator, any peripheral to any generator. DFLL48M locks to a reference clock. Writes wait for a sync-busy bit. | Muxes in front of each consumer, a PLL that has a reference clock, `waitRegister` |
| i.MX RT | PFDs that give f × 18 / N. Clock roots made of a mux and a divider. | A factor that is a numerator over the register value |
| nRF52 | Fixed HFCLK; only the source changes | A mux and fixed nodes |
| ESP32 | Set through ROM or IDF calls, with presets | A node that a driver call sets |
| Hosted | Nothing to program | No tree; `clock` is a fact or absent |

## Still to design

- **Power levels.** The voltage scale and over-drive are raw register steps
  today (`writeRegister`, `whenFaster`). They should become a `regulator`
  with levels, each with its own node limits and register codes, so the
  build picks the lowest level that runs the clocks.
- **Wait states by supply voltage.** `upTo` is the table for one voltage
  range; the board's supply should pick the table.
- **Requests and the solver.** A project names frequencies and the compiler
  finds the settings:

  ```stride
  clockRequests: [
      clockRequest { node: Hclk  frequency: max },
      clockRequest { node: PllQ  frequency: 48000000  tolerance: 0.0025 }
  ]
  ```

  The solver searches the PLL factors (about 10^5 to 10^6 combinations per
  PLL, trivial at compile time). It scores the candidates by how far each
  request misses, then by lower VCO jitter (higher VCO input), then by lower
  power. Then `clock` stops being written by hand: it becomes the core
  node's frequency.
- **Backends.** The same operation list for each:

  | Backend | Emits |
  |---|---|
  | C runtime (STM32, done) | `STRIDE_CLOCK_STEPS` in `stride_board.h`, run by `clock_init()` |
  | LLVM / JIT (`Codegen::Llvm`) | The operations as volatile stores and polling loops, like the GPIO setup's `llvm::gpio modify` plus a wait. They must run before the console and the tick start, so not in `RootDomain_load`, which runs after them. |
  | C++ generator (`Codegen::Cpp`) | `stride_clock_init()` and `constexpr` frequencies |
  | Hosted targets | Nothing to program |

- **Low-power modes:** alternative settings per power state, switched at run
  time. Out of scope until domains can change rate.

## History

Step 1 (November 2026) gave STM32 devices `clocks` and `clockLimits` records
(`pllM`, `apb1Divider`, `flashLatency: { stepHz: }`). C++ code that knew the
`stm32.rcc.f4` and `stm32.rcc.g0` designs interpreted them, and the runtime
had one `clock_init()` per design. The clock tree replaced all three. The
tree's frequencies were first checked to equal the records' for every STM32
board, and its register writes to equal the old `clock_init()`'s.

## Steps

1. **(done)** STM32 `clocks` and `clockLimits` records, validation, the
   `stride_board.h` header, and runtime `clock_init()`.
2. **(done)** Typed clock-tree schema (`ClockTree.stride`), the evaluator, and
   trees for STM32F4/F7/G0, RP2040/RP2350 and ATmega328P/2560.
3. **(done for STM32)** Register fields, `clockSequence`, the operation list,
   and the runtime that runs it. Peripherals' `bus` became a `clock` node
   reference. Still to do: the LLVM backend emits the operations.
4. Peripherals' needs per kind, kernel-clock muxes, timer clocks, and
   frequencies as program constants.
5. Power levels and wait-state tables by voltage.
6. The solver and `clockRequest`.
7. Other designs: program the RP2040/RP2350 and AVR clocks from their trees,
   then nRF, i.MX RT and ESP32. Multi-core chips get a clock per core
   (`hardware_model.md`, "Scaling").
8. Low-power modes.
