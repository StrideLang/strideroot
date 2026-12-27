# Clocking in Stride

Status: every platform takes its core clock from the clock tree
(`F_CPU`, `PlatformClockFrequency`, SysTick), and a layer that also states
`clock` must agree with it.

- **STM32F4, F7 and G0:** the clock tree, its registers and the order the
  clocks start in are all data. `stride build` checks them, and the STM32
  runtime runs the register writes it generates.
- **RP2040 and RP2350:** pico-sdk starts the clocks from the tree's
  settings, passed to it as compile definitions.
- **AVR:** the fuses choose the source and the board's crystal gives it.
  The start-up writes the CLKPR prescaler with a timed write, and `stride
  flash` checks the CKSEL fuses where the programmer can read them.

On every platform, the limits that depend on the board's supply voltage
(speed grades, wait-state tables) are checked against the voltage the
board gives.

The rest (board facts beyond the supply, peripherals' needs, power levels,
the compiler emitting the start-up, the solver) is planned stage by stage
in `clocking-plan.md`.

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
| `multiplier` | A fixed factor the hardware applies, maybe on a condition (STM32 APB timer clocks) | `input`, `factor`, `when: { node: Pclk1 notEqual: 1 }` | `enable` |
| `crystalInput` | Pins for a crystal or a clock signal | `min`, `max`, `bypassBit`; the board gives `frequency`, `bypass`, `fitted` and `accuracy` | `enable` |
| `externalClock` | A pin a board drives with a clock that feeds the tree directly (I2S_CKIN, a codec's MCLK) | `min`, `max`, `pin`; the board gives `frequency`, `fitted` and `accuracy` | `enable` |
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
  - A board says whether it is there with `fitted`. `off` means nothing is
    on the pins, so the node has no clock and anything run from it is an
    error. A string is the condition for it to be connected, and a build
    whose clocks come through it warns with that text. NUCLEO-G0B1RE gets
    the ST-LINK's MCO on PF0 only after changing solder bridges:
    `fitted: "SB17 is closed and SB25 and SB27 are open (UM2324 6.7.2)"`.
  - **Accuracy:** a source can give its `accuracy` in ppm: the device for
    its RC oscillators (STM32F4 HSI: 80000, from -8% to +4.5% over
    temperature), and the board for its crystal. Every node takes the
    accuracy of the source it runs from, through PLLs, dividers and the input
    each mux selects (`ClockNode::accuracyPpm`).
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
| `setPowerLevel { node: Vos }` | Writes the chosen power level's `value` to the regulator's `selectField`, then takes the level's `steps` (see Power levels) |
| `finishPowerLevel { node: Vos }` | Takes the chosen level's `finish` steps, such as STM32F7 over-drive once the PLL runs |
| `writeRegister { register: mask: value: meta: }`, `waitRegister { ... }` | A write or a wait the tree has no node or step for |
| `timedWrite { nodes: [Clkpr] unlock: 0x80 within: 4 }` | A protected register: writes `unlock`, then the nodes' codes (plus a fixed `value:`), both whole-register writes, the second within `within` cycles. `register:` may be left out when the nodes' fields give it. |
| `delay { cycles: 250 }`, `delay { us: 1000 }` | Waits at least that long, for an oscillator that has a start-up time instead of a ready bit. Microseconds are counted at the fastest the core may run (its `max`, else its frequency). |
| `callDriver { function: "board_clocks_start" nodes: [Pll] }` | Calls a C function the framework's runtime provides, for what steps can't describe. The order checks count the nodes it lists as started and set by it; what it does is not checked. |
| `whenFaster { clock: Hclk above: 180000000 steps: [...] }` | Steps only some speeds need. No device uses it since power levels came. |
| `sdkDefine { name: "SYS_CLK_HZ" node: ClkSys }`, `sdkDefine { name: "PLL_SYS_POSTDIV1" node: PllSysPostDiv1 factor: "divide" }`, `sdkDefine { name: "SYS_CLK_VREG_VOLTAGE_MIN" node: Vreg factor: "value" }`, `sdkDefine { name: "SYS_CLK_VREG_VOLTAGE_AUTO_ADJUST" value: 1 }` | For a framework whose SDK starts the clocks: a compile definition that carries a node's frequency, one of its settings, a regulator's level, or a fixed value to the SDK. It writes no register. |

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

`stride build` compiles them into the program
(`stridelang/src/board_builder.cpp`, `stridejit/src/clockstart.cpp`). It
emits a function, `void __stride_clocks_start(void)`, into the program's
object:

- for each `Modify`, a volatile load, an `and`, an `or` and a volatile
  store;
- for each `Wait`, a loop that polls with a volatile load.

The register width is the core's `registerBits`: 32 on Cortex-M, 8 on AVR.
An operation wider than that is an error, and so is an address outside the
pointer width.

Each embedded runtime declares the function weak and calls it first thing in
`main()`:

```c
void __stride_clocks_start(void) __attribute__((weak));

int main(void) {
  if (__stride_clocks_start) {
    __stride_clocks_start();
  }
  ...
```

So a device whose sequence writes no register (RP2) still links. No
runtime knows a clock controller. The `clockController`, `flashInterface`
and `power` peripherals stay in the device as a description of the blocks.
`stride_board.h` keeps only `STRIDE_CORE_CLOCK_HZ` and a comment listing
every node's frequency. `stride build -v` prints how many operations the
start-up has.

For STM32F4DISCOVERY the function is the 13 operations in order.
`ClockStart.Stm32F4DiscoveryRunsItsSequenceInOrder` reads them back from
the IR. They match what the hand-written `clock_init()` did before, write
for write (`ClockTree.Stm32SequencesMatchTheOldRuntime`). They have not
been run on hardware since this change.

### When an SDK starts the clocks

pico-sdk starts the RP2 clocks before `main()`, from definitions such as
`SYS_CLK_HZ` and `PLL_SYS_POSTDIV1`. The RP2040 and RP2350 sequences are
`sdkDefine` steps that map tree nodes to those definitions.

`stride build` passes them to the SDK as `STRIDE_CLOCK_DEFINITIONS`, which
the Pico runtime's CMakeLists adds to the firmware target. So a project's
`clockSettings` change what the SDK sets up: a PllSys multiplier of 133
gives a 1596 MHz VCO and a 133 MHz clk_sys.

The SDK's names live in the device file, not in C++, so another SDK-started
design (ESP-IDF, nRF Connect) needs only its own `sdkDefine` steps. A
register write in such a sequence runs at the start of `main()`, after the
SDK has started the clocks.

The SDK runs clk_sys from PLL_SYS undivided, so the RP2 trees allow ClkSys
only `divide: 1`.

## The core clock

`coreClock(hw)` (`clocktree.hpp`) is the one place every pass and backend
gets the core clock:

- **PlatformClockFrequency:** `PlatformInitializer` declares it from this.
- **F_CPU on AVR, and the general firmware build:** `board_builder.cpp`.
- **STRIDE_CORE_CLOCK_HZ on STM32:** `stm32_board.cpp`.

When the hardware has a clock tree, the core clock is its `coreClock`
node's frequency, and `clock` is left out. A layer that states `clock`
anyway must agree: "clock is 100 MHz but its clockTree makes Hclk 168 MHz;
set clock: 168000000, or leave clock out". Hardware without a tree still
gives `clock`.

A device whose core runs from a crystal has no core clock until a board
gives the crystal. The ATmega328P is one: its 16 MHz is the Uno's crystal,
not the chip's. Firmware for the bare chip is an error that says a board
gives the crystal; a program with no board compiles for the host and needs
no core clock. A board with another crystal, such as an 8 MHz Pro Mini,
needs only `crystalInput Xtal { frequency: 8000000 }`, and `F_CPU`
follows.

## Supplies

What a chip may run at often depends on its supply: the ATmega328P's speed
grades, or the rows of an STM32's flash wait-state table. A board says what
it feeds the chip, as rails named in mV:

```stride
# device: its nominal supply, and the range the chip runs from
supplies: { vdd: 5000 }
supplyLimits: { vdd: { min: 1800 max: 5500 } }

# board: what it really gives (merged key by key)
supplies: { vdd: 3300 }
```

Any node can depend on a rail through `ratings`: a list of `clockRating {
supply: from: to: min: max: }`. The first rating whose range holds the
board's voltage applies, as well as the node's own `min` and `max`:

```stride
divider Clkpr {
    ...
    max: 20000000
    ratings: [
        clockRating { from: 1800 to: 2699 max: 4000000 },
        clockRating { from: 2700 to: 4499 max: 10000000 },
        clockRating { from: 4500 to: 5500 max: 20000000 }
    ]
}
```

A `setWaitStates` step can likewise give one `waitStateTable { from: to:
upTo: [...] }` per supply range instead of a single `upTo`.

The rules:

- **Rails are named.** `supply:` defaults to `"vdd"`, and a chip may depend
  on any rail (`vddcore`, `vbat`). Nothing in the compiler knows a rail's
  name.
- **A supply outside `supplyLimits` is an error:** "vdd is 1.5 V, outside
  the 1.8 V to 5.5 V the chip runs from (supplyLimits)".
- **A voltage no rating or table covers is an error,** not a guess: "Clkpr
  has nothing for vdd 1.6 V (it covers 1.8 V to 5.5 V)". A device whose
  datasheet rows are only partly entered (the F7 has only its 2.7 to 3.6 V
  row) thus refuses boards outside what is described.
- **Violations name the voltage:** "ProMini16: Clkpr is 16 MHz, above its
  max of 10 MHz at vdd 3.3 V".
- **A rating or table on a rail the hardware doesn't give is an error,**
  asking for `supplies: { <rail>: <mV> }`.

Data so far:

- **ATmega328P:** 1.8 to 5.5 V, at 4 / 10 / 20 MHz.
- **ATmega2560:** 2.7 to 5.5 V, at 8 / 16 MHz.
- **STM32F4:** RM0090's four wait-state rows. STM32F4DISCOVERY runs the
  chip at 3.0 V.
- **STM32F7:** the 2.7 to 3.6 V row only.
- **STM32G0:** a supply range only; in range 1 its wait states don't depend
  on VDD.

The AVR speed grades are steps on the safe side of the datasheet's straight
line between its points.

## Power levels

Many chips run their core from a regulator whose output can be lowered to
save power: STM32 voltage scaling, the F7's over-drive, the RP2040's VREG.
A lower level allows slower clocks. A `regulator` node in the tree lists
the levels, lowest first, and the clocks they limit say so with
`clockRating { level: }`:

```stride
divider Hclk {
    ...
    max: 216000000
    ratings: [
        clockRating { level: Scale3 max: 144000000 },
        clockRating { level: Scale2 max: 168000000 },
        clockRating { level: Scale1 max: 180000000 },
        clockRating { level: OverDrive from: 2100 max: 216000000 }
    ]
},
regulator Vos {
    selectField: clockField { register: 0x40007000 shift: 14 width: 2 }
    levels: [
        powerLevel Scale3 { value: 1 },
        powerLevel Scale2 { value: 2 },
        powerLevel Scale1 { value: 3 },
        powerLevel OverDrive { value: 3 finish: [ ...ODEN, ODRDY, ODSWEN, ODSWRDY... ] }
    ]
}
```

The rules:

- **The build picks the lowest level whose ratings hold for every node
  with a clock.**
  - A level a node gives no rating for doesn't limit it.
  - A level rating with `from:` or `to:` exists only on those voltages:
    over-drive needs VDD of 2.1 V or more.
  - Every node with a clock counts, used or not. To let a G0 running from
    HSI16 use range 2, turn the PLL off (`clockSetting MainPll { enable:
    off }`).
- **A project can name the level** with `clockSetting Vos { level: Scale1
  }`. It is checked like any other: "clockSetting Vos { level: Scale1 }
  can't run these clocks (Scale1: Hclk is 216 MHz, above its max of 180 MHz
  at Scale1)".
