# The Desktop framework

`use Desktop version 1.0` targets the host computer (Windows, Linux, macOS).
A program is compiled with LLVM like any other target. It then runs in one
of three ways:

| How | Command | What you get |
|---|---|---|
| An application | `stride build x.stride` | `x_desktop/`, a CMake project that builds `x.exe` |
| Build and run | `stride run x.stride` | the same project, built with CMake and run |
| A library | `stride build --library x.stride` | a CMake project that builds a static library, no `main()` |
| Embedded in-process | `StrideEnvironment` (stridejit) | the JIT; the host steps the domains itself (libgame does this) |

The generated project builds with CMake alone; Stride is not needed to build
it. `CMakeLists.txt`, `generated/` and `runtime/` are rewritten on each
build; `main.cpp` is written once and is then yours.

## Domains, drivers and resources

The framework has one domain per kind of execution. A program uses one by
putting streams in it, and only the domains a program uses are built:

| Domain (alias) | Rate | Driver | Holds |
|---|---|---|---|
| `RootDomain` | once | the application | |
| `DesktopLoopDomain` (`PlatformLoopDomain`) | as often as possible | `mainLoop`, on the main thread | `_MainThread` |
| `DesktopTimerDomain` (`PlatformTimerDomain`) | 1000 Hz | `timerThread`, a thread of its own | `_TimerThread` |
| `DesktopAudioBlockDomain` (`PlatformAudioBlockDomain`) | 750 Hz (48000 / 64) | `rtaudio`, in the audio callback, once per block | `_AudioDevice` |
| `DesktopAudioDomain` (`PlatformAudioDomain`) | 48000 Hz | the block domain, once per frame of the block | `_AudioFrame` |

There is no separate desktop audio framework. A program that writes to
`AudioOut` from the audio domain gets the RtAudio driver, and RtAudio itself
is fetched and linked. A program that does not use audio has neither.

What a domain brings into a build is data in `frameworks/Desktop/1.0`:

- `driver` on the `_domainDefinition` names what runs it.
- The `resource`s it requires (`requiresResources`) name the driver's source
  (`runtimeSources`) and the native libraries it needs (`native`, a
  `nativeDependency` with its URL, hash and CMake target).
- A native library is downloaded once, checked against its `sha256`, into
  `strideroot/local/native/<name>-<version>/` (with `tools/Providers.stride`'s
  archive provider), and every project uses that copy. A project moved to
  another computer downloads it itself (FetchContent).
- The compiler's resource plan (`ResourceResolver`, stridegen) finds the active
  domains, the resources each holds, and from them the drivers, sources and
  libraries. `stride build -v` lists them, and
  `generated/manifest.json` records them.

Conflicts are resource errors, checked when the program compiles:

