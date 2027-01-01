# 01_SineOscillator

A 440 Hz sine on both channels of the computer's audio output: the smallest
complete audio program.

- `Generators::Oscillator` writes to `Sample`, a signal in the audio domain
  (`PlatformAudioDomain`), so it runs once per audio frame.
- `Sample` is then written to each channel of `AudioOut`.

```
stride run 01_SineOscillator.stride      # writes 01_SineOscillator_desktop/, builds it with CMake, runs it
stride build 01_SineOscillator.stride    # only writes the CMake project
```

It plays on the default audio device until you stop it with Ctrl+C.
