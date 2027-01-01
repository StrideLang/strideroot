# 08_Beating

Six oscillators at two groups of close frequencies (437, 440, 443 Hz and 880,
885, 887 Hz). The small differences within each group are heard as beating.

- `Oscillators[6]` holds the six signals, which one expression adds.
- `Routing::Level` scales the sum before the output.

```
stride run 08_Beating.stride      # writes 08_Beating_desktop/, builds it with CMake, runs it
stride build 08_Beating.stride    # only writes the CMake project
```

It plays on the default audio device until you stop it with Ctrl+C.
