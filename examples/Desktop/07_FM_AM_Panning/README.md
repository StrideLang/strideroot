# 07_FM_AM_Panning

The sound of [06_FM_AM](../06_FM_AM), moved between left and right once a second.

- `Routing::Pan` takes one signal and gives two, held in `Stereo[2]`.
- A third modulator sets the pan position, from -1 (left) to 1 (right).

```
stride run 07_FM_AM_Panning.stride      # writes 07_FM_AM_Panning_desktop/, builds it with CMake, runs it
stride build 07_FM_AM_Panning.stride    # only writes the CMake project
```

It plays on the default audio device until you stop it with Ctrl+C.
