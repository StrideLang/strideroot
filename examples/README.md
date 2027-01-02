# Stride Examples

Complete projects that show what Stride can do on each system. Every project
here builds with the current toolchain, and a test builds all of them
(`StridecDriverTest.ExamplesBuild` in stridelang), so they can't silently go
stale.

## Layout

```
examples/
  <Project>/           a project that builds for more than one system
  <System>/            the system named in `use <System> version 1.0`
    <Project>/         a project for that system only
      <Project>.stride  the program: the file to build
      *.stride          the project's other files, such as its hardware file
      README.md         what it shows, how to wire, build and run it
```

The program is the file named after its folder. Its other files are found
because imports look next to the program first. A project can carry hardware
files for several boards (`BlinkRig.stride`, `BlinkRigMega.stride`); the
examples test builds the program once for each.

## Examples

| System | Project | Shows |
|---|---|---|
| AVR, Pico & STM32 (Arduino Uno, Mega 2560, Pico, Pico 2, STM32F4/F7/G0, Saturn M7) | [PortableBlink](PortableBlink) | Pins through hardware files (`gpioPin`) and `DigitalIO`, one program across 8 boards via `feature Board`, `Format`/`PrintLn` serial output, standard loop and timer domains, cooperative `Sleep`, open drain and active-low pins, with wiring diagrams |
| STM32 (STM32F4DISCOVERY, STM32F746G-DISCO) | [PortableI2c](PortableI2c) | Generalized `buses:` (`i2cPort`) and `busDevices:` (`i2cDevice`) across `stm32.i2c.v1` and `stm32.i2c.v2`, integrated vs. external peripherals, lazy bus activation, compile-time `ClockTree` I2C timing, 9-clock bus recovery, and internal `Status` error reporting with an MPU-6050 (GY-521) IMU |
| Desktop, AVR, Pico & STM32 | [SequencerDemo](SequencerDemo) | A delta-timed `sequencer` with parameter tables, chords and a loop time, run on the computer or on 7 boards via `feature Board` |
| Desktop | [DesktopAudio](Desktop/DesktopAudio) | A sine on the audio output, and a main loop that reports on the audio and restarts it (`DomainConfigure`, `DomainStop`, `DomainStart`, `DomainStatus`) |
| Desktop | [01_SineOscillator](Desktop/01_SineOscillator) | The smallest audio program |
| Desktop | [02_FM_SignalDeclaration_1](Desktop/02_FM_SignalDeclaration_1), [03_FM_SignalDeclaration_2](Desktop/03_FM_SignalDeclaration_2) | Frequency modulation through a declared signal, in short and in full |
| Desktop | [06_FM_AM](Desktop/06_FM_AM) | Frequency and amplitude modulation from an array of signals |
| Desktop | [07_FM_AM_Panning](Desktop/07_FM_AM_Panning) | The same, moved between left and right with `Routing::Pan` |
| Desktop | [08_Beating](Desktop/08_Beating) | Six oscillators, mixed and scaled with `Routing::Level` |
| Desktop | [09_FM_Reaction](Desktop/09_FM_Reaction) | An envelope restarted by a `reaction` that `Generators::Impulse` triggers |
| STM32 (STM32F746G-DISCO) | [ClockTour](STM32F7/ClockTour) | A clock tree set from the hardware file: the PLL from the crystal at 216 MHz or 144 MHz, the power level (over-drive or Scale3) and flash wait states worked out by the build, the compiled clock start-up, `PlatformClocks::<Node>` constants, and the errors a broken limit gives |

## Systems

What each system in `systems/` can build today, and where its examples are:

| System | Framework | Code generation | Examples |
|---|---|---|---|
| AVR | AVR | LLVM; `stride build` makes firmware | here |
| Desktop | Desktop | LLVM; `stride build` writes a CMake project for an application or a library, `stride run` builds and runs it; also embedded in the JIT (libgame, the tests). See `doc/desktop.md` | here |
| Pico | Pico | LLVM; `stride build` makes firmware with the Pico SDK | here ([PortableBlink](PortableBlink), [SequencerDemo](SequencerDemo)); those in `systems/Pico/examples` are for the older generator and not converted yet |
| STM32F4, STM32F7, STM32G0 | STM32 | LLVM; `stride build` makes firmware | here |
| Wiring | Wiring | C++ templates (older generator) | `systems/Wiring/examples`, `frameworks/Wiring/examples`, not built yet |
| SaturnM7Cpp | STM32F7 | C++ templates (older generator) | `systems/SaturnM7Cpp/examples`, not built yet |

An example moves here when its system builds with the current toolchain, and
then the examples test builds it too.

## Adding an example

1. Make `examples/<System>/<Project>/<Project>.stride` and its other files, or
   `examples/<Project>/` when it builds for more than one system.
2. Write its README: what it shows, wiring for hardware, and the commands to
   build and run it.
3. Add it to the table above.
4. Build it with the examples test. For AVR that needs avr-gcc; the test
   skips firmware builds without it.
