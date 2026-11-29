# Hardware

Boards, devices (chips and chip families) and cores, grouped by family:

| Folder | Holds |
|---|---|
| `avr/` | Arduino Uno and Mega 2560, ATmega328P and ATmega2560, the AVR5 and AVR6 cores |
| `rp2/` | Raspberry Pi Pico and Pico 2, RP2040 and RP2350 |
| `stm32f4/` | STM32F4DISCOVERY, STM32F4xx and STM32F407VG |
| `stm32f7/` | STM32F746G-DISCO, NUCLEO-F767ZI, SaturnM7, STM32F7xx and its chips |
| `stm32g0/` | NUCLEO-G0B1RE (with and without its ST-LINK), STM32G0xx and STM32G0B1RE |
| `cortex-m/` | The Arm Cortex-M0+, M33, M4 and M7 cores |

Each family has `boards/`, `devices/` and `cores/` as it needs them. Each
layer names the one below it with `overlays:`: a board overlays a chip or
another board, a chip its family, a family its core.

## Cores

A `core` declares what every chip built on one processor architecture has in
common: its LLVM triple, pointer width, default types, FPU, cache line,
codegen and frameworks. A device names its core with `overlays:`.

## Platforms

No file here names a platform. A platform's `platforms/<P>/Platform.stride`
lists the chips it runs in `supportedDevices`, and a board runs on the
platforms that list one of its layers. `use AVR version 1.0 on <Board>` is an
error when AVR doesn't list the board's chip.

## Lookup

Stride looks for `<Name>.stride` in the program's folder first, then in every
family's `boards/`, `devices/` and `cores/`. A name declared in two families
is an error that names both files. Roots laid out the old way, with
`platforms/<P>/boards`, `devices` and `cores` and shared cores in `cores/`,
are still searched after `hardware/`.

How to add a device or board: `AGENTS.md`.
