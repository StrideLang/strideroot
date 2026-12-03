# SequencerDemo

Demonstrates the Stride `sequencer` entity type on the `JIT` system:

- **Delta-timed playback** (`timeMode: Sequencer::Delta`, `timeUnit: Sequencer::Seconds`) at 1 kHz (`SeqDomain`).
- **Simultaneous event bursting**: Events 1 and 2 share a `0.0`s delta and fire together in the same tick (`MidiSeq.burstCount`).
- **Multi-parameter tables**: Combines heterogeneous `Int` (`Notes`) and `Real` (`Velocities`) tables via `MidiSeq.params[0]`, `MidiSeq.params[1]`, and `MidiSeq.params >> CombineNote()`.
- **Phase-aligned looping** (`loopTime: 1.0`): Repeats the 1.0 s bar cleanly even after the final event at 0.5 s.
- **Command-line output**: Formats and prints each fired event (`index`, `note`, `vel`, `burstCount`) using `Format()` and `PrintLn()`.
