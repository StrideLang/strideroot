# 06_FM_AM

Frequency and amplitude modulation: a 3 Hz oscillator moves the frequency of a
440 Hz one, and a 1 Hz oscillator its amplitude.

- `Modulator[2]` is an array of signals, one element for each modulator.
- Each element is read on its own, as `Modulator[0]` and `Modulator[1]`.

```
stride run 06_FM_AM.stride      # writes 06_FM_AM_desktop/, builds it with CMake, runs it
stride build 06_FM_AM.stride    # only writes the CMake project
```

It plays on the default audio device until you stop it with Ctrl+C.