- **When no level runs the clocks, the error names the node that rules out
  each one:** "no power level of Vos runs these clocks (Scale3: Hclk is 216
  MHz, above its max of 144 MHz at Scale3; ...; OverDrive: Hclk at
  OverDrive has nothing for vdd 1.9 V (it covers 2.1 V and up))".
- **Wait-state tables can be per level:** `waitStateTable { level: Range2
  upTo: [8000000, 16000000] }` applies only at range 2.
- **Entering a level:**
  - `setPowerLevel` writes the level's `value` and takes its `steps` (the
    G0 waits for VOSF in range 1).
  - `finishPowerLevel` takes its `finish` steps, for what the level needs
    later in the sequence. The F7's over-drive comes after the PLL is on
    and before the switch to it (RM0385 4.1.4).
- **An SDK can set the level instead.** The RP2 regulators have no
  `selectField`. Their level's `value` reaches pico-sdk as
  `SYS_CLK_VREG_VOLTAGE_MIN`, which raises VREG while it starts the clocks.
  So a 200 MHz RP2040 gets 1.15 V.
- **Names are reserved:** a level's register value is `value:`, because
  `code:` is the parser's property for a module's code.

Data so far:

| Device | Levels | Source |
|---|---|---|
| STM32F405/F407 (the F4 family file) | Scale2 (HCLK 144 MHz), Scale1 (168) | RM0090 3.5.1, PWR_CR VOS |
| STM32F7 | Scale3 (144), Scale2 (168), Scale1 (180), OverDrive (216, from 2.1 V) | RM0385 3.3.2, 4.1.4 |
| STM32G0 | Range2 (SYSCLK 16, HSE 16, VCO 128, P 40, Q 32, R 16), Range1 (64; P 122, Q 128) | RM0444 4.1.4, table 36; wait states table 13 |
| RP2040 | V110 (clk_sys and clk_peri 133 MHz), V115 (200) | RP2040 datasheet 2.15.3, 2.10.6 |
| RP2350 | V110 (150) | RP2350 datasheet |

