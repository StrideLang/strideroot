# StrideRoot

**StrideRoot** (`strideroot`) provides the core standard library, target system definitions, runtime frameworks, platform descriptions, and toolchain configurations for the [Stride](https://github.com/StrideLang/Stride) programming language.

---

## Repository Structure

| Directory | Description |
| :--- | :--- |
| **`library/`** | Standard library modules (`1.0/`), including core types, math, DSP, control, linear algebra, estimation, I/O, sensors, state machines, windowing, and testing utilities. |
| **`systems/`** | Target system definitions (`Desktop`, `DesktopAudio`, `DesktopFunctions`, `JIT`, `AVR`, `Pico`, `STM32F4`, `STM32F7`, `SaturnM7Cpp`, `Wiring`, `TestSystem`). |
| **`frameworks/`** | Runtime and build frameworks (`JIT`, `Cpp`, `RtAudio`, `DesktopTemplate`, `AVR`, `Pico`, `STM32` (all STM32 families), `Wiring`, `TestFramework`). |
| **`platforms/`** | Platform definitions (`AVR`, `JIT`, `Pico`, `STM32F4`, `STM32F7`, `ST`, `Test`, `generic`): each `Platform.stride` lists the chips the platform runs (`supportedDevices`) and its policies. |
| **`hardware/`** | Boards, devices and cores, one folder per family (`avr`, `rp2`, `stm32f4`, `stm32f7`, `cortex-m`), each with `boards/`, `devices/` and `cores/`. They name no platform. Read `hardware/AGENTS.md` before adding a device or board. |
| **`tools/`** | External toolchain and firmware definitions (`Arduino`, `ArmCrosscompiler`, `CMake`, `Cpp`, `Git`, `OpenOCD`, `STM32F7_Firmware`). |
| **`doc/`** | Design documents: the hardware model (`hardware_model.md`), clocking (`clocking.md`), hardware components and lifecycle (`hardware_components.md`), and the component spec (`stride_package_spec.md`). |

---

## Usage

`strideroot` is typically used as a submodule within the main [Stride](https://github.com/StrideLang/Stride) repository and serves as the root directory where the Stride compiler and toolchain resolve standard library imports, target systems, frameworks, and platform definitions.

---

## License

Stride is licensed under the terms of the **GNU Affero General Public License version 3** (AGPLv3).

It is based on code previously released under the **Modified BSD License** (3-Clause BSD), Copyright © 2017 The Regents of the University of California, developed by Andres Cabrera and Joseph Tilbian.

See [`License.txt`](License.txt) for the complete license terms and notices.