- `_MainThread` and `_AudioDevice` are `exclusive: on`: one domain each.
- `_TimerThread` allows 8 timer domains (`maxInstances`).
- `AudioIn` and `AudioOut` need `_AudioDevice`, so using them outside the
  audio domain is an error ("'AudioOut' requires resource '_AudioDevice',
  which is not provided by domain 'DesktopTimerDomain'").

### Audio blocks

Audio runs in blocks of `_AudioBlockSize` frames (64, fixed when the program is
built). The driver runs the audio block domain once per block; its process
first runs the block's own streams, then the audio domain once per frame (a
loop the compiler makes, because the audio domain's rate is 64 times the
block domain's). The audio domain's `tickFunction`,
`__stride_audio_next_frame`, moves to the next frame at the start of each
tick.

- Per frame, in `PlatformAudioDomain`: `AudioIn` and `AudioOut`.
- Per block, in `PlatformAudioBlockDomain`: `[channel, frame] >> AudioBlockRead()`
  and `[channel, frame, sample] >> AudioBlockWrite()`, for any frame of the
  block. Block code runs before the frames, so `AudioOut` replaces what the
  block wrote to the same frame.
- The device's buffer (`_AudioBufferSize`) can be any size: frames go through
  a FIFO of one block, so input is heard one block later.

The loop, timer and audio domains are children of `RootDomain`, so each can
read the others' signals. The timer and audio domains run on threads of their
own (`ExecutionThread`); a signal one writes and another reads should be a
single number.

## Settings a domain starts with

A `domainSettings` gives a domain's settings the values it starts with, in
the program, next to the streams that use them:

```stride
domainSettings AudioSettings {
    domain: PlatformAudioDomain
    options: [
        FlushDenormals,
        configurationValue { option: _AudioBufferSize value: 512 },
        configurationValue { option: _AudioBlockSize value: 128 }
    ]
}
```

- A resource's `configuration` lists the settings it has; `options` lists the
  values given to them. Each option names the setting (`option`), which one of
  the domain's resources has, and gives it a value:
  - `configurationFlag { option: S }` turns a platform flag on;
  - `configurationSwitch { option: S value: off }` gives a flag, or another
    switch setting, on or off;
  - `configurationValue { option: S value: 512 }` gives a number.
- An option can be written in place, or declared once and listed by name
  (`configurationValue BigBuffer { option: _AudioBufferSize value: 1024 }`,
  then `options: [ BigBuffer ]`). `FlushDenormals` is one the library
  declares.
- These types are built on `configurationOption`, which only names a setting; a
  value of another kind can be built on it the same way.
- A `platformFlag` (`_FlushDenormals`) is a setting that is on or off and that
  the platform gives its meaning. The library declares the flags; a framework
  lists those it implements in its resources' `configuration`.
- The compiler checks each option: a setting listed without one, a name that is
  not a setting, a setting the domain does not have, a number for a switch or
  the reverse, a value outside the setting's `minimum`/`maximum` or
  `possibleValues`, a setting given twice, and a domain nothing runs in are
  errors. The message lists what is allowed.
- A setting with `runtime: on` is per domain. The runtime hands its value to
  the domain's driver before the domain first starts, so the program starts
  with it; `DomainConfigure` can still change it later. A rate setting
  (`_TimerRate`) is also the rate the domain's code reads from its first tick.
- A setting with `runtime: off` (`_AudioBlockSize`) is fixed when the program
  is built, and is one value for the whole program: two domains that give it
  different values are an error.
- Settings for a domain do not make it run: a `domainSettings` alone brings
  no driver or library into a build.
- The audio domain's settings belong to the block domain whose driver runs
  it, so `PlatformAudioDomain` and `PlatformAudioBlockDomain` reach the same
  driver.

### Subnormal numbers

Every domain with a thread of its own (the loop, timer and audio domains)
has `_FlushDenormals` (off by default). On, the thread that
runs the domain treats subnormal floating-point numbers as zero: MXCSR FTZ
and DAZ on x86, FZ in FPCR or FPSCR on ARM.

```stride
domainSettings AudioSettings {
    domain: PlatformAudioDomain
    options: [ FlushDenormals ]
}
```

A recursive filter (a biquad, an envelope follower) whose input falls silent
decays towards zero, and can keep computing with subnormal numbers, which
are many times slower than normal ones, for as long as it stays silent.
With `_FlushDenormals` it stays fast; the price is that results very close to
zero become exactly zero.

- The timer driver sets the mode on its thread when the domain starts.
- The audio driver sets it at the start of each callback and gives the
  thread back its mode at the end: RtAudio owns that thread.
- The loop driver sets it on the main thread while it runs the domain, and
  gives the main thread back its mode when it returns.
- A host that calls `<Domain>_process` itself sets the mode on its own
  thread: `stride_host_flush_denormals(1)` and
  `stride_host_restore_float_mode` in `runtime/stride_host.h`.
- `stridetest` runs each test in the mode of the thread that runs its target.
  A `domainSettings` whose domain is the test can change it, also for a
  domain with no thread of its own when the test requires `_MainThread`
  (library/1.0/doc/UnitTesting.md).

## Stopping and reconfiguring domains

Any domain with a driver can be stopped, reconfigured and started again while
the program runs:

```stride
switch Restart { default: off domain: PlatformLoopDomain }
Restart >> DomainStop(domain: "DesktopAudioBlockDomain");
NewRate >> DomainConfigure(domain: "DesktopAudioBlockDomain" setting: "_AudioDeviceRate");
Restart >> DomainStart(domain: "DesktopAudioBlockDomain");
DomainStatus(domain: "DesktopAudioBlockDomain" setting: "running") >> AudioRunning;
```

- What can change is data: a `resourceConfiguration` with `runtime: on`, of a
  resource the domain holds. Audio is controlled through the block domain,
  which the driver runs; it has `_AudioDeviceRate`,
  `_AudioBufferSize`, `_AudioDeviceIndex`, `_AudioNumInputChannels`,
  `_AudioNumOutputChannels` and `_FlushDenormals`; a timer domain has
  `_TimerRate` and `_FlushDenormals`; the loop domain has `_FlushDenormals`.
- The compiler checks the domain and setting names against the program.
- `DomainStop` and `DomainStart` act after the current tick, so a domain can
  stop itself. Stopping runs the domain's `onStop` streams; starting runs
  its reset (defaults, then `onReset`) and uses the new settings.
- `DomainConfigure` stores the value; the domain uses it when it next starts.

From C or C++, `runtime/stride_host.h` has the same operations:
`stride_host_domain_stop`, `_start`, `_configure`, `_status` and
`stride_host_domain_index("DesktopAudioBlockDomain")`. An application that runs
a domain itself (a library build, a plugin host with its own audio callback)
registers its own handlers with `stride_host_set_domain_control`, and the
program's `DomainStop` and friends then reach them.

The timer and audio domains take their rate from a runtime setting
(`rate: _TimerRate`, `rate: _AudioDeviceRate`). Code that uses a port's rate
(an `Oscillator`'s phase step, a filter's coefficients) reads it from
`__stride_rate_<Domain>`, which the runtime sets to the configured rate before
the domain's reset, so it follows `DomainConfigure`. Two limits:

- A subdomain cannot tick at a rate of its own inside such a domain (its
  ratio would be fixed when compiled): that is a compile error.
- Constants that name a rate (`PlatformAudioRate`) are still the compiled
  value; use the port's rate (`OutputPort.rate`) or
  `DomainStatus(setting: "_AudioDeviceRate")`.

## The domain table

A program built for the desktop (and any program, through
`StrideEnvironment::emitDomainTable`) exports a table of the domains a runtime
runs, declared in `stride_domain_table.h`:

```c
extern const StrideDomainInfo stride_program_domains[];
extern const uint32_t stride_program_domain_count;
```

Each entry has the domain's name, parent, driver, default rate, execution, the size
and alignment of its state block, and `load`, `init`, `reset`, `process` and
`stop`, each taking the state block. A domain whose rate is a runtime setting
also has `rate_setting` and `rate_variable`, where a runtime writes the rate
it runs the domain at.

The default rate is only the rate a domain starts with. After
`DomainConfigure` and a restart it can run at another one, and a driver may
settle on a nearby rate (an audio device). `stride_host_domain_rate(domain)`
gives the rate it runs at now, and so does
`DomainStatus(domain: "DesktopAudioBlockDomain" setting: "rate")` in Stride
(for the block domain: blocks per second; its `_AudioDeviceRate` is the
sample rate). A runtime needs nothing else about the
program, so the same table serves the desktop runtime, an application that
embeds the program, and ports to Zephyr, FreeRTOS or Pigweed: each provides
drivers (threads, timers, audio) for the table's domains.

## Writing a driver

A driver is a C or C++ file in `frameworks/<Framework>/1.0/runtime/` that
fills a `StrideDriver` (`create`, `start`, `stop`, `configure`, `status`,
`destroy`, and `run` for a main-thread driver) and registers it from a static
initializer:

```cpp
const StrideDriver kDriver = {"myDriver", create, start, stop,
                              configure, status, destroy, nullptr};
const bool kRegistered = (stride_host_register_driver(&kDriver), true);
```

A domain uses it with `driver: "myDriver"`, and a resource it requires lists
the file in `runtimeSources`.

What is not done yet: [desktop-followups.md](desktop-followups.md).