Not described: the F42x/F43x/F446 levels (two VOS bits and over-drive), the
F7's scale 2 with over-drive, and the F7's APB limits for each scale.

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

On the board:

- its supplies are within the chip's `supplyLimits`, and each node is within
  its rating for that voltage (see Supplies);
- its crystal is within the device's `min` and `max` for that input;
- a crystal that is `fitted: off` gives no clock. When the core clock runs
  through a crystal fitted on a condition, the build warns with that
  condition: "stride: warning: CrystalOnG0: Hse is used, and this board has
  it only when SB17 is closed ...".

On each peripheral a build uses (the console, an I2C port), through
`peripheralClock()`:

- its `clock` names a node that has a clock;
- that clock meets the peripheral's `clockNeeds`;
- a crystal fitted on a condition on its path is a warning, as for the core.

On the sequence as a whole, which is what makes it safe to run on any
chip:

- **Every used node that needs starting is started.** A source or PLL with
  an `enableBit` needs a `startClock` or `configurePll`, and an output with
  one needs to be in a `configurePll`'s `with`. Otherwise: "Xt is used but
  no step starts it: add startClock { node: Xt } to clockSequence".
- **Every used setting with a register is written,** by `selectInput`,
  `setDividers` or `configurePll`.
- **Nothing runs from a clock before the steps that set it up:**
  - a `selectInput` comes after every step that starts or sets a node on
    its new path;
  - a `configurePll` comes after the steps that start its input. For
    example: "selectInput Sysclk runs from Pll before configurePll Pll sets
    it up; move it after".
