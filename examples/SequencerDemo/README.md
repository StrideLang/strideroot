# SequencerDemo

Demonstrates the Stride `sequencer` entity type on both **Desktop (JIT)** and **hardware boards** using `PlatformTimerDomain` (1 kHz):

- **Delta-timed playback** (`timeMode: Sequencer::Delta`, `timeUnit: Sequencer::Seconds`) at 1 kHz (`PlatformTimerDomain`).
- **Simultaneous event bursting**: Events 1 and 2 share a `0.0`s delta and fire together in the same tick (`MidiSeq.burstCount`).
- **Multi-parameter tables**: Combines heterogeneous `Int` (`Notes`) and `Real` (`Velocities`) tables via `MidiSeq.params[0]`, `MidiSeq.params[1]`, and `MidiSeq.params >> CombineNote()`.
- **Phase-aligned looping** (`loopTime: 1.0`): Repeats the 1.0 s bar cleanly even after the final event at 0.5 s.
- **Serial / CLI output & Hardware LED**: Formats and prints each fired event (`index`, `note`, `vel`, `burstCount`) via `Format()` and `PrintLn()`, and toggles the board's on-board `LED` (`SeqRig::Status`) on hardware targets.

## Running

```powershell
# Desktop (builds and runs the JIT target, Ctrl+C to stop)
stride run SequencerDemo.stride

# Hardware (builds, flashes, and opens the COM port monitor)
stride run SequencerDemo.stride -D Target::Uno
stride run SequencerDemo.stride -D Target::Pico
stride run SequencerDemo.stride -D Target::F4Disco

# Hardware without opening COM port monitor
stride run --no-monitor SequencerDemo.stride -D Target::Uno
```
