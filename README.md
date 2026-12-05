# yoink

A system info fetcher that grabs everything in about a millisecond, with a real 3D logo spinning next to it.

```
          (spinning 3D logo)    matthew@MacBook-Air
                                ╭─ system
                                │ os       macOS Tahoe 26.6.2 arm64
                                │ host     MacBook Air (13-inch, M4, 2025)
                                │ kernel   Darwin 25.6.0
                                ╰ uptime   26d 17h 41m
                                ╭─ software
                                │ packages 115 brew, 4 cask
                                │ shell    zsh 5.9
                                ╰ terminal Ghostty
                                ╭─ hardware
                                │ cpu      Apple M4 (4P+6E) @ 4.46 GHz
                                ╰ gpu      Apple M4 (8 cores) @ 1.47 GHz
                                ╭─ usage
                                │ memory   ■■■■■■■■□□ 79%  12.6/16.0 GiB
                                │ swap     ■■■■■■■□□□ 73%  2.2/3.0 GiB
                                │ disk     ■■■■■■■■■■ 99%  227/228 GiB
                                ╰ battery  ■■■□□□□□□□ 32%  2h 2m left
                                ╭─ network
                                ╰ ip       192.168.1.211/24 en0
```

## Speed

On an M4 MacBook Air (text output, median of 40 runs, including ~1.2 ms of process spawn):

| | time |
|---|---|
| **yoink** | **2.7 ms** |
| fastfetch 2.60 | 42 ms |

How:

- **No processes on the hot path.** yoink never shells out to `brew`, `lspci` or `sw_vers`. Every value comes straight from sysctl, Mach, the IORegistry, `/proc` or `/sys`.
- **A cache for slow facts.** CPU, GPU, host, shell version and package counts are saved in `~/.cache/yoink/cache`. Each entry is invalidated by its own key: boot ID, OS build, binary mtime or package database mtimes.
- **One write.** All output goes out in a single `write()`.
- **Lazy frameworks.** On macOS it links only IOKit and CoreFoundation. CoreGraphics is `dlopen`ed only if you turn on `display`.

`yoink --bench` shows how long each module took.

## The 3D logo

The logo is rendered for real: an extruded mesh with a z-buffer, per-pixel lighting and antialiasing. It slowly spins in place until you press any key.

- **kitty, Ghostty, WezTerm:** full-resolution pixels via the kitty graphics protocol.
- **iTerm2:** full-resolution pixels via inline images.
- **Everything else:** truecolor half-block pixels (`▀`), or 256 colours when truecolor isn't available.

**Use any image as your logo.** Point yoink at a PNG and it extrudes it into 3D. The alpha channel becomes the outline, and the pixels are texture-mapped onto the faces. Opaque images get their background colour removed automatically.

```sh
yoink --logo ~/Pictures/logo.png
# or permanently:
cp logo.png ~/.config/yoink/logo.png
```

The PNG decoder is built in (inflate included), so there are no dependencies.

## Usage

```
yoink                         default modules, auto logo, spins until a key
yoink -m os,cpu,memory        pick modules (grouped automatically)
yoink --logo none|PATH|macos|linux|android|bsd|windows|generic
yoink --gfx auto|kitty|iterm|blocks
yoink --no-spin               print and exit
yoink --json                  machine-readable
yoink --no-color              also honours NO_COLOR
yoink --no-cache              recompute cached values
yoink --bench                 per-module timings
yoink --list                  list modules
```

Tip: in your shell rc, use `yoink --no-spin` so the logo doesn't wait for a key.

Modules: `os host kernel uptime locale packages shell terminal de cpu gpu display memory swap disk battery ip`. `display` and `locale` are off by default.

## Config

`~/.config/yoink/config` (or `$XDG_CONFIG_HOME/yoink/config`) uses the same keys as the long flags:

```
modules = os,host,kernel,uptime,packages,shell,cpu,gpu,memory,disk,battery
logo = ~/Pictures/logo.png
spin = false
gfx = auto
```

## Platforms

| | status |
|---|---|
| macOS (Apple Silicon, Intel) | full |
| Linux (glibc, musl), WSL, Android/Termux | full |
| FreeBSD, OpenBSD, NetBSD | os, kernel, uptime, cpu, memory, disk, ip, packages |
| Windows | not yet |

## Install

```sh
brew install vqol/tap/yoink          # macOS / Linux (Homebrew)
yay -S yoink                         # Arch (AUR)
```

Or download a static binary for Linux (x86_64, aarch64) or macOS (arm64, x86_64) from the [releases page](https://github.com/vqol/yoink/releases).

## Build

```sh
make            # or: make release
make install    # PREFIX=/usr/local
```

Plain C11 with no dependencies. On macOS it links IOKit and CoreFoundation.

## License

MIT
