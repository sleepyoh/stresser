# Stresser

A native Qt6 CPU/GPU stress test and hardware monitor for Linux.

![Stresser](docs/screenshot.png)

- **Monitor:** CPU/GPU temperatures, usage, clocks, GPU power and fan, RAM/swap/VRAM, with live graphs
- **CPU load:** scalar or AVX2, on all threads
- **GPU load:** a no-vsync background renderer for full power draw, with an optional window showing it, to spot artifacts
- **RAM test:** writes test patterns and reads them back to find errors (stops on the first one), or a pure bandwidth load
- **Disk speed:** sequential and random read/write on any mounted drive, bypassing the page cache, using a temporary 1–50 GB test file
- **Timed runs** (1–60 min or unlimited), **safety stop** on temperature limits, and a summary of peaks after each run
- **Network:** current traffic, and an internet speed test (download, upload, ping) that contacts speed.cloudflare.com only when you start it
- **Logging:** one CSV row per second in `Documents/Stresser`, with or without a stress test (e.g. while gaming), written live so it survives a freeze, with charts to look through saved logs

![Log of a run with a stress test, a disk test and a network test](docs/log.png)

Reads sensors from `/sys` and `/proc`. Tested on Ryzen (k10temp) and AMD Radeon (amdgpu).

## Build

Requires `qt6-base`, `gcc` and `make`.

```sh
qmake6 && make -j$(nproc)
./stresser
```

`make install` installs the binary, launcher and icon to `~/.local`. For a system-wide install (e.g. in a container build), use `qmake6 PREFIX=/usr && make && make install`.

Arch Linux: `makepkg -si` in [`packaging/arch`](packaging/arch) builds the latest commit from GitHub as a package.

## CPU package power (optional)

CPU package power comes from RAPL (`/sys/class/powercap/intel-rapl:0/energy_uj`), which the kernel makes readable by root only since [CVE-2020-8694](https://nvd.nist.gov/vuln/detail/CVE-2020-8694) ("PLATYPUS"): fine-grained energy readings can let an unprivileged program leak secrets such as cryptographic keys. Stresser never asks for root, so by default it shows "—" there.

If you accept that risk on your machine, [`data/70-stresser-rapl.rules`](data/70-stresser-rapl.rules) is a udev rule that lets the `wheel` group read it. It ships fully commented out, and `make install` only copies it to `share/stresser/` as an example. To enable it, copy it to `/etc/udev/rules.d/` and uncomment the rule; the file explains each step.

**Keys in the GPU window:** F11 for fullscreen, Esc to stop.