- **Preparation comes first.** A `setWaitStates` or `whenFaster` for a
  clock comes before every step that changes a node on that clock's path:
  "setWaitStates Sysclk comes after selectInput Sysclk, which changes
  Sysclk; prepare for a clock before it goes up".
- **Every regulator's level is entered,** by `setPowerLevel` or by an
  `sdkDefine` that names it. A level with `finish` steps needs a
  `finishPowerLevel` after its `setPowerLevel`.
- **The level comes before the clocks it limits change.** `setPowerLevel`
  and `finishPowerLevel` come before:
  - any `setDividers` or `selectInput` on the path of a node with a level
    rating;
  - any step that starts such a node.

  For example: "setPowerLevel Core comes after selectInput Sysclk, which
  changes Sysclk; enter the power level before the clocks it limits
  change".

And step by step:

- every node a step names exists and has the right kind and register data;
- the wait states cover the clock: "Hclk runs at 200 MHz, faster than
  setWaitStates allows (up to 168 MHz)".

These rules know nothing about a chip: `ClockTree.SequenceOrderIsChecked`
tests them on a made-up device.

The schema check (`checkHardware`) catches unknown keys, including inside
`clockField`.

Frequencies are exact fractions inside the evaluator: 400 MHz / 7 is a real
clock. A node may have no clock because it is off, a mux selects nothing, or
the board fits no crystal. That is an error only for something that needs
the node, and the error says why: "the core clock Hclk has no clock: Hse has
no frequency ...".

## Checking registers against the vendor's

Register fields are typed by hand from reference manuals, and a wrong shift
or width only shows on hardware. `stride check-registers` compares them
with the vendor's register description instead:

```text
stride check-registers                  # every device that names one
stride check-registers STM32F4Discovery # a board checks its device
stride check-registers --list ATmega328P
stride check-registers --file my.svd MyChip
```

- **What it compares:** every record with a `register:` in the device's
  `clockTree` and `clockSequence` (factor, select, status, enable, ready
  and bypass fields, regulator selects, wait-state fields, register writes
  and waits), every peripheral's and GPIO port's `clockGate`, and each
  `fuseField`.
- **The vendor's file:** a device names it, pinned:

  ```stride
  registerDescription: vendorFile {
      file: "STM32F407.svd"
      url: "https://raw.githubusercontent.com/cmsis-svd/cmsis-svd-data/<commit>/data/STMicro/STM32F407.svd"
      sha256: "e2af..."
      license: "STMicroelectronics SVD license (...)"
  }
  ```

  The command downloads it with curl into `<STRIDEROOT>/local/vendor/`
  (not committed) and refuses one whose sha256 differs. It reads
  CMSIS-SVD (peripherals, `derivedFrom`, clusters, `dim`, every way of
  giving a field's bits) and Microchip ATDF (AVR: module instances placed in
  address spaces).
- **The rule:** a field must cover whole vendor fields of one name. Old ST
  files split a factor into one field per bit (`PLLM0` to `PLLM5`), and
  those count as one. A field is wrong when it reaches bits that no vendor
  field has, cuts a vendor field, spans two, or sits at an address with no
  register:

  ```text
  Core's divide is bits 4..7 of CLK.CFGR, but bit 7 of it is in no field of
  the vendor's description (it overlaps DIV0, bit 4)
  ```

- **Fuses** are found by name, since the data names a fuse byte the way the
  programmer does (`lfuse`). A field may be part of a vendor field whose
  name contains it: Microchip's `SUT_CKSEL` (bits 0..5) holds `CKSEL` (bits
  0..3).
- **Errata:** where the vendor's file is wrong, the device says so, with
  the manual's section. A field inside an erratum that disagrees with the
  file is accepted; an erratum that no field needs is reported, so it goes
  once the vendor fixes the file.

  ```stride
  errata: [
      vendorErratum { register: 0x40007000 mask: 0x4000 why: "RM0090 5.4.1, PWR_CR for the F405/F407: bit 14 is VOS. The SVD leaves it out." }
  ]
  ```

  A chip that overlays a family gets the family's errata too, so each is
  given once, in the family. Repeated in the chip, the second copy would be
  reported as not needed.

- **`--list`** prints each field with the vendor's name for it ("Hse's
  enableBit, bit 16 of 0x40023800: RCC.CR.HSEON"), which is how to see that
  an enable bit is not a ready bit: both are one bit wide, so only the names
  tell them apart.

The files the stock devices name:

