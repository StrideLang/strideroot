# 02_FM_SignalDeclaration_1

Frequency modulation: a 3 Hz oscillator moves the frequency of a 440 Hz one
by 40 Hz either way.

- `Modulator` is a signal in the audio domain that connects the two
  oscillators.
- An expression (`440.0 + Modulator`) can be a module's property.

```
stride run 02_FM_SignalDeclaration_1.stride      # writes 02_FM_SignalDeclaration_1_desktop/, builds it with CMake, runs it
stride build 02_FM_SignalDeclaration_1.stride    # only writes the CMake project
```

It plays on the default audio device until you stop it with Ctrl+C.
