# 09_FM_Reaction

A frequency-modulated tone with a decaying envelope that a reaction restarts
three times a second.

- `Generators::Impulse` gives one tick of 1.0 three times a second. Each one
  runs the `TriggerEnv` reaction, which sets the envelope `Env` back to 0.3.
- `Env * Factor >> Env` makes the envelope decay on every audio frame.
- The reaction states its `domain`, the one `Env` is in.
- Slower oscillators move the carrier's frequency, and the modulator's with it.

```
stride run 09_FM_Reaction.stride      # writes 09_FM_Reaction_desktop/, builds it with CMake, runs it
stride build 09_FM_Reaction.stride    # only writes the CMake project
```

It plays on the default audio device until you stop it with Ctrl+C.
