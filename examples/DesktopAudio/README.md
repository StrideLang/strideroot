# DesktopAudio

A 440 Hz sine on the computer's audio output, and a main loop that reports on
the audio twice a second and, after five seconds, stops and restarts it.

```
stride run DesktopAudio.stride      # writes DesktopAudio_desktop/, builds it with CMake, runs it
stride build DesktopAudio.stride    # only writes the CMake project
```

It shows:

- **Features from where streams are.** The sine runs in the audio domain
  (`PlatformAudioDomain`), so the project gets the RtAudio driver and RtAudio
  itself; the report runs in the loop domain (`PlatformLoopDomain`), so it gets
  the main loop.
- **Audio blocks.** The driver runs the audio block domain
  (`PlatformAudioBlockDomain`) once per block of 64 frames, and it runs the
  audio domain once per frame of the block. The example counts blocks: at
  48000 Hz it reports 750 blocks a second.
- **Domain control.** Audio is controlled through the block domain
  (`DesktopAudioBlockDomain`), which the driver runs. `DomainConfigure` sets
  the device buffer size used when audio starts; `DomainStop` and
  `DomainStart` restart it, and the restart resets the block counter;
  `DomainStatus` reads whether it runs, the sample rate
  (`_AudioDeviceRate`), the block rate (`rate`) and the buffer size.

The generated project (`DesktopAudio_desktop/`) builds with CMake alone. See
`doc/desktop.md`.
