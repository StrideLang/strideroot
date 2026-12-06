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
- **Domain control.** `DomainConfigure` sets the audio buffer size the domain
  uses when it starts; `DomainStop` and `DomainStart` restart it;
  `DomainStatus` reads whether it runs, its rate and its buffer size.

The generated project (`DesktopAudio_desktop/`) builds with CMake alone. See
`doc/desktop.md`.
