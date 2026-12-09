# ClockTour

Runs an STM32F746G-DISCO from its 25 MHz crystal at 216 MHz, or at 144 MHz
in its lowest power level, with the clocks chosen in the project's hardware
file. The program blinks the LED and prints, once a second, the clocks it
runs on.

It shows what the clock tree does for a project (`doc/clocking.md`):

- **Settings, not register writes.** The rig names nodes of the device's
  clock tree and their choices: the PLL's source, its factors, the bus
  dividers. `stride build` checks each against the device's limits and
  stops with the node and the limit when one is broken.
- **What follows from the clocks is worked out.** These come from the
  frequencies, not from the rig:
  - the regulator's power level, with over-drive at 216 MHz;
  - the flash wait states, 7 at 216 MHz and 4 at 144;
  - the order the start-up runs in.
- **The start-up is compiled into the program.** `stride build` emits
  `__stride_clocks_start()` from the device's `clockSequence`, and the
  runtime calls it first thing in `main()`.
- **The program reads the clocks as constants.** `PlatformClocks::<Node>`
  gives each node's frequency in Hz, from the same settings. The program
  prints them and derives a timer reload from the clock TIM2 counts.

| File | What it is |
|---|---|
| `ClockTour.stride` | The program. It names no register, PLL factor or frequency. |
| `ClockRig.stride` | 216 MHz from the crystal: PLL / 25 × 432, over-drive, APB1 54 MHz, APB2 108 MHz, 48 MHz on PllQ. The comments draw the tree and list the errors a wrong setting gives. |
| `ClockRigQuiet.stride` | 144 MHz from the crystal: PLL / 25 × 288, Scale3 without over-drive, APB1 36 MHz, APB2 72 MHz, 48 MHz on PllQ. |

## The two rigs

| | `ClockRig` | `ClockRigQuiet` |
|---|---|---|
| Core (Hclk) | 216 MHz | 144 MHz |
| VCO | 432 MHz | 288 MHz |
| APB1 / its timers | 54 / 108 MHz | 36 / 72 MHz |
| APB2 / its timers | 108 / 216 MHz | 72 / 144 MHz |
| PllQ | 48 MHz | 48 MHz |
| Power level | OverDrive (Scale1 + over-drive) | Scale3 |
| Flash wait states | 7 | 4 |
| Start-up operations | 19 | 15 |

The rigs give only the settings in the first five rows. `stride build`
works out the rest.

## Build and run

```
stride build ClockTour.stride       # .bin / .hex / .elf
stride build -v ClockTour.stride    # also prints "Clocks: Hclk 216000000 Hz" and "Clock start-up: 19 operations"
stride flash ClockTour.stride       # via the board's ST-LINK (OpenOCD)
```

The output is on the ST-LINK's USB serial port at 115200 baud:

```
core 216000000 Hz, 48 MHz domain 48000000 Hz
APB1 54000000 Hz, APB2 108000000 Hz
TIM2 counts 108000000 Hz: reload 107999 for 1 kHz
```

To run at 144 MHz, change the two lines of `ClockTour.stride` that name the
rig:

```
use STM32F7 version 1.0 on ClockRigQuiet
import ClockRigQuiet as ClockRig
```

## Try

- Break a limit in `ClockRig.stride`, for example `clockSetting Pclk1 {
  divide: 2 }`. The build stops with "Pclk1 is 108 MHz, above its max of
  54 MHz".
- Pin a power level: `clockSetting Vos { level: Scale2 }` at 216 MHz is an
  error naming Hclk's 168 MHz limit at Scale2. In `ClockRigQuiet`,
  `clockSetting Vos { level: Scale1 }` builds and writes the higher
  voltage scale.
- Run from the internal oscillator: drop the `PllSource` and `MainPll`
  settings, and the device's defaults (HSI / 16 × 432) give 216 MHz again.
  The start-up drops to 17 operations, because nothing runs from the
  crystal, so it isn't started.

## Not yet checked

- Neither rig has been run on hardware. The board was checked on 2026-12-02
  with the clocks as shipped, from the internal oscillator. Clocks from
  the crystal have not been checked on any STM32 board.
- No STM32F7 peripheral states a need for 48 MHz, so PllQ isn't checked
  against USB's tolerance yet. Set it to 54 MHz and the build still passes.
