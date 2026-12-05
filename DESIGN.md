# yoink — design

> A system info fetcher that grabs everything in about a millisecond, on every device you own.

## 1. Goals

| Goal | Target |
|---|---|
| **Fast** | under 5 ms cold and under 2 ms warm on an M-series Mac. fastfetch 2.60 takes **~35 ms** on the same machine, so the target is about 15× faster. |
| **Runs everywhere** | macOS (Apple Silicon + Intel), Linux (glibc + musl, x86_64/arm64/armv7/riscv64), Android (Termux), WSL, FreeBSD/OpenBSD/NetBSD, Windows 10/11 (x64 + arm64) |
| **Zero dependencies** | one static binary, no runtime libs, no config needed |
| **Looks good** | aligned layout, colour thresholds, original logos, works without colour or Unicode |
| **Scriptable** | `--json`, module selection, `NO_COLOR` |

Out of scope for v1: themes/wallpaper/fonts/cursor (slow to read, low value), image logos (sixel/kitty), live/watch mode.

## 2. Language: C11

- Fastest startup of any option: no runtime init and no allocator warm-up, and `main` runs straight away.
- Compiles on every target here with the system compiler (clang, gcc, MSVC, MinGW, Termux clang, BSD base cc).
- Rust was the alternative. It's safer and has nicer cross-compiling, but its toolchains are weaker on the BSDs and Termux, and its binaries are bigger. With strict warnings, ASan/UBSan in CI and very little parsing, C's risk stays small.

## 3. Where the speed comes from

1. **No processes on the hot path.** Never shell out to `brew`, `pacman`, `lspci`, `sw_vers`, `wmic`, and so on. Every value comes from a syscall, sysctl, `/proc`, `/sys`, the IORegistry or the Windows registry.
2. **Cache what doesn't change.** CPU name and frequency, GPU, host model, shell version and package counts are cached in `$XDG_CACHE_HOME/yoink/cache` (`%LOCALAPPDATA%` on Windows). Each entry has its own validity key:
   - hardware facts: boot time + OS build
   - shell version: path + mtime of the shell binary
   - packages: mtime of each package database dir/file

   A warm run only reads live values (memory, uptime, battery and so on). `--no-cache` skips the cache.
3. **Parallel slow probes.** The probes that may stay slow (the macOS display via a lazily `dlopen`ed CoreGraphics, and cache misses) run on one worker thread while the main thread does the cheap work.
4. **One write.** All output is formatted into one stack buffer and flushed with a single `write()` (`WriteConsoleW` on Windows). No stdio buffering, no `printf` in the hot path.
5. **Lazy frameworks.** On macOS, link only `libSystem`, `IOKit` and `CoreFoundation`. Load anything heavier with `dlopen` only when its module is enabled.
6. **Release builds:** `-O2 -flto`. Static musl on Linux. `-dead_strip` on macOS.

`yoink --bench` prints the time each module took plus the total, so the "fast" claim can be checked.

## 4. Architecture

```
src/
  main.c            arg/config parsing, module scheduling, render, JSON
  out.h             fixed buffer writer (append str/int/fmt, utf-8 width)
  cache.c           tiny key/validity/value file cache
  logo.c            logos + colour palettes
  modules.h         module table: id, label, fn, cacheable, slow
  sys/
    darwin.c        macOS
    linux.c         Linux, WSL, Android/Termux (Android parts gated on __ANDROID__)
    bsd.c           FreeBSD / OpenBSD / NetBSD / DragonFly
    windows.c       Win32
    posix.c         fallback for anything else POSIX (uname + sysconf)
bench/bench.c       spawns a binary N times and reports min/median/p95
tests/smoke.sh      runs every flag and checks that the JSON parses
```

Each module is `bool mod_x(Ctx *c, Out *val)`. It fills a value slot and returns false to hide the line. Every backend implements the same set, and the output gets a line only for modules that return a value. Adding a platform means adding one file.

## 5. Modules and data sources

