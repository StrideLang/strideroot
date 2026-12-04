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
| `DesktopAudioDomain` (`PlatformAudioDomain`) | 48000 Hz | `rtaudio`, in the audio callback | `_AudioDevice` |

There is no separate desktop audio framework. A program that writes to
`AudioOut` from the audio domain gets the RtAudio driver, and RtAudio itself
is fetched and linked. A program that does not use audio has neither.

What a domain brings into a build is data in `frameworks/Desktop/1.0`:

- `driver` on the `_domainDefinition` names what runs it.
- The `resource`s it requires (`requiresResources`) name the driver's source
  (`runtimeSources`) and the native libraries it needs (`native`, a
  `nativeDependency` with its URL, hash and CMake target).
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

The loop, timer and audio domains are children of `RootDomain`, so each can
read the others' signals. The timer and audio domains run on threads of their
own (`ExecutionThread`); a signal one writes and another reads should be a
single number.

## Stopping and reconfiguring domains

Any domain with a driver can be stopped, reconfigured and started again while
the program runs:

```stride
switch Restart { default: off domain: PlatformLoopDomain }
Restart >> DomainStop(domain: "DesktopAudioDomain");
NewRate >> DomainConfigure(domain: "DesktopAudioDomain" setting: "_AudioDeviceRate");
Restart >> DomainStart(domain: "DesktopAudioDomain");
DomainStatus(domain: "DesktopAudioDomain" setting: "running") >> AudioRunning;
```

- What can change is data: a `resourceConfiguration` with `runtime: on`, of a
  resource the domain holds. The audio domain has `_AudioDeviceRate`,
  `_AudioBufferSize`, `_AudioDeviceIndex`, `_AudioNumInputChannels` and
  `_AudioNumOutputChannels`; a timer domain has `_TimerRate`.
- The compiler checks the domain and setting names against the program.
- `DomainStop` and `DomainStart` act after the current tick, so a domain can
  stop itself. Stopping runs the domain's `onStop` streams; starting runs
  its reset (defaults, then `onReset`) and uses the new settings.
- `DomainConfigure` stores the value; the domain uses it when it next starts.

From C or C++, `runtime/stride_host.h` has the same operations:
`stride_host_domain_stop`, `_start`, `_configure`, `_status` and
`stride_host_domain_index("DesktopAudioDomain")`. An application that runs
a domain itself (a library build, a plugin host with its own audio callback)
registers its own handlers with `stride_host_set_domain_control`, and the
program's `DomainStop` and friends then reach them.

Not yet: Stride code that uses a domain's rate (an oscillator's phase
increment) still sees the compiled rate after `_AudioDeviceRate` or
`_TimerRate` changes. Domains with a runtime rate are the next step.

## The domain table

A program built for the desktop (and any program, through
`StrideEnvironment::emitDomainTable`) exports a table of the domains a runtime
runs, declared in `stride_domain_table.h`:

```c
extern const StrideDomainInfo stride_program_domains[];
extern const uint32_t stride_program_domain_count;
```

Each entry has the domain's name, parent, driver, rate, execution, the size
and alignment of its state block, and `load`, `init`, `reset`, `process` and
`stop`, each taking the state block. A runtime needs nothing else about the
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
