# Desktop framework: follow-ups

What is left after the Desktop framework work of December 2026: the one
Desktop framework, the domain table, generated CMake projects, drivers
chosen by resources, and domain control (see `desktop.md`). Each item says
what is missing, why it matters, and where to start.

## Rates

**A rate written as a constant does not follow a runtime rate.**
`PlatformAudioRate`, `PlatformTimerRate` and numbers such as
`440.0 / 48000.0` keep their compiled value after `DomainConfigure` changes
`_AudioDeviceRate` or `_TimerRate`. A port's rate (`OutputPort.rate`) and
`DomainStatus(setting: "rate")` do follow it.
- Start: make the `Platform*Rate` aliases resolve to the domain's rate
  variable (`__stride_rate_<Domain>`) instead of a constant, in the same way
  `StrideGenerator::runtimeRateSetting` and `DomainRateExprAST` handle port
  rates (`stridejit/src/stridegenerator.cpp`).

**Sequencers time themselves at the default rate.** A sequencer in a domain
whose rate is a runtime setting uses the setting's default
(`stridegen/src/passes/sequencerresolver.cpp`, `resolveDomainRateExpr`).
- Start: emit the rate as a load of the domain's rate variable, like port
  rates.

**Rate-divided subdomains of a runtime-rate domain are refused.** Their tick
ratio (`RateScheduleSpec`) is fixed at compile time, so the validator rejects
them. Supporting them needs the phase ratio computed at runtime, from the
rate variables of the parent and the child.

## Data between threads

**Only checked, not made safe.** The timer and audio domains run on threads
of their own. A single number or switch crosses safely; an array is a compile
error. There are no lock-free buffers or queues between domains, so
block-sized data (a spectrum, a parameter set) cannot cross yet.
- Start: a single-producer single-consumer ring buffer as a Stride `buffer`
  whose two ends live in different domains, and a validator rule that allows
  it across threads.

## Audio

- **Block access is per sample.** The audio block domain reads and writes
  its block one sample at a time (`AudioBlockRead`, `AudioBlockWrite`).
  Bundles or buffers holding a whole channel of the block would make block
  code (an FFT, a gain over the block) shorter and faster.
- **The block size is fixed when built** (`_AudioBlockSize`): the compiled
  loop runs that many frames. The block rate a block domain's own code
  sees (a port's rate there) is the compiled one after a sample-rate change.
- **One block of latency** from the FIFO that lets the device buffer be any
  size. When the device buffer is a multiple of the block, blocks could run
  in place without it.
- **One audio device.** `_AudioDevice` is exclusive; a second device needs a
  second resource instance and a domain per device.
- **No by-ear test of a sample-rate restart.** The mechanism is tested with
  the timer domain and with an `Oscillator` in a JIT test
  (`JITDomainTest.RuntimeRate`), not by listening to a restart at a new
  sample rate.

## More drivers

Serial, OSC and MIDI drivers, each as a resource with `native` and
`runtimeSources` in `frameworks/Desktop/1.0`, plus the modules that use them
(the old `Serial/Serial.stride` was removed with the C++-template
frameworks).

## Other runtimes

- **Zephyr, FreeRTOS, Pigweed.** Each is a framework whose `runtime/`
  implements the same driver interface (`stride_host.h`) over the domain
  table, with threads and timers from the RTOS (`k_thread`/`k_timer`, tasks,
  `pw_thread`). A library build (`stride build --library`) is the starting
  point for an application that owns `main()`.
- **The board runtimes (AVR, STM32, Pico)** still call domains by name
  through weak symbols. Moving them to the table would let any program run
  without the runtime knowing its domain names.

## Not verified on this machine

Everything was built and run on Windows (MSVC, WASAPI). Linux (ALSA,
PulseAudio, JACK) and macOS (CoreAudio) are untested: the generated
`CMakeLists.txt`, RtAudio's CMake options, and the timer driver's sleeping
(`timeBeginPeriod` is Windows-only; other systems sleep at their own
resolution).