| Device | File | From | License |
|---|---|---|---|
| STM32F407VG | STM32F407.svd | cmsis-svd-data | ST's SVD license |
| STM32F746NG, F767ZI, F769BI | STM32F7x6, F7x7, F7x9.svd | cmsis-svd-data | ST's SVD license |
| STM32G0B1RE | STM32G0B1.svd | cmsis-svd-data | ST's SVD license |
| RP2040, RP2350 | RP2040.svd, RP2350.svd | pico-sdk 2.3.1 | BSD-3-Clause |
| ATmega328P, ATmega2560 | atmega328p.atdf, atmega2560.atdf | avr-device (Microchip's packs) | Apache-2.0 |

What the first run found (December 2026):

- **STM32F4 FLASH_ACR:** LATENCY is bits 2:0 on the F405/F407, and the
  tree wrote bits 3:0. Fixed in the data. The table only goes to 7 wait
  states, so no code had used bit 3.
- **STM32F407 SVD:** PWR_CR has no VOS field; RM0090 puts it at bit 14.
  An erratum.
- **STM32G0B1 SVD:** RCC_PLLCFGR's PLLN is bits 15:8; RM0444 makes it bits
  14:8. An erratum.

The RP2 trees have no register fields yet (pico-sdk starts their clocks),
so their check has nothing to compare. `RegisterCheck.*` tests the rules on
a made-up chip, and `RegisterCheck.StockDevicesAgreeWithTheirVendorFiles`
checks every stock device whose file is in `local/vendor/`.

## Generated device files

Checking finds a wrong field; generating means it is never typed. A family
whose register fields are generated has a source,
`hardware/<family>/sources/<Name>.stride`, and `stride devicegen` writes
`hardware/<family>/devices/<Name>.stride` from it:

```text
stride devicegen                 # every source
stride devicegen hardware/stm32f7/sources/STM32F7xx.stride
stride devicegen --check         # write nothing; fail if a file differs
```

- **The source is the overrides file.** It is the device file as it should
  read, with each register field naming the vendor's field instead of its
  bits. Everything else (nodes, limits, ratings, wait-state tables,
  sequences, comments) is copied as it is.

  | In the source | In the generated file |
  |---|---|
  | `enableBit: { vendorBit: "RCC.CR.HSEON" }` | `enableBit: { register: 0x40023800 bit: 16 }` |
  | `clockField { min: 2 max: 63 vendorField: "RCC.PLLCFGR.PLLM" }` | `clockField { min: 2 max: 63 register: 0x40023804 shift: 0 width: 6 }` |
  | `writeRegister { vendorMask: "PWR.CR1.ODEN" value: 0x10000 }` | `writeRegister { register: 0x40007000 mask: 0x10000 value: 0x10000 }` |

- **Names** are `PERIPHERAL.REGISTER.FIELD` as the vendor's file has them,
  `--list` above prints them. A field the file splits into one per bit
  (`PLLM0` to `PLLM5`) is named once (`PLLM`). `vendorBit` needs a one-bit
  field; a field whose bits are not in a row is given by hand.
- **What the source gives wins.** A record that gives `register:`,
  `shift:`, `width:`, `bit:` or `mask:` itself keeps it, so a vendor's
  mistake is overridden where it is used, next to its `vendorErratum`:
  `clockField { vendorField: "RCC.PLLCFGR.PLLN" width: 7 }`.
- **The vendor's file** is the one the source's `registerDescription`
  names, downloaded as `check-registers` does. The generated file keeps
  it, so a chip without its own file is checked against the family's.
- **The generated file** starts with `# Generated by stride devicegen from
  sources/<Name>.stride and <file>. Do not edit`, and is committed, so a
  build needs neither the vendor's file nor the network.
- **Errors** name the device, the source line, the node and the field, and
  what the vendor's register has:

  ```text
  STM32F7xx (sources/STM32F7xx.stride line 41): Hse's enableBit names
  RCC.CR.HSEONX, but STM32F7x6.svd's RCC.CR has no field HSEONX (it has
  PLLI2SRDY, PLLI2SON, PLLRDY, PLLON, CSSON, HSEBYP, HSERDY, HSEON, HSICAL,
  HSITRIM, HSIRDY, HSION)
  ```

- **The schema** declares `vendorField` on `clockField` and `vendorMask` on
  `writeRegister` and `waitRegister`, so an editor accepts a source. The
  build never reads sources: `hardware/<family>/sources/` is not a folder
  hardware is looked up in.

Generated so far:

| File | Fields | From | Given by hand |
|---|---|---|---|
| `STM32F7xx` | 66 | STM32F7x6.svd | nothing |
| `STM32F4xx` | 53 | STM32F407.svd | PWR_CR VOS, which the SVD lacks |
| `STM32F407VG` | 3 | STM32F407.svd | nothing |
| `STM32G0xx` | 61 | STM32G0B1.svd | PLLN's `width: 7`; the SVD has 8 |

The other STM32 chip files have no register fields of their own, so they
stay hand-written.

`RegisterGen.*` tests the generator on a made-up chip, and
`RegisterGen.StockFilesAreWhatTheirSourcesGenerate` regenerates every stock
file whose vendor file is in `local/vendor/` and fails on any difference.

## Trees so far

- **STM32F4, F7 and G0:** complete, with registers and sequences.
  - Their regulators have power levels (see Power levels). The F7 enters
    over-drive only at its top level.
  - The G0 tree has HSISYS, LSI and LSE, and PLL outputs P and Q that are
    off. LSI and LSE have no registers yet.
- **RP2040 and RP2350:** XOSC, PLL_SYS and PLL_USB with their two post
  dividers in a row, clk_ref, clk_sys and clk_peri, and the core regulator.
  pico-sdk starts them from `sdkDefine` steps.
- **ATmega328P and ATmega2560:** the RC oscillators, the crystal, the CKSEL
  mux and the CLKPR divider. Their speed grades and crystal ranges come from
  the datasheets (42735 and 2549Q). The ATmega2560 runs only at 4.5 to 5.5
  V; the 8 MHz grade at 2.7 V is the 640/1280/1281's. The start-up writes
  CLKPR (see AVR clocks), and the frequency is `F_CPU`.

### AVR clocks

CLKPR (0x61) divides the system clock. It is protected: CLKPCE (0x80) is
written with every other bit 0, then the prescaler within 4 cycles. The
sequence is one step:

```stride
clockSequence: [
    timedWrite { nodes: [Clkpr] unlock: 0x80 within: 4 }
]
```

The emitter makes it two constant stores with nothing between them. On the
ATmega328P that is `sts 0x61, r24` then `sts 0x61, r1`, 2 cycles apart. The
start-up runs first in `main()`, before interrupts are enabled. So a
project's `clockSetting Clkpr { divide: 8 }` now takes effect, and `F_CPU`
is 2 MHz on an Uno. The CKDIV8 fuse, which only sets CLKPR's reset value,
doesn't matter.

The CKSEL fuses pick the source, and nothing at run time can change them.
The `SystemClock` mux describes them with a `fuseField`: the fuse byte
(`lfuse`), the field, and the codes for each input. A crystal code also
gives the range it is for:

```stride
mux SystemClock {
    inputs: [Rc8, Rc128k, Xtal]
    fuseField: fuseField {
        fuse: "lfuse" name: "CKSEL" shift: 0 width: 4
        choices: [
            fuseChoice { input: Rc8 codes: [2] meta: "calibrated internal RC oscillator" },
            fuseChoice { input: Xtal codes: [14, 15] min: 8000000 max: 16000000 bypass: off meta: "low-power crystal oscillator, 8 to 16 MHz" },
            ...
        ]
    }
}
```

`stride flash` reads each fuse a `fuseField` names before it writes the
program, and refuses when the code doesn't match the settings: another
input, a crystal outside the code's range, or a crystal where the code
takes a clock signal (`bypass`). Fuses are never written: a wrong clock
fuse can leave a chip that only a high-voltage programmer recovers. The
error says so, and names the setting that would match the chip:

```
stride: error: ArduinoUno: the chip's lfuse is 0xE2, so CKSEL is 0x2, which
runs SystemClock from Rc8 (calibrated internal RC oscillator), but the clock
settings run it from Xtal, and the program was built for that. stride flash
never writes fuses: program them with an ISP programmer, or set
clockSetting SystemClock { select: Rc8 }.
```

The check runs only when the avrdude flasher says it reads fuses
(`readsFuses: on`), as an ISP programmer does. A bootloader doesn't:
optiboot, on the Uno, answers every fuse read with 0, which would look like
an external clock. So the stock boards leave it off. A rig that flashes
with a programmer turns it on:

```stride
hardwareBoard MyUno {
    overlays: ArduinoUno
    flashers: [ avrdude Avrdude { programmer: "usbasp" readsFuses: on } ]
}
```

Then flash with `stride flash --port=usb`, the port usbasp takes. Add
`--no-board-check` when the board's own USB port isn't connected. This
path has not been run against a programmer yet.
`checkClockFuse` (`clocktree.hpp`) does the check;
`ClockTree.AvrFusesAreChecked` tests it.

## Peripherals and other consumers

A peripheral names the node that clocks it: `uart USART2 @ 0x40004400 {
clock: Pclk1 ... }`. The console's baud rate comes from that node's
frequency, and a name that isn't in the tree is an error.

A peripheral also says what it needs from that clock, as `clockNeed`
records:

```stride
i2c I2C1 @ 0x40005400 {
    ip: "stm32.i2c.v1" clock: Pclk1
    clockNeeds: [clockNeed { min: 2000000 max: 50000000 why: "RM0090 I2C_CR2.FREQ: 2 to 50 MHz" }]
}
usb Usb @ 0x3000 { clock: Pll clockNeeds: [clockNeed { frequency: 48000000 tolerance: 2500 why: "USB full speed" }] }
```

`min` and `max` are in Hz, and `tolerance` is in ppm around `frequency`.
The tolerance has to cover both how far the settings put the clock from
`frequency` and the source's accuracy, so USB from an RC oscillator is an
error. When the source's accuracy isn't given, the build warns that the
tolerance can't be checked.
`why` is quoted in the error. The needs are checked only for peripherals a
build uses, because a project may clock the bus too fast for an I2C block
it never uses. Backends ask `peripheralClock(hw, tree, "I2C1")` for the
node, its frequency, and any warnings. The STM32 console and I2C ports
already do. The F4's I2C blocks carry their 2 to 50 MHz need this way.

A need can scale with how the peripheral is used: `clockNeed { per: "baud"
atLeast: 16 }` says the clock is at least 16 times the baud rate. It is
checked where the build knows that value: `stride build` checks the
console's peripheral at the board's `console.baud`, on every platform. Every
uart in the library has its need: 16 on STM32 USARTs and RP2's PL011, 3 on
the G0's LPUART (RM0444), 8 on the AVR USART in double speed.

**Kernel clocks.** A peripheral whose own clock is not its bus clock names
it as `kernelClock`: the G0's USART1/2/3, LPUART1/2 and I2C1 name their
RCC_CCIPR muxes (`Usart2Clock`), and RP2's UARTs and SPIs name `ClkPeri`.
`clock` stays the bus that `clockGate` turns on. The G0 sequence writes the
kernel muxes in one `selectInput { nodes: [...] }`, so the register always
matches the settings, even when they keep the reset choice (PCLK).

**Timer clocks.** A `multiplier` node gives the STM32 rule that APB timers
run at twice the bus clock unless its prescaler is 1: `multiplier
Apb1Timers { input: Pclk1 factor: 2 when: { node: Pclk1 notEqual: 1 } }`
(RM0090, RM0385; `Timpclk` on the G0, RM0444). The timer peripherals (TIM1
to TIM14 on F4/F7, TIM1 to TIM17 on G0) name those nodes. TIMPRE is assumed
reset.

**Constants.** Every clock of the tree is a constant a program can read,
`PlatformClocks::<Node>`, in Hz (`PlatformClocks::Apb1Timers`), besides
`PlatformClockFrequency`, the core clock. The timer helpers in
`Timer.stride` take whichever the timer counts.

Still to come:

- **Needs on every kind, not just on instances:** the USB kind always needs
  48 MHz. Today each instance lists its needs. A kind's defaults belong in
  `Peripheral.stride`; reading them needs the hardware schema, which only
  the hardware resolver loads.
- **The baud error:** a uart's divider rounds the baud rate, and the error
  should stay under a limit (2% for most receivers). That depends on each
  ip's divider, so it is a per-ip need.
- **I2S:** a master clock that is a multiple of the sample rate.
- **Crystal accuracy on boards:** no board gives its crystal's ppm yet.
  The user manuals name the parts, but not their tolerance.
- **Kernel clocks:** a peripheral with its own clock mux (G0 USART1SEL, the
  H7 kernel clocks) names that mux.
- **Timer clocks:** a `multiplier` node for the STM32 rule that APB timers
  run at twice the bus clock when its divider isn't 1.
- **Constants:** programs see each node's frequency as a compile-time
  constant, so the timer helpers in `Timer.stride` and baud-rate checks take
  the right clock instead of the core clock.

## Clock requests

A project can name the frequencies it needs instead of the settings, and
the build finds the settings:

```stride
hardwareBoard UsbRig {
    overlays: STM32F4Discovery
    clockRequests: [
        clockRequest { node: Hclk frequency: ClockTree::FastestFrequency },
        clockRequest { node: PllQ frequency: 48000000 tolerance: 2500 }
    ]
}
```

- **What a request says:** a node and a frequency in Hz, or
  `ClockTree::FastestFrequency` for as fast as the node's limits, ratings
  and power levels allow. `tolerance` is
  in ppm and counts the source's `accuracy`, as a `clockNeed` does; without
  one, the settings must make the frequency exactly, and the accuracy isn't
  counted.
- **The console's needs are requests too:** its peripheral's `clockNeeds`,
  with the board's baud rate for `per: "baud"`.
- **What the build may change:** the `clockSettings` of the layer that
  gives `clockRequests`, and of every layer above it, stay as they are.
  Those of the layers below (the device's defaults, the board under a rig)
  are free: mux inputs, PLL and divider factors. A free regulator level is
  dropped, so the evaluator picks the lowest that runs the clocks.
- **Nodes nothing needs are turned off.** A node with an `enableBit` that
  no path reaches is set `enable: off`. The paths start at the core clock,
  the nodes the sequence writes, every peripheral's clock and the requested
  nodes. Turning these nodes off keeps an idle PLL's ratings from holding
  the power level up. A needed node that the defaults turn off is turned
  on.
- **The ranking.** The checks are applied in this order; the first one
  that differs decides:
  1. the requests missed;
  2. how far past their tolerances, in ppm;
  3. each `FastestFrequency` request's frequency, higher first;
  4. how far from the frequencies asked, in ppm;
  5. the lowest phase-detector input of the PLLs the requested clocks come
     through, higher first (less jitter; no PLL is best);
  6. the power level, lowest first;
  7. the fewest settings changed from those given.
- **What the build does with the result:** the chosen settings feed the
  same evaluation, start-up plan and emitted code as settings written by
  hand. `stride build -v` prints them as a `clockSettings` list. Pasted in
  place of the requests, they fix the clocks as chosen.
- **What it checks.** Only settings the evaluator accepts count. With a
  `clockSequence`, a candidate must also pass the sequence's order checks.
  When the requests are met, the console's needs must hold as well. When
  nothing meets the requests, the error names the closest candidate, what
  it misses and the settings the rig keeps:

  > UsbRig: no clock settings meet the clock requests. The closest: PllQ
  > is 48 MHz +/- 80000 ppm, but clockRequest PllQ asks for 48 MHz within
  > 2500 ppm, with clockSetting PllSource { select: Hsi }, ...

How it searches, in `stridegen/src/clocktree.cpp` (`Solver`):

- **Mux inputs:** the free muxes a requested clock can come through are
  tried in every combination, as given first. A mux that nothing needs in a
  combination is tried only as given.
- **Factors:** a depth-first search over the free factors, in the tree's
  order, each node's value as given first. Every unset node's frequency
  lies in an interval that its input, its factors' values, its limits and
  its ratings give. A branch stops when that interval is empty, or when the
  best score anything below it could reach (its lower bound) can't beat the
  best candidate so far. Once the best `max` frequency is known, it prunes
  every PLL multiplier that can't reach it. An exact request prunes the
  factors that can't make its frequency.
- **Candidates:** each candidate that improves on the best is evaluated in
  full. On STM32F4 with both requests above it takes about a second in a
  Debug build.
- **Limits:** the search stops after 20 million steps. It keeps the best so
  far and warns, or fails if it has found nothing. It tries at most 100000
  mux combinations.
- **Cache:** the result is cached by the tree's text, because a build
  evaluates the tree several times.

## What other designs need

The node kinds were chosen so that these designs need data, not new C++.

| Design | What it needs | How the tree takes it |
|---|---|---|
| AVR | Source chosen by fuses (CKSEL, CKDIV8). CLKPR needs a timed write (CLKPCE, then the value within 4 cycles). | A `fuseField` the flasher checks (done). A `timedWrite` step (done). |
| STM32F4/F7 | AHB codes that aren't linear (no ÷32). APB timer clocks run at twice the APB clock when its divider isn't 1. | `values` with `encode` (done). A `multiplier` node whose factor depends on a condition. |
| STM32H7 | Fractional PLL N. An enable on each output. Limits that depend on the voltage scale. Kernel-clock muxes in peripherals. | Fractional factors. Limits per power level (done). Peripherals that refer to a mux (`kernelClock`, done). |
| RP2040/RP2350 | Two post dividers in a row. Glitchless plus aux muxes. int.frac dividers. | Two dividers (done). The order the muxes switch in, as steps. Fractional factors. |
| SAMD21/51 | GCLK generators: any source to any generator, any peripheral to any generator. DFLL48M locks to a reference clock. Writes wait for a sync-busy bit. | Muxes in front of each consumer, a PLL that has a reference clock, `waitRegister` |
| i.MX RT | PFDs that give f × 18 / N. Clock roots made of a mux and a divider. | A factor that is a numerator over the register value |
| nRF52 | Fixed HFCLK; only the source changes | A mux and fixed nodes |
| ESP32 | Set through ROM or IDF calls, with presets | A `callDriver` step that sets the nodes it lists (done), or `sdkDefine` |
| Hosted | Nothing to program | No tree; `clock` is a fact or absent |

## Still to design

In brief; `clocking-plan.md` plans each stage in detail.

- **Backends.** The same operation list for each:

  | Backend | Emits |
  |---|---|
  | Board builds (done) | `__stride_clocks_start()` in the program object, called first by each runtime's `main()` |
  | C++ generator (`Codegen::Cpp`) | The same operations as a C function, and `constexpr` frequencies, once the generator builds for boards |
  | JIT and hosted targets | Nothing to program |

- **RP2 without the SDK's clock code.** Stride's own register sequence
  would need the glitchless and aux mux switching order as steps. It is
  worth doing only if a project needs settings the SDK can't make.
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
4. **(done)** The sequence's order checks, and the core clock from the
   tree on every platform. RP2 clocks reach pico-sdk as `sdkDefine` steps.
5. **(done)** Supplies: named rails, `supplyLimits`, `clockRating` and
   `waitStateTable`.
6. **(done)** Power levels: `regulator` nodes, ratings and wait-state tables
   per level, `setPowerLevel` and `finishPowerLevel`
   (`clocking-plan.md` stage 3).
7. **(done)** The compiler emits the start-up, `__stride_clocks_start()`,
   and no runtime has clock code (`clocking-plan.md` stage 4).
8. **(done)** `timedWrite`, `delay` and `callDriver` steps; the AVR CLKPR
   written at start-up; CKSEL fuses checked before flashing
   (`clocking-plan.md` stage 5).
9. **(done)** `clockRequests` and the solver that chooses the settings for
   them (`clocking-plan.md` stage 6).
10. **(done)** `stride check-registers`: the clocks' register fields
    compared with the vendor's SVD or ATDF, with `vendorErratum` for the
    vendor's mistakes. It corrected the STM32F4's FLASH_ACR LATENCY width
    (`clocking-plan.md` stage 8, its first part).
11. **(done)** `stride devicegen`: device files generated from a source
    that names the vendor's fields, starting with the STM32F7 family
    (`clocking-plan.md` stage 8).
12. **(done)** The STM32F4 and STM32G0 families generated the same way
    (`clocking-plan.md` stage 8).

The rest is planned in `clocking-plan.md`:

- hardware checks;
- board facts beyond the supply;
- more designs;
- generating devices;
- run-time changes.