| Module | macOS | Linux / Android | BSD | Windows |
|---|---|---|---|---|
| title | `getpwuid`, `gethostname` | same | same | `GetUserNameW`, `GetComputerNameExW` |
| os | sysctl `kern.osproductversion` / `kern.osversion` + codename table | `/etc/os-release`; Android: `__system_property_get` | `uname` | registry `CurrentVersion` (DisplayVersion, Build, UBR) |
| host | IORegistry `product-name` ✱ | `/sys/class/dmi/id`, `/proc/device-tree/model`, Android `ro.product.model` | sysctl `hw.vendor`/`hw.product` | registry `SystemProductName` |
| kernel | `uname` | `uname` (WSL flagged) | `uname` | `RtlGetVersion` |
| uptime | sysctl `kern.boottime` | `sysinfo()` | sysctl `kern.boottime` | `GetTickCount64` |
| packages | count of Cellar + Caskroom dirs, MacPorts, nix ✱ | pacman, dpkg, apk, xbps, rpm, emerge, flatpak, snap, nix, Termux ✱ | `pkg` db / `/var/db/pkg` ✱ | scoop + choco dirs ✱ |
| shell | `$SHELL` + version ✱ | same | same | parent process (pwsh/cmd/nu) |
| terminal | `$TERM_PROGRAM`, else parent walk via `KERN_PROC` | env, else `/proc/<ppid>/comm` walk | `KERN_PROC` | `WT_SESSION` → Windows Terminal, else parent |
| de / wm | — (Aqua) | `XDG_CURRENT_DESKTOP`, `WAYLAND_DISPLAY` | env | Explorer / DWM |
| cpu | `brand_string` + P/E core counts + IORegistry pmgr freq ✱ | `/proc/cpuinfo` + `cpufreq` ✱ | sysctl `hw.model`, `hw.ncpu` ✱ | registry `ProcessorNameString` + logical processor info ✱ |
| gpu | IORegistry `AGXAccelerator` (cores, freq) / `IOPCIDevice` on Intel ✱ | `/sys/bus/pci/devices` + `pci.ids` lookup ✱ | `pciconf` sysctl ✱ | registry display-class `DriverDesc` ✱ |
| display | CoreGraphics via `dlopen` on the worker thread | `/sys/class/drm/*/modes` | — | `EnumDisplaySettingsW` |
| memory | `hw.memsize` + `host_statistics64` (matches Activity Monitor) | `/proc/meminfo` `MemAvailable` | sysctl vm stats | `GlobalMemoryStatusEx` |
| swap | sysctl `vm.swapusage` | `/proc/meminfo` | `swapctl` | page file from `GlobalMemoryStatusEx` |
| disk | `statfs("/")` | `statvfs("/")` | `statfs` | `GetDiskFreeSpaceExW("C:\\")` |
| battery | IORegistry `AppleSmartBattery` | `/sys/class/power_supply/BAT*` | sysctl `hw.acpi.battery` / apm | `GetSystemPowerStatus` |
| local ip | `getifaddrs` (first up non-loopback IPv4, prefer en0/eth0/wlan0) | same | same | `GetAdaptersAddresses` |
| locale | `$LANG` / `$LC_ALL` | same | same | `GetUserDefaultLocaleName` |
| colors | 16-colour palette blocks | same | same | same (VT mode enabled) |

✱ = cached. A module with no data on a platform hides its line. It never prints "unknown".

## 6. Output design

Logo on the left, info on the right in rounded-bracket groups:

```
 (3D logo,            matthew@MacBook-Air
  36×18 cells,        ╭─ system
  spinning)           │ os       macOS Tahoe 26.6.2 arm64
                      ╰ uptime   26d 17h 41m
                      ╭─ usage
                      │ memory   ■■■■■■■■□□ 79%  12.6/16.0 GiB
                      ╰ battery  ■■■□□□□□□□ 32%  2h 2m left
```

- **Logo:** a real 3D render (src/logo.c). A silhouette is extruded into a slab using marching squares, then rasterised with a z-buffer, per-pixel Blinn-Phong lighting and 2–4× supersampling. Any PNG can be the logo: its alpha channel is the outline and its pixels are texture-mapped onto the faces.
- **Output (src/gfx.c):** the kitty graphics protocol for kitty, Ghostty and WezTerm, iTerm2 inline images, or truecolor/256-colour half-blocks everywhere else. It spins in place at about 25–30 fps until any key is pressed. `--no-spin` prints once and exits.
- **Info column:** groups are purple, labels blue, brackets dim. Usage rows get 10-segment bars coloured green, yellow or red (battery inverted).
- **Fallbacks:** too-narrow terminals, pipes and `--no-color` drop the logo.

## 7. CLI and config

```
yoink                         default modules, auto logo
yoink -m os,cpu,memory        pick modules (order respected)
yoink --logo none|auto|yoink|macos|linux|android|bsd|windows
yoink --json                  machine-readable, no logo/colour
yoink --no-color              also honours NO_COLOR
yoink --no-cache              recompute everything
yoink --bench                 per-module timings
yoink --list                  list modules
yoink -h | -v
```

Config at `~/.config/yoink/config` (`%APPDATA%\yoink\config` on Windows) uses the same keys as the flags, one `key = value` per line. Flags override the config.

## 8. Build, CI and release

- `make` / `make release` / `make install PREFIX=…` on POSIX. A `build.bat` (MSVC) and MinGW support for Windows.
- GitHub Actions matrix, where every job builds, runs every flag, checks the `--json` output and benchmarks:
  ubuntu x64 + arm64 · alpine (musl) · macOS arm64 + Intel · Windows MSVC + MinGW · FreeBSD, OpenBSD and NetBSD VMs · Android NDK cross-compile.
- Release on tag: static binaries for every target attached to the GitHub release.
- ASan/UBSan job on Linux and macOS.

## 9. Verification plan

- Local: build and run on this Mac, compare every field against fastfetch, and benchmark with `bench/bench.c` (cold = `--no-cache`, warm = cached).
- Other platforms: CI runs on real Linux, Windows, BSD and macOS Intel runners. Android is compile-only in CI.

## 10. Repo

- Name `yoink`. MIT licence. Commits are authored by your git identity only, with no co-author trailers.
- GitHub repo created **private** with `gh`, so you can flip it to public when you're happy.
