# Stresser

A native Qt6 CPU/GPU stress test and hardware monitor for Linux. One app instead of FurMark + Crucible, no flatpak.

![Stresser](docs/screenshot.png)

- **Monitor:** CPU/GPU temperatures, usage, clocks, GPU power and fan, RAM/swap/VRAM, with live graphs
- **CPU load:** AVX2 FMA (or scalar) on all threads
- **GPU load:** a raymarched fractal in its own window, plus a no-vsync background renderer for full power draw
- **RAM test:** writes test patterns and reads them back to find errors (stops on the first one), or a pure bandwidth load
- **Timed runs** (1–60 min or unlimited), **safety stop** on temperature limits, and a summary of peaks after each run

Reads sensors from `/sys` and `/proc`. Tested on Ryzen (k10temp) and AMD Radeon (amdgpu).

## Build

Requires `qt6-base`, `gcc` and `make`.

```sh
qmake6 && make -j$(nproc)
./stresser
```

`make install` installs the binary, launcher and icon to `~/.local`. For a system-wide install (e.g. in a container build), use `qmake6 PREFIX=/usr && make && make install`.

**Keys in the GPU window:** F11 for fullscreen, Esc to stop.
