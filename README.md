# freegeneration: GPU Frame Generation for Windows & Linux

[![CI](https://github.com/mmunozaguilar/freegeneration/actions/workflows/ci.yml/badge.svg)](https://github.com/mmunozaguilar/freegeneration/actions/workflows/ci.yml) [![Release](https://img.shields.io/github/v/release/mmunozaguilar/freegeneration)](https://github.com/mmunozaguilar/freegeneration/releases) [![MIT License](https://img.shields.io/github/license/mmunozaguilar/freegeneration)](LICENSE)

**Language:** English | [Español](README.es.md)

A Lossless Scaling-style prototype: computes optical flow on the GPU and presents generated frames between real ones.
It does **not** read game memory or motion vectors, does **not** modify game files, and does **not** bypass anticheats.

On **Windows**, it always runs **outside** the game: it captures the window and draws above it on a click-through overlay.
On **Linux**, it also runs outside by default unless you explicitly enable [inside mode](#inside-vs-outside), which reduces latency. Even in external mode, some anticheats may reject overlay windows.

- **Windows (10 1903+ / 11 x64):** D3D11 + Windows Graphics Capture DLL (`BufferCount=2` with `ALLOW_TEARING`, immediate `Flush`, hybrid waitable timer + spin-tail, `1x`–`6x` multipliers, optional RCAS-only sharpening via `FG_SHARPEN`, MIT upscalers, and `F7` CSV benchmark recorder) with a native Win32 GUI (`freegeneration-gui.exe`), in-game `Insert` HUD with live GPU/tearing/HDR telemetry, system tray icon, per-game profiles, and global `Ctrl+Alt+S` hotkey.
- **Linux (Wayland):** standalone external process (`fuera`) for **KDE Plasma 6** (native, with `wl_surface_set_opaque_region` direct scanout, `wp_tearing_control_v1` low-latency support, `FG_GPU` Dual-GPU offload selector, client-area cropping, and MIT upscalers including integer scaling) with automatic **XDG Desktop Portal** (`ScreenCast` + `GlobalShortcuts`) fallback for **GNOME, Hyprland, and Sway**, plus an optional implicit Vulkan layer (`FG_Inside=1`, featuring a just-in-time FPS limiter + spin-tail, dynamic auto-cap `99.5% → 98%` based on display queue depth, automatic `VK_AMD_anti_lag` / `VK_KHR_present_wait`, `1x`–`6x` multipliers with `3x`–`6x` pipeline split, automatic Vulkan FP16 on `Median`/`Layers`, optional RCAS sharpening via `FG_SHARPEN`, `FG_Show_FPS` mini-pill, live HUD telemetry, `F7` / `freegeneration bench` CSV telemetry recorder, `VK_PRESENT_MODE_FIFO_RELAXED_KHR`, high-priority compute queue, and Gamescope/SteamOS support). For clean single-player games in external mode without MangoHud, the launcher automatically uses a lightweight **JIT-only FPS limiter** (`FREEGENERATION_CAP_ONLY=1`).

Both platforms share the same optical-flow shader (`fg.hlsl`).

## Table of Contents

- [Quick Start & Installation](#quick-start--installation)
  - [Linux](#linux-install)
  - [Windows](#windows-install)
- [Linux Commands Guide](#linux-commands-guide)
  - [Subcommands](#subcommands)
  - [Copy-Paste Examples](#copy-paste-examples)
  - [All `FG_*` Environment Variables](#all-fg_-environment-variables)
- [Graphical Interface Guide](#graphical-interface-guide)
  - [Linux UI (`freegeneration ventana`)](#linux-ui-freegeneration-ventana)
  - [Windows UI (`freegeneration-gui.exe`)](#windows-ui-freegeneration-guiexe)
- [Tips & Troubleshooting](#tips--troubleshooting)
- [Technical Architecture, Benchmarks & Known Limits](#technical-architecture-benchmarks--known-limits)
- [License](#license)

---

## Quick Start & Installation

### Linux (install)

#### Option A: AppImage (portable)

Download `freegeneration-x86_64.AppImage` from the [latest release](https://github.com/mmunozaguilar/freegeneration/releases/latest), make it executable and open it. Or build it yourself (`dist/freegeneration-x86_64.AppImage`, requires `appimagetool`):

```bash
bash linux/build-appimage.sh
```

| Flag | What it does |
|---|---|
| *(no arguments)* | Syncs the engine into `~/.local` (needed for KWin capture and the Vulkan layer) and opens the settings window. |
| `--instalar` | Installs or updates the engine, `Ctrl+Alt+S` shortcut, desktop entries, and Vulkan layer in `~/.local`. |
| `--quitar` | Uninstalls the engine from `~/.local` while keeping your game profiles in `~/.config/freegeneration`. |
| `--solo-ventana` | Opens the settings window without modifying `~/.local`. |
| `--help` / `-h` | Prints AppImage usage help. |
| *`<other args>`* | Forwarded directly to `~/.local/bin/freegeneration` (e.g. `%command%` or `FG_Multiplier=3`). |

#### Option B: Arch Linux / CachyOS (`PKGBUILD`)

Install as a system package (`/usr/bin/freegeneration`, `/usr/lib/freegeneration/`, and `/usr/share/vulkan/implicit_layer.d/`) using [`packaging/aur/PKGBUILD`](packaging/aur/PKGBUILD):

```bash
mkdir -p /tmp/freegeneration-aur && cp packaging/aur/PKGBUILD /tmp/freegeneration-aur/
cd /tmp/freegeneration-aur && makepkg -si
```

Optional dependencies (`optdepends`): `python-pyqt6` and `qt6-declarative` (settings UI), `mangohud` (auto FPS cap + on-screen counter), `gamescope` (micro-compositor + HDR), `kscreen` (automatic FreeSync toggling on KDE Plasma), and `libnotify` (desktop notifications).

#### Option C: Build from source (no `sudo`)

Requires `cmake`, a C++ compiler, `glslang`, and development headers for Vulkan, Wayland, PipeWire, and D-Bus (`dbus-1`). For the settings window you also need PyQt6 with QtQuick (`python-pyqt6` and `qt6-declarative` on Arch/CachyOS).

```fish
fish linux/instalar.fish
```

To uninstall everything built from source:

```fish
fish linux/instalar.fish quitar
```

> **Note:** KWin only grants window capture to applications registered in a `.desktop` file. Both the source installer and AppImage create the required entries in `~/.local/share/`.

### Windows (install)

#### Option A: Native installer (`freegeneration-setup-x64.exe`)

No administrator privileges (no UAC) are required. It installs to `%LOCALAPPDATA%\freegeneration` and adds Start Menu shortcuts (`freegeneration`, `freegeneration consola (2x)`, `freegeneration consola (3x)`, and `Desinstalar freegeneration`).

| Command | What it does |
|---|---|
| `freegeneration-setup-x64.exe` | Interactive GUI installer dialog. |
| `freegeneration-setup-x64.exe /S` | Silent install to `%LOCALAPPDATA%\freegeneration`. |
| `freegeneration-setup-x64.exe /U` | Interactive uninstall (also triggered automatically when run as `desinstalar.exe`). |
| `freegeneration-setup-x64.exe /U /S` | Silent uninstall. |

**Getting started:**

1. Download the installer from the [latest release](https://github.com/mmunozaguilar/freegeneration/releases/latest) and open it. The program is not signed, so Windows SmartScreen will warn: *More info* → *Run anyway*, only if you got it from this repository's official page.
2. Set the game to **borderless window** (exclusive fullscreen cannot be captured).
3. With the game in front, press **`Ctrl+Alt+S`**. `Insert` opens the in-game menu.
4. Change anything in that menu: a profile is created for that game, and next time it turns on by itself.

#### Option B: Portable ZIP

Extract `dist/freegeneration-windows-x64.zip` anywhere and launch `freegeneration-gui.exe` (or `host.exe 2 0.5`).

#### Option C: Build from source

- **MSVC (Windows 10 1903+ / 11, Visual Studio 2022 + Windows 11 SDK):**
  ```powershell
  cmake -S . -B build -A x64
  cmake --build build --config Release
  build\Release\freegeneration-gui.exe
  ```
- **Cross-compile from Linux (`mingw-w64`):** builds both `dist/freegeneration-setup-x64.exe` and `dist/freegeneration-windows-x64.zip`:
  ```bash
  bash windows/build-installer.sh
  ```

### Updating

When the settings window opens (on Windows, the app), it asks GitHub for the latest release, and nothing else is sent. If there is a newer one, an **Update** button appears: it downloads it, checks its SHA-256 against the release's `SHA256SUMS.txt`, installs it and reopens the window. Your profiles are kept. Nothing is downloaded until you press it, and on Linux you must close the game first.

The checksum catches a damaged download; it is not a signature. The portable ZIP opens the releases page instead, and distribution packages (`PKGBUILD`) and copies built without git tags never check. Versions up to v0.6.0 do not have this button: install the next one by hand.

---

## Shift+F3 frame counter

Press **Shift+F3** to cycle through output FPS, input and output, timing, graph, technical details on Linux and hidden. The selection lasts for the session. Set `FG_SHOW_FPS=1` to start compact. Linux also accepts `freegeneration fps`. Plasma uses the optional KF6 GlobalAccel helper while the overlay is visible. Other desktops depend on the shortcuts portal. The Vulkan layer uses the F7 input path.

Timing shows mean input frame duration and 1% low FPS, derived from the slowest 1% of input intervals over up to 10 seconds (100–4096 samples). The Linux graph shows two seconds of input and output intervals, with mean and peak layers and orange dots above 1.5 times the median (minimum threshold 16 ms). The detailed view includes device, memory and available presentation metrics. Linux builds require Cairo development headers. Windows retains the 48-sample graph. Output counts submissions unless Wayland presentation feedback is available.

## Linux Commands Guide

### Subcommands

| Command | Exact behavior |
|---|---|
| `freegeneration %command%` | Loads the game's profile from `~/.config/freegeneration/perfiles/`, applies any `FG_*` overrides from the command line, sets `DISABLE_LSFGVK=1` so `lsfg-vk` won't collide, configures MangoHud/FPS cap, spawns `fuera` (unless `FG_Inside=solo`), and launches the game. Outside mode activates ~2 s after the game window takes focus; inside mode starts from the first frame. |
| `freegeneration ventana` | Launches the PyQt6/QtQuick settings window (`ventana.py`). |
| `freegeneration hud [--in-game]` | Toggles the compact floating HUD overlay (`ventana.py --hud`, mouse + keyboard, works both inside and outside games; bound to `Ctrl+Alt+O` on KDE/Portal). With `--in-game` (or without GUI/PyQt6), toggles the Vulkan compute HUD inside `FG_Inside=1` games (`~/.cache/freegeneration/hud-toggle`). |
| `freegeneration bench [--last]` | Starts or stops per-frame telemetry recording in the running game (also triggered with **`F7`**), writing a CSV + summary (`1% / 0.1% low`, `p99`, pacing `jitter`, `GPU ms`, `e2e ms`) to `~/.cache/freegeneration/bench/` (or `FG_BENCH_DIR`). With `--last`, prints the most recent summary. |
| `freegeneration gpus` | Lists detected Vulkan GPUs (index, type, and name) for use with `FG_GPU` in external mode (*Dual-GPU offload*). |
| `freegeneration vigia [--stop \| --status]` | Watches in the background (every 2 s) for games with a saved profile in `~/.config/freegeneration/perfiles/` (excluding `FG_Inside=1` and `FG_Auto=0`) and automatically starts `fuera` without editing Steam launch options. |
| `freegeneration video [program…]` | Launches a video player (`mpv`, browser, etc.) in **24 fps video / anime mode** (`FG_VIDEO=1`, `FG_SMOOTH=1`, `FG_LOW_LATENCY=0`, and `FG_ADAPTIVE=2` if no multiplier is set). |
| `freegeneration freesync` | Toggles automatic FreeSync disabling on KDE Plasma (`kscreen-doctor`) while interpolating. Off by default. If power fails mid-session, FreeSync is restored on the next launch. |
| `freegeneration anticheat <dir> <id>` | Internal check used by the UI: scans `<dir>` for known anticheat filenames (EasyAntiCheat, BattlEye, GameGuard, EQU8, XIGNCODE, PunkBuster, etc.) and checks Steam IDs for CS2 (`730`), TF2 (`440`), Dota 2 (`570`), and Overwatch 2 (`2357570`). Prints `anticheat`, `limpio`, or `desconocido`. |
| `FG_X=val … freegeneration` | Updates only those settings live (even while a game is running). `FG_Flow_Scale` briefly resets interpolation; `FG_FreeSync` takes effect on the next activation. |
| `freegeneration` *(no args)* | Prints the help text and the currently active `FG_*` values. |
| `freegeneration <N> [program…]` | Shorthand for `FG_Multiplier=N [program…]` (`1`–`6`, e.g. `freegeneration 3 %command%`). |
| `freegeneration --help` / `-h` | Prints all supported `FG_*` flags and defaults. |

**Refresh rate (Hz) auto-detection order:** `kscreen-doctor -j` → `GAMESCOPE_REFRESH` → `wlr-randr` → `xrandr --current` → `/sys/class/drm/*/modes` → fallback `60 Hz`.

### Copy-Paste Examples

**Steam (generic, managed from the settings UI):**
```text
~/.local/bin/freegeneration %command%
```
*(If installed via Arch/CachyOS `PKGBUILD`, you can use `freegeneration %command%`.)*

**Steam with MangoHud and explicit 2x multiplier:**
```text
MANGOHUD=1 FG_Multiplier=2 ~/.local/bin/freegeneration %command%
```

**Steam in inside mode (single-player only, lower latency):**
```text
FG_Inside=1 FG_Multiplier=2 ~/.local/bin/freegeneration %command%
```

**Heroic Games Launcher:**
Game Settings → Advanced → **Wrapper**:
```text
~/.local/bin/freegeneration
```

**Lutris:**
Game Configure → System options → **Command prefix**:
```text
~/.local/bin/freegeneration
```

**Emulators (Cemu, Ryujinx, Eden, Dolphin, RPCS3, PCSX2, RetroArch):**
```bash
~/.local/bin/freegeneration ryujinx
~/.local/bin/freegeneration cemu
~/.local/bin/freegeneration dolphin-emu
```

**Gamescope (e.g. 1440p at 120 Hz):**
```bash
~/.local/bin/freegeneration gamescope -W 2560 -H 1440 -r 120 -f -- %command%
```

**Dual-GPU offload in external mode (list GPUs and offload interpolation):**
```bash
freegeneration gpus
FG_GPU=igpu ~/.local/bin/freegeneration %command%
FG_GPU=secundaria ~/.local/bin/freegeneration %command%
```

**Record CSV telemetry in-game (`F7` or terminal) and inspect summary:**
```bash
freegeneration bench        # start / stop recording (or press F7 in-game)
freegeneration bench --last # show 1%/0.1% low, p99, jitter, GPU ms & e2e ms
```

**Live changes from a terminal while a game is open:**
```bash
FG_Multiplier=3 freegeneration
FG_Performance=1 freegeneration
FG_Smooth=1 freegeneration
FG_Low_Latency=1 freegeneration
FG_Extrapolate=1 freegeneration
FG_Sharpen=0.4 freegeneration
FG_Scale=entero freegeneration
freegeneration # inspect current settings
```

**Side-by-side video quality test** (left = original, right = interpolated):
```fish
fish probar.fish video.mp4 2
```

### All `FG_*` Environment Variables

Variables are case-insensitive (aliases `FG_PERFORMANCE_MODE` / `FG_PERF` → `FG_PERFORMANCE`, and `FG_ADAPTIVE_FG` → `FG_ADAPTIVE` are also accepted). Invalid values print a warning and fall back to the default without blocking game launch.

| Variable | Values (default) | Platform / When | What it does |
|---|---|---|---|
| `FG_Multiplier` | `1`–`6` (`2`) | Linux & Windows · live | Frames shown per real game frame. `1` = pass-through (no generation). In `3x`–`6x` (Vulkan layer), split submission delivers the first generated frame without waiting for the rest. |
| `FG_BALANCE` | `0`–`2` (`0`) | Linux and Windows · per game | 0 manual. 1 enables Performance based on resolution, frame rate and multiplier. 2 forces Performance and caps flow resolution at 37.5% per axis. Leaving power saving restores the requested detail. Power savings have not been measured. |
| `FG_Performance` | `0` or `1` (`0`) | Linux & Windows · live | Saves ~20% GPU time in 2x with a small quality trade-off (see benchmarks below). |
| `FG_Flow_Scale` | `0.25`–`1` (`0.5`) | Linux & Windows · live | Resolution scale for optical flow search. Changing it live briefly resets interpolation. |
| `FG_UI_Threshold` | `0`–`1` (`0.5`) | Linux & Windows · live | HUD protection strength: `0` = none, `1` = maximum. Raise if static HUD elements shimmer. |
| `FG_Adaptive` | `0`, `1`, or `2` (`0`) | Linux & Windows · live | `0` = fixed multiplier (auto-capped in Linux inside mode at `99.5%` of Hz, dropping to `98%` while display queue builds up). `1` = auto integer multiplier (`1x` to `6x`) to approach `FG_Target_FPS` without exceeding it. `2` = *Fill mode*: game runs uncapped and only missing frames are generated up to ~98% of Hz. |
| `FG_Target_FPS` | `auto` or `0`–`1000` (`auto`) | Linux & Windows · live | Target FPS for `FG_Adaptive=1` or `2`. `auto` = monitor refresh rate. |
| `FG_Smooth` | `0` or `1` (`0`) | Linux & Windows · live | Buffers half a frame extra for even frame pacing and shorter stutters, at the cost of extra latency (see [Smooth mode](#smooth-mode)). Automatically disabled and locked while `FG_Extrapolate=1`. |
| `FG_Low_Latency` | `0` or `1` (`0`) | Linux & Windows · live | Low-latency mode: releases the real frame earlier (`0.65×` step inside/outside Linux, `0.67×` on Windows but never under one refresh; ~2.7–2.9 ms less retention at 60→120 FPS) and enables shorter queues / tearing (`minImageCount=2` + `wp_tearing_control_v1` + `IMMEDIATE` in Linux outside mode; `BufferCount=2` + `ALLOW_TEARING` on Windows). Ideal with VRR/FreeSync; with `FG_Smooth=1` or `FG_Extrapolate=1` it no longer releases the real frame early, but queue reduction and tearing stay active. |
| `FG_Extrapolate` | `0` or `1` (`0`) | Linux & Windows · live | **Experimental extrapolation (`t > 1`):** presents the real frame immediately and projects forward without waiting for the next game frame. Lowest possible latency, at the cost of noticeably more edge/disocclusion artifacts during fast turns than standard interpolation. Automatically disables/locks `FG_Smooth` and takes priority over `FG_Low_Latency`. Ignored on Linux outside the game with `FG_Adaptive=2`. |
| `FG_Sharpen` | `0`–`1` (`0`) | Linux & Windows · live | Optional RCAS sharpening (`0` = off, zero GPU/VRAM cost). Supports SDR, HDR10 PQ, and scRGB (`Rcas.comp` before the HUD in Linux inside mode; lightweight RCAS-only D3D11 pass on Windows, also adjusting Lanczos3 scaler sharpness when active). Accepts `.` or `,` decimal separator. With external FSR 1, positive values override the existing RCAS strength (values `<= 0.01` skip the RCAS pass in FSR 1). |
| `FG_Scale` | `no`, `rapido`, `calidad`/`fgnet`, `maximo`/`hibrido`, `entero`/`4`, `anime`/`2d`/`5` (`no`) | Linux (outside) & Windows · live | Upscales a smaller borderless window to fill the screen: `rapido` = FSR 1 (Linux) / Lanczos3+RCAS (Windows); `calidad` = **FGNet v2** (4-pass FP16 CNN, MIT); `hibrido` = **FGHíbrido** (FGNet v2 + temporal **FGTemp** reusing motion flow & HUD mask on real frames, MIT); `entero` (`4` / `integer`) = **Integer Scaling** for pixel art (largest integer factor `k ≥ 2` centered with nearest/point filtering and clean black bars, zero extra shader passes; if `k < 2`, keeps `1×` without blurring); `anime` (`5` / `2d`) = dedicated upscaler for anime, 2D art, and cel-shading (crisp line art and flat fills without halos). Ignored with `FG_Inside=1`. |
| `FG_Aspect` | `mantener`/`0`, `llenar`/`1`, `estirar`/`2` (`mantener`) | Linux (outside) & Windows · live | Aspect ratio mode when upscaling with `FG_Scale > 0`: `mantener`/`keep` (preserve aspect with black bars), `llenar`/`fill` (fill screen by cropping overflow), or `estirar`/`stretch` (stretch to full screen). |
| `FG_Cursor_Scale` | `0` or `1` (`1`) | Linux (outside) · when scaling | With `FG_Scale > 0`, embeds and scales the mouse cursor together with the captured frame so pointer coordinates match the scaled image. |
| `FG_Video` | `0` or `1` (`0`) | Linux & Windows · live | **24 fps video / anime mode:** prioritizes smooth, steady pacing for 23.976 / 24 / 25 / 29.97 / 30 fps content (SVP-style), reducing judder and disabling low-latency frame shortening. On Linux, also available via `freegeneration video`. |
| `FG_Inside` | `0`, `1`, or `solo` (`0`) | Linux · launch only | `0` = external mode (default). `1` = Vulkan layer inside the game (lower latency, falls back to external after 10 s if unsupported). `solo` = inside only, never falls back (for games with their own launcher). **Do not use `1`/`solo` in online games with anticheat.** |
| `FG_GPU` | `auto`, `igpu`, `secundaria`, `N`, or `name` (`auto`) | Linux (outside) · launch only | Selects the Vulkan GPU that computes optical flow and generated frames in external mode (*Dual-GPU offload*). Accepts `auto`, `igpu`/`integrada`, `secundaria`/`secondary`/`offload`, index `N`, or device-name substring. Run `freegeneration gpus` to list detected GPUs. |
| `FG_FPS_Limit` | `auto` or `0`–`1000` (`auto`) | Linux · launch only (outside)* | Caps real game FPS (excluding generated frames); overrides MangoHud's `fps_limit`. In external mode without MangoHud, **clean games** (no anticheat and not `desconocido`) automatically use the lightweight **JIT-only limiter** (`FREEGENERATION_CAP_ONLY=1`); otherwise it safely falls back to MangoHud (`no_display,fps_limit=...`). |
| `FG_MangoHud` | `0` or `1` (`0`) | Linux · launch only | `1` = enables `MANGOHUD=1` automatically. MangoHud only counts the game's own frames; see `FG_Show_FPS`. |
| `FG_FreeSync` | `0` or `1` *(unset)* | Linux · next toggle | `0` = disable FreeSync while interpolating, `1` = leave untouched. When unset, follows `freegeneration freesync`. |
| `FG_Show_FPS` | `0` or `1` (`1` with MangoHud, else `0`) | Linux · live | `1` = draws the FPS reaching the monitor (generated frames included) in the top-right corner, without MangoHud `exec=`. Works both **outside** (`fuera`) and **inside** (`FG_Inside=1`, compact HDR/4K-aware mini-pill in `hud.comp`, `< 0.01 ms`, zero cost when off). |
| `FG_Log` | `0` or `1` (`0`) | Linux · live | Writes per-second performance stats to `journalctl --user`. |
| `FG_BENCH_DIR` | path *(optional)* | Linux & Windows · on record | Output directory for the CSV telemetry recorder (`F7` or `freegeneration bench`). Defaults to `~/.cache/freegeneration/bench/` on Linux and `%LOCALAPPDATA%\freegeneration\bench\` on Windows. |
| `FG_HDR` | `0` or `1` *(auto-detect)* | Windows · launch only | Optional scRGB HDR override: `0` = force SDR, `1` = force HDR if monitor/capture support it. |

*\*In `FG_Inside=1` and `FREEGENERATION_CAP_ONLY=1`, changing `FG_FPS_Limit` updates the live JIT limiter without restarting the game. On Windows and Linux, **live** settings apply immediately; **launch-only** settings (`FG_Inside`, `FG_GPU`, `FG_MangoHud`, `FG_HDR`, and external MangoHud `FG_FPS_Limit`) take effect only after reopening the game.*

On **Windows**, `FG_*` variables can be set in the environment before launching `host.exe` (e.g. `set FG_Multiplier=3 && host.exe 2 0.5`), or changed live via `freegeneration-gui.exe` / the DLL API.

> **LSFG options intentionally omitted:** manual fp16 toggle (Vulkan automatically uses FP16 on `Median`/`Layers` when `shaderFloat16` is supported, falling back to FP32 otherwise), algorithm version selection, custom DLL/shaders, and flags that override game presentation (`PACING_MODE`, `OVERRIDE_PRESENT_MODE`, `DEDICATED_PRESENT`, `GPU_HEADROOM`). `TARGET_CAP` is handled automatically by MangoHud or the Vulkan layer.

---

## Graphical Interface Guide

### Linux UI (`freegeneration ventana`)

![Linux Settings UI](docs/linux-ui.png)

Open **"freegeneration"** from your application menu or run `freegeneration ventana`. Press **F11** to toggle fullscreen (`Escape` exits fullscreen).

- **Game discovery & profiles:** automatically reads (read-only) installed games from **Steam** (`libraryfolders.vdf`, `appmanifest_*.acf`, `localconfig.vdf`, `shortcuts.vdf`), **Heroic** (GOG, Legendary/Epic, Nile, sideload), **Lutris** (`pga.db`), and **emulators in `PATH`** (`cemu`, `ryujinx`, `eden`, `citron`, `yuzu`, `dolphin-emu`, `retroarch`, `rpcs3`, `pcsx2-qt`). Profiles are saved automatically as plain text in `~/.config/freegeneration/perfiles/` and apply live if the game is currently running. Launch-line `FG_*` variables always override the profile.
- **Top strip header:** diagonal frame strips visualize real game frames (white/ink) vs generated frames (accent color), dynamically themed from each game's artwork. Shows the live status badge (`Abierto: … en pantalla`) when the selected game is active, plus the calculated line (`El juego dibuja X, usted ve Y`).
- **Main controls:**
  - **Multipliers (`1x` to `6x`, `Auto`):** choose fixed multiplier or adaptive mode (`FG_Adaptive`).
  - **Límite del juego (`FG_FPS_LIMIT`):** `−` / `+` input or `Automático` / `Sin límite`.
  - **Gastar menos GPU (`FG_PERFORMANCE`):** performance mode toggle.
  - **Suavizar (más retraso) (`FG_SMOOTH`):** even frame pacing toggle.
  - **Dentro del juego (`FG_INSIDE`):** switches between external and Vulkan layer modes, displaying an automatic anticheat warning if detected.
- **«Más ajustes» drawer:**
  - **Detalle del movimiento (`FG_FLOW_SCALE`):** 25%–100% slider.
  - **Protección del HUD (`FG_UI_THRESHOLD`):** 0%–100% slider.
  - **Nitidez (RCAS) (`FG_SHARPEN`):** 0%–100% slider (step `0.05`). Available in both modes.
  - **Fps que busca Auto (`FG_TARGET_FPS`)** & **Generar solo los que falten (`FG_ADAPTIVE=2`)**: target FPS and fill mode toggle (enabled when `Auto` is selected).
  - **Agrandar hasta llenar la pantalla (`FG_SCALE`):** `No`, `Rápido` (FSR 1), `Calidad` (FGNet v2, MIT), `Híbrido` (FGNet v2 + FGTemp temporal, MIT), `Entero` (Integer Scaling for pixel art), or `Anime` (2D / cel-shading). Includes **Relación de aspecto (`FG_ASPECT`):** `Mantener`, `Llenar`, or `Estirar`, and **Cursor escalado (`FG_CURSOR_SCALE`)** to scale the mouse cursor along with the image. External mode only.
  - **GPU para calcular (`FG_GPU`):** Dual-GPU offload selector for external mode (`auto`, `secundaria`, `igpu`, or detected GPU via `fuera --gpus`; disabled under `FG_Inside=1`, takes effect on game launch).
  - **Baja latencia (VRR) (`FG_LOW_LATENCY`):** releases the real frame earlier and requests tearing/shorter queues in external mode (`wp_tearing_control_v1`); recommended for VRR/FreeSync displays.
  - **Extrapolación (experimental) (`FG_EXTRAPOLATE`):** shows the real frame immediately and projects forward (`t > 1`) for minimum latency, with a clear warning about extra edge/disocclusion artifacts on fast turns. Automatically disables and locks `Suavizar` (`FG_SMOOTH`).
  - **Modo vídeo / anime 24 fps (`FG_VIDEO`):** prioritizes steady pacing for 23.976/24/25/30 fps video and anime.
  - **Auto-vigía (`freegeneration vigia`):** toggle to start or stop the background watcher that automatically activates external mode for games with saved profiles without editing Steam launch options.
  - **Pantalla para calcular Hz:** shown when more than one display is connected, letting you pick which monitor's refresh rate drives the displayed FPS calculations.
  - **Abrir con MangoHud (`FG_MANGOHUD`)** and **Apagar FreeSync al interpolar (`FG_FREESYNC`, outside only)**.
  - **Ver FPS en pantalla (`FG_SHOW_FPS`):** on-screen FPS, generated frames included; works both inside and outside mode (no MangoHud `exec=`).
  - **Guardar registro (`FG_LOG`):** logging, for troubleshooting.
  - **Copiar línea para Steam** and **Valores de serie** (deletes the game's saved profile).

### Windows UI (`freegeneration-gui.exe`)

![Windows Settings UI](docs/windows-ui.png)

A zero-dependency native Win32 DPI-aware app that sits in the system tray and saves settings in `%LOCALAPPDATA%\freegeneration\config.ini` under `[freegeneration]` (global defaults), `[profiles]`, and `[profile:<game.exe>]`.

- **Status badge & main button:** shows current state (`En espera · Pulse Ctrl+Alt+S sobre el juego` or, while running, the game and whether it uses `Su perfil` or `Global`); failures are explained there too. If another program owns `Ctrl+Alt+S`, the shortcut becomes `Ctrl+Alt+G`. Next to it, a manual **Activar / Desactivar (`Ctrl+Alt+S`)** toggle.
- **Per-game profiles:** dropdown selector with **`Global (por defecto)`** and each added `.exe`. The profile is picked automatically from the focused `.exe` name; games without one use `Global`. A profile is created by changing anything in the `Insert` menu, with **`+ Este juego`** (while the game is running), or with **`+ Añadir…`** to browse for the executable; **`Quitar`** deletes the selected one.
- **Modo (`FG_ADAPTIVE`):** `Fijo (multiplicador)`, `Adaptativo (entero, 1x a 6x)`, or `Rellenar hasta Hz objetivo`.
- **Multiplicador (`FG_MULTIPLIER`):** `1x (solo pasar)` to `6x` (active in Fixed mode).
- **Objetivo FPS (`FG_TARGET_FPS`):** `auto` or a numeric FPS target (active in Adaptive/Fill modes).
- **Flow Scale (`FG_FLOW_SCALE`):** slider from `0.25` to `1.00` (default `0.50`).
- **Protección HUD (`FG_UI_THRESHOLD`):** slider from `0.00` to `1.00` (default `0.50`).
- **Nitidez RCAS (`FG_SHARPEN`):** slider from `0%` to `100%` in `10%` steps (default `0%`, zero cost when off).
- **Escalado (`FG_SCALE`):** `No (tamaño nativo)`, `Rápido (Lanczos3 + RCAS)`, `Calidad (FGNet v2)`, `Híbrido (FGNet v2 + temporal)`, `Entero (pixel art)`, or `Anime (2D / cel-shading)`.
- **Relación de aspecto (`FG_ASPECT`):** `Mantener (barras)`, `Llenar (recortar)`, or `Estirar` (enabled when `FG_SCALE > 0`).
- **Checkboxes:**
  - `Forzar rendimiento` (`FG_PERFORMANCE`)
  - `Suavizar ritmo de salida (FG_Smooth)` (`FG_SMOOTH`, automatically disabled/locked when `Extrapolar` is checked)
  - `Baja latencia (VRR)` (`FG_LOW_LATENCY`)
  - `Extrapolar (exp.)` (`FG_EXTRAPOLATE`)
  - `Modo vídeo 24 fps (FG_VIDEO)` (`FG_VIDEO`)
  - `Auto-activar este perfil al enfocar el juego` (`AutoActivate` per `.exe`)
  - `Activar automáticamente en juegos con perfil` (`AutoEnable` global, triggers after ~1.5 s of focus)
  - `Ocultar a la bandeja al cerrar/minimizar` (`HideOnClose`)
- **System tray icon & menu:** double-click/left-click restores the window; right-click opens `Mostrar/Ocultar ventana`, `Activar/Desactivar (Ctrl+Alt+S)`, `Menú dentro del juego (Insert)`, and `Salir`.
- **Console host & DLL API:** `host.exe 2 0.5` remains available for headless/CLI testing. Custom loaders can bind `freegeneration.dll` directly:

| Function | Description |
|---|---|
| `HRESULT Init()` | Hooks the active foreground window (`S_FALSE` if already running). Can be called again after a game closes. |
| `void SetMultiplier(int)` | `1`–`6` output frames per real frame (default `2`). |
| `void SetFlowScale(float)` | Optical flow scale `0.25`–`1.0` (default `0.5`). |
| `void SetPerformance(int)` / `SetUiThreshold(float)` / `SetAdaptive(int)` / `SetTargetFps(int)` / `SetSmooth(int)` / `SetScale(int)` / `SetAspect(int)` / `SetVideo(int)` / `SetPaused(int)` / `ToggleHud()` | Live updates, pause/resume, and HUD toggle from the GUI or a custom host. |
| `void fgSetLowLatency(int)` / `int fgGetLowLatency()` / `void fgSetExtrapolate(int)` / `int fgGetExtrapolate()` / `void fgSetSharpen(float)` / `float fgGetSharpen()` | Live getters/setters for low-latency mode (`FG_LOW_LATENCY`), experimental extrapolation (`FG_EXTRAPOLATE`), and RCAS sharpening (`FG_SHARPEN`, 20 DLL exports total). |
| `void GetStats(int*, float*, float*, int*)` / `GetSettings(...)` | Active flag, real FPS, output FPS, current multiplier, and live settings snapshot. |
| `void fgSetProfileLabel(const wchar_t*)` / `int fgIsRunning()` / `int fgHudKeyOk()` | `Insert` menu title, whether the engine is still alive, and whether the `Insert` key is free. |
| `void Shutdown()` | Removes the overlay and releases all resources. Call before `FreeLibrary`. |

### In-Game HUD Menu (`Insert` / `Ctrl+Alt+O`, OptiScaler-style)

Adjust settings live without leaving the game — changes take effect immediately and are persisted to the active game profile:

- **Windows (`Insert`):** while frame generation is active on a game, pressing **`Insert`** opens a dark, compact Win32 HUD panel on top of the game (mouse + keyboard, `Insert` or `Esc` closes and returns focus to the game). The header shows live FPS and a compact telemetry line (`GPU X.Xms · Tearing/Cola · HDR/SDR`). Frame generation keeps running live behind the menu so you can compare `Pause / Resume`, `1x–6x`, `Fixed / Adaptive / Fill`, `Target FPS`, `Flow Scale`, `HUD Protection`, `Nitidez RCAS` (`0%–100%` in `10%` steps), `Scaling` (`No / Lanczos / FGNet / Híbrido / Entero / Anime`), `Aspect` (`Mantener / Llenar / Estirar`), `Performance`, `Smooth` (auto-disabled/locked when `Extrapolar` is active), `Baja latencia (VRR)`, `Extrapolar (exp.)`, and `Modo vídeo 24 fps` in real time. Pressing **`F7`** starts or stops the CSV telemetry recorder in `%LOCALAPPDATA%\freegeneration\bench\`. All changes sync automatically back to `freegeneration-gui.exe` and `config.ini`.
- **Linux — inside the game (`FG_Inside=1` → `Insert`):** a zero-dependency **100% Vulkan compute shader HUD** (`linux/hud.comp`, SDR / HDR10 PQ / scRGB aware, 0 GPU cost when hidden) drawn directly onto the game's presented frames — works even inside **Gamescope / SteamOS** and **GNOME** fullscreen. Open/close with **`Insert`** (via `dlopen` X11 in Proton/XWayland, optional `/dev/input` on native Wayland, or `freegeneration hud --in-game`), select with **↑ / ↓**, adjust with **← / → / Enter**, close with **`Insert` / `Esc`**. Pressing **`F7`** (or running `freegeneration bench`) starts or stops CSV telemetry recording in `~/.cache/freegeneration/bench/`. Includes live GPU telemetry + capability badges (`GPU 0.8ms | FP16 AL PW FR RCAS` or `FP32`), live toggles for `Estado`, `Multiplicador`, `Modo`, `Objetivo FPS`, `Rendimiento`, `Suavizar` (auto-disabled when activating `Extrapolar`), `Baja latencia`, `Extrapolar (exp)`, `Flujo (Flow Scale)`, `Proteccion HUD`, `Nitidez RCAS` (`OFF` / `10%–100%`), and `Log`. When the menu is closed and `FG_SHOW_FPS=1`, it draws a compact top-right FPS mini-pill (`90->180 FPS`, `180 FPS`, or `OFF`, `< 0.01 ms`, zero cost when off).
- **Linux · Medir y comparar**. Keep the settings window open and play the same scene with at least two presets for 10 valid samples each. The first sample after each change is discarded. Calibration picks the highest stable percentage, breaking ties by gaps, FPS and capture-to-presentation latency. Each configuration retains up to 60 samples for the session. Personalizado restores the last manual settings for the game.
- **External measurements**. The graph shows Wayland presentation intervals. Stable samples are within 0.5 FPS of the refresh rate with no gaps, drops or timeouts. Live samples expire after 2.5 seconds. GPU load requires a unique matching sysfs device.
- **Optional SDL2 controller**. With the panel focused, use LB/RB for tabs, up/down to navigate, left/right to adjust, A to activate and B to close. The game can still receive input.
- **Linux — floating HUD panel (`Ctrl+Alt+O` or `freegeneration hud`):** a compact, translucent mouse + keyboard overlay (`linux/hud.qml`) that works **both inside (`FG_Inside=1`) and outside (`fuera`)** games (Vulkan, Proton, OpenGL, emulators), with Pause/Resume, live FPS, all live `FG_*` controls (including `Nitidez (RCAS)`, `Baja latencia (VRR)`, `Extrapolación (experimental)`, `Modo vídeo / anime 24 fps`, `Anime` upscaling, `Relación de aspecto`, and `Cursor escalado` with tooltips), an `Auto-vigía` status/toggle indicator, FPS cap, MangoHud and inside/outside (clearly labeled as applied on next game launch), and a shortcut to open the full window.

---

## Tips & Troubleshooting

- **120 / 144 / 180 Hz monitors & VRR:**
  - When `FPS × M` divides your refresh rate cleanly (e.g. `90 × 2 = 180 Hz`, `60 × 2 = 120 Hz`, `45 × 4 = 180 Hz`), leave `FG_Smooth=0` for the lowest latency.
  - When it does **not** divide evenly (e.g. `80 × 2 = 160` on a fixed `180 Hz` panel, or `60 × 2 = 120` on `180 Hz`), enable **`FG_Smooth=1`** to eliminate sawtooth pacing.
  - Always cap base game FPS to `Hz ÷ M` so GPU headroom stays available for interpolation.
  - On **VRR / FreeSync** displays, try **`FG_Low_Latency=1`** (`Baja latencia (VRR)`) to release the real frame earlier and cut presentation queueing (`wp_tearing_control_v1` in Linux external mode, `BufferCount=2` + `ALLOW_TEARING` on Windows).
  - For minimum latency in latency-sensitive single-player titles, you can test **`FG_Extrapolate=1`** (`Extrapolación (experimental)`), which shows each real frame immediately without waiting for the next one — expect noticeably more disocclusion and edge artifacts during fast camera turns than with normal interpolation.
- **MangoHud integration & microstutter note:**
  - MangoHud's own counter only sees the game's frames. With `MANGOHUD=1` or `FG_MangoHud=1`, `freegeneration` draws the on-screen FPS reaching the monitor (generated frames included) in the top-right corner without MangoHud `exec=` (`FG_Show_FPS=0` turns it off). This works **both outside (`fuera`) and inside (`FG_Inside=1`)**.
  - On fixed-refresh monitors, stacking **MangoHud + outside mode (`fuera`)** can introduce slight **microstutter** from overlapping frame limiters/overlays. For clean single-player games without MangoHud enabled, the launcher automatically switches to the lightweight **JIT-only FPS limiter** (`FREEGENERATION_CAP_ONLY=1`); games flagged as `anticheat` or `desconocido` never load the layer and safely fall back to MangoHud (`no_display,fps_limit=...`).
  - In **inside mode (`FG_Inside=1`)**, `freegeneration` automatically passes `fps_limit=0` to MangoHud (so it doesn't accidentally cap generated frames; the original cap is preserved in `FREEGENERATION_CAP` and enforced by the Vulkan layer) and **automatically neutralizes `vsync=3`** in `MangoHud.conf` (common default in GOverlay/MangoJuice) to **`vsync=0`** (Adaptive / `FIFO_RELAXED`) to prevent hard FIFO stalls and extra latency — unless you explicitly set `vsync=` inside `MANGOHUD_CONFIG`.
- **FreeSync on KDE Plasma:**
  - With FreeSync active in **exclusive fullscreen**, KWin drops generated frames. Either run the game in **borderless windowed** mode, or run `freegeneration freesync` once to automatically disable FreeSync while interpolating and restore it on exit (even after a crash/power loss, on the next launch).
- **Anticheat (outside vs inside):**
  - Keep **outside mode (`FG_Inside=0`, default)** for online games. Enable **`FG_Inside=1`** only for single-player games.
  - The built-in detector checks known filenames and a few Steam IDs (CS2, TF2, Dota 2, Overwatch 2), so proprietary/unnamed anticheats may not be flagged. If `FG_Inside=1` warns about anticheat, switch back to `FG_Inside=0`.
- **Do not stack with `lsfg-vk`:** the Linux launcher exports `DISABLE_LSFGVK=1` automatically for that game.

---

## Technical Architecture, Benchmarks & Known Limits

<details>
<summary><strong>Click to expand pipeline details, measurements, and known limits</strong></summary>

### How it works (`fg.hlsl`)

1. **Capture:** On Linux, KWin / XDG Desktop Portal captures only the game window. On Windows, WGC (`CreateForWindow`) captures only the game window (Desktop Duplication would capture our own overlay and create a feedback loop).
2. **Optical flow:** Luminance pyramid with 8×8 blocks every 4 px: search, two Lucas-Kanade refinement steps, and 3×3 median filter. When nearby candidates fail to match, it tests 24 distant vectors from the previous level so thin lines don't inherit the background motion. Computed bidirectionally; mean block brightness shifts are largely ignored so fades aren't mistaken for motion.
3. **Frame generation:** Each pixel evaluates 11 candidate vectors (static, its own, and neighbors') weighted by cost. Forward/backward occlusion checks pull color from the valid frame to cut edge halos. Color sampling uses **Catmull-Rom** instead of bilinear to preserve sharpness. Scene cuts (simultaneous image + motion jump) show the nearest real frame instead of blending.
4. **Presentation:** Generated frames at `0, dt/M, …` and the real frame at `dt·(M−1)/M` using high-resolution timers.

### Project files

- `ajustes.h`: shared `FG_*` settings parser.
- `bench.h`: per-frame telemetry recorder (CSV + summary with `1% / 0.1% low`, `p99`, `jitter`, `GPU ms`, and `e2e ms`, toggled via `F7` or `freegeneration bench`, zero cost when idle and no I/O on the presentation thread).
- `dllmain.cpp`: Windows DLL API, overlay, pacing, client-rect cropping, GPU selection, and optional scRGB HDR.
- `capture.h`: Windows Graphics Capture integration.
- `interpolator.h` & `fg.hlsl`: D3D11 compute shader optical-flow interpolator.
- `windows/gui.cpp`, `windows/hud.h`, `windows/setup.cpp`, `windows/scaler.h`, `windows/fgnet_d3d11.h`, `windows/fgnet.hlsl`, `windows/fgtemp.hlsl`: Win32 GUI, in-game `Insert` HUD, installer/uninstaller, and Windows scalers (100% MIT).
- `host.cpp` & `test.cpp`: console loader and quality/GPU benchmark harness.
- `linux/fuera.cpp` & `linux/protocolos/`: Linux external capture, pacing, `wp_tearing_control_v1` / HDR Wayland protocols, Dual-GPU offload (`FG_GPU`), client-area cropping, integer scaling, and overlay process.
- `linux/layer.cpp`, `linux/hud_vk.h` & `linux/hud.comp`: optional implicit Vulkan layer (sleeps unless `FREEGENERATION=1`; leaves `~/.cache/freegeneration/dentro` while active so `fuera` stays off) and zero-dependency Vulkan compute HUD.
- `linux/interpolator_vk.h`: Vulkan port of `interpolator.h` (with automatic FP16 pipelines and `3x`–`6x` split recording).
- `linux/escala_vk.h` & `linux/escala/`: FSR 1 (AMD, MIT), **FGNet v2** (4-pass FP16 CNN, MIT), and **FGTemp** (temporal-spatial accumulator + RCAS, MIT).
- `linux/ventana.py`, `linux/ventana.qml` & `linux/hud.qml`: PyQt6/QtQuick settings UI and floating HUD.
- `linux/freegeneration`: launcher script (loads profiles, sets `FG_*`, writes `~/.cache/freegeneration/ajustes`).
- `linux/video.cpp`, `probar.fish`, `linux/prueba.sh`: video comparison and test scripts.

### Windows dependencies (all built-in system libraries)

| Library | Purpose |
|---|---|
| D3D11 (`d3d11`) | Textures, compute shaders, and WGC interop |
| DXGI (`dxgi`) | Flip swapchain, tearing, 1-frame queue, and GPU priority |
| D3DCompiler (`d3dcompiler_47.dll`) | Compiles embedded `fg.hlsl` at startup |
| WinRT (`runtimeobject`) | Windows Graphics Capture |
| DWM (`dwmapi`) | True window bounds without drop shadow |

*Note on WGC:* removing the yellow capture border requires Windows 11; capturing above 60 FPS on 24H2 requires [`MinUpdateInterval`](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession), which is set to 1 ms ([details](https://github.com/robmikh/Win32CaptureSample/issues/82)).

### Comparison vs LSFG 4 on Linux (2026-12-23)

RX 9070 XT, 2560×1440, 2x. LSFG is `lsfg-vk` (inside mode). Measured on a virtual display with synthetic scenes and video, not on a physical monitor with a commercial game.

- **GPU time per real frame (RX 9070 XT, 24 video frames):** freegeneration **0.77 ms** (was 1.37) and **0.59 ms** with `FG_Performance=1` (was 0.87). LSFG measured ~1.52 ms on an earlier scene where freegeneration took 1.50 ms. On iGPU: 55.4 → 27.3 ms and 31.9 → 21.0 ms.
  - Adding **distant search** added 0.04–0.12 ms on RX 9070 XT (median of 6 across 4 videos + 4 drawn scenes: 0.66–0.88 → 0.70–0.94 ms; with `FG_Performance=1`: 0.58–0.67 → 0.63–0.74 ms). On iGPU: +1.4% to +7%.
- **Thin edges** (drawn over photo, 1440p 2x, average of 5 motions), PSNR edge / rest: earlier 27.68 / 46.97 → 29.93 / 48.51 → now **31.86 / 51.16**, LSFG 26.15 / 43.32 (single run). Distant search boosted a crossing object from 24.81 to 31.94 dB on the edge. Real video unchanged (43.96 → 43.97).
- **Fast camera with thin foreground** (background 45–85 px/frame, 15 drawn scenes), PSNR edge / rest: earlier 21.41 / 40.65 → now **24.14 / 42.43**, LSFG 23.45 / 38.74 (wins 11 of 15). The `Layers` pass separates foreground and background; GPU time rose 0.70–0.94 → 0.81–1.15 ms (`FG_Performance=1`: 0.64–0.74 → 0.74–1.00 ms).
- **Fences & railings** (bars every 30–50 px, 6 drawn scenes, 2026-12-24), PSNR edge / rest: earlier 23.93 / 38.23 → now **29.51 / 44.39**, LSFG 21.28 / 34.92. Cost: +0.04 to +0.20 ms on RX 9070 XT. Since 2026-12-28 motion is also refined at half resolution, including under `FG_Performance=1`. On 6 other scenes of the same kind: normal 26.33 / 41.62 → 29.12 / 43.09; Performance 20.57 / 36.08 → 23.29 / 38.19.
- **Brightness changes** (16 drawn scenes), PSNR edge / rest: earlier 18.04 / 24.65 → now **21.72 / 28.59**, LSFG 17.92 / 26.21. Fades improved sharply (e.g. crossing fade-to-black: 20.89 → 33.41 dB vs LSFG 13.45). Sudden flashes (9/16) trigger scene-cut fallback just like LSFG. LSFG still leads on one real fading video (35.11 vs 38.14 dB; was 32.87). 19 real videos: 42.56 → 42.73 dB (LSFG 41.76). GPU time: 0.83–1.22 → 0.93–1.34 ms (`FG_Performance=1`: 0.70–1.03 → 0.79–1.13 ms).

**Added latency inside the game** (median ms until displayable on a simulated 180 Hz FreeSync monitor, measured before equal frame spacing):

| Case | LSFG | `FG_Inside=1` |
|---|---|---|
| 60 → 120 | **7.1–7.5** | 6.9–7.0 (now ~9.5 estimated after equal spacing) |
| 60 → 120, loaded GPU | **8.1** | 7.6–7.8 (now ~10 estimated) |
| 88 → 176 | 7.2–7.5 | **7.0–7.1** |
| 88 → 176, loaded GPU | 8.0 | **7.4** |
| 60 → 3x | 13.1–13.2 | **12.9** |
| 45 → 4x | **18.6** | 18.7 |

- **Motion deviation:** at 60 → 120, LSFG 33% vs freegeneration 0–3%; at 88 → 176, tie (3–4% vs 2–3%); at 3x/4x LSFG wins (0% vs 3–4%).
- **Equal spacing:** changed 60 → 120 from alternating 5.6/11.1 ms frames to steady pacing (~+2.8 ms estimated at 60 → 120, +0.7 ms at 80 → 160; negligible when `FPS × M ≈ Hz`).
- **Outside mode (180 Hz virtual KDE):** 11.1 ms steady-state at 60 → 120 and 90 → 180; 16.7 ms at 3x; 22–28 ms at 4x.

### Smooth mode (`FG_Smooth=1`)

RX 9070 XT, 720p, test app at 80 FPS and 2x. Frame-to-frame interval in ms (stddev / worst):

| Case | Inside (before) | Inside (now) | Inside, `FG_Smooth=1` | Outside | Outside, `FG_Smooth=1` |
|---|---|---|---|---|---|
| Steady | 0.94 / 7.41 | 0.09 / 6.48 | **0.01 / 6.28** | 1.84 / 11.13 | **0.00 / 5.56** |
| 7 ms stutter every 20 frames | 1.57 / 14.34 | 1.74 / 13.19 | **0.50 / 12.57** | 2.01 / 11.13 | **0.83–0.93 / 11.13** |
| 25 ms stutter every 20 frames | 4.31 / 32.24 | 4.79 / 32.15 | **2.94 / 29.01** | 3.84 / 27.82 | **1.62–2.11 / 22.26** |

- **Outside latency:** 16.7 → 22.3 ms at 80/90 FPS, 16.7 → 27.8 ms at 60 FPS, 27.8 → 38.9 ms at 45 FPS 4x. Inside adds ~6 ms estimated at 80 FPS.

**Image quality, 20 triplets (Longshot, 1080p)**, total PSNR / moving-region PSNR (wins 17/20):

| LSFG | Previous | Current |
|---|---|---|
| 40.14 / 31.93 | 41.32 / 33.83 | **41.45 / 33.88** |

**Static HUD with fast camera** (drawn text, health bar, ring, reticle, translucent panel; background 24–110 px/frame), PSNR HUD / rest:

| Case | LSFG | Before | Now |
|---|---|---|---|
| 8 tuning scenes | 34.66 / 38.87 | 30.23 / 43.24 | **35.53 / 43.63** |
| 6 held-out scenes | 40.51 / 41.83 | 39.80 / **48.57** | **41.49** / 48.45 |

**Static HUD with normal camera** (simulated overlay on video), PSNR HUD / rest (wins 9/12 vs LSFG):

| Case | LSFG (HUD-protected) | Default | `FG_Performance=1` |
|---|---|---|---|
| Background 40 px/frame | **44.59** / 45.76 | 44.22 / **49.93** | 44.22 / 49.27 |
| Background 12 px/frame | 50.95 / 53.36 | **51.54** / **58.34** | 52.09 / 57.73 |
| HrlCastle | 37.48 / **40.22** | **37.71** / 40.05 | 37.74 / 40.04 |
| Kokiri | 53.11 / 46.41 | **53.41** / **46.50** | 53.40 / 46.35 |
| FinalBattle | 48.44 / 41.43 | **49.24** / **41.68** | 49.11 / 41.66 |
| SageRoom | **56.37** / 46.28 | 56.15 / **47.22** | 55.90 / 47.33 |

### Real monitor measurements (Linux, 2026-12-22, pre-updates)

2560×1440 at 180 Hz, `vkcube` in Gamescope (~317 MB VRAM):

| Case | Output FPS | Interval | Capture-to-screen |
|---|---|---|---|
| Borderless, 90 → 2x | 180 | 5.56 ±0.00 ms | 19.8 ms |
| Borderless, 60 → 2x | 120 | 8.33 ±2.78 ms (120 doesn't divide 180) | 21.8 ms |
| Borderless, 45 → 4x | 180 | ±0.00 ms after 1 s | 37–42 ms |
| Fullscreen + FreeSync, 60 & 90 → 2x | 60 & 90 (**not interpolating**) | — | 13.9 & 17.5 ms |
| Fullscreen, no FreeSync, 90 → 2x | 180 | 5.56 ±0.00 ms | 19.4–23.3 ms |
| Fullscreen, no FreeSync, 60 → 2x | 120–121 | ±2.87–2.96 ms | 18.3–18.8 ms |

**Catmull-Rom vs bilinear** (720p, 4 clips, 59 frames each):

| Clip | PSNR bilinear → Catmull-Rom | Sharpness vs real |
|---|---|---|
| HrlCastle | 29.40 → 29.33 dB | 88 → 94% |
| Kokiri | 39.40 → 39.34 dB | 82 → 90% |
| FinalBattle | 39.20 → 39.05 dB | 79 → 91% |
| SageRoom | 46.32 → 47.83 dB | 92 → 98% |

### Windows measurements (1080p, RX 9070 XT, Wine + DXVK, 2026-12-22)

**Pacing** (synthetic 60/40 FPS capture with real overlay/present code):

| Case | Output FPS | Interval p1–p99 | Real-frame delay |
|---|---|---|---|
| 60 → 2x | 120.0 | 8.11–8.47 ms | 8.37 ms |
| 40 → 3x | 120.0 | 8.07–8.54 ms | 16.70 ms |
| 60 → 4x | 240.0 | 4.11–4.20 ms | 12.53 ms |

**GPU time per real frame in 2x:**

| `flowScale` | ms | Load at 60 FPS base | Validation PSNR |
|---|---|---|---|
| 1 | 2.59 | 15.6% | 40.96 dB |
| **0.5** | **1.30** | **7.8%** | **41.01 dB** |
| 0.35 | 1.05 | 6.3% | 40.84 dB |

Each extra frame (3x, 4x) adds ~0.5 ms.

**Quality vs Lossless Scaling** (its DLL, 100% flow, quality mode; total PSNR / moving PSNR / SSIM):

| Dataset | freegeneration (0.5) | Lossless |
|---|---|---|
| Real game, tuning (Longshot) | 39.22 / 32.49 / 0.9685 | 38.64 / 31.60 / 0.9691 |
| Real game, validation (Longshot) | 41.01 / 33.09 / 0.9864 | 40.34 / 32.08 / 0.9858 |
| Synthetic | 40.07 / 38.79 / 0.9810 | 36.72 / 35.29 / 0.9631 |

### Theoretical minimum latency (`dt·(M−1)/M`)

Interpolating requires the next frame, so the real frame waits:

| Base FPS | 2x | 3x | 4x | 5x | 6x |
|---|---|---|---|---|---|
| 30 | 16.7 ms | 22.2 ms | 25.0 ms | 26.7 ms | 27.8 ms |
| 60 | **8.3 ms** | 11.1 ms | 12.5 ms | 13.3 ms | 13.9 ms |
| 90 | 5.6 ms | 7.4 ms | 8.3 ms | 8.9 ms | 9.3 ms |
| 120 | 4.2 ms | 5.6 ms | 6.3 ms | 6.7 ms | 6.9 ms |

### Fill mode (`FG_Adaptive=2`)

Longshot (CPU-bound) at 1440p, RX 9070 XT, 175 s benchmark on virtual 180 Hz display, inside mode (2026-12-24):

| Mode | Real FPS | 1% low | Displayed FPS |
|---|---|---|---|
| Off | 132 | 84 | 132 |
| `FG_Adaptive=2` | 126 | 85 | 175 |
| `FG_Adaptive=2 FG_Performance=1` | 131 | 89 | 175 |
| LSFG x2 | 88 | 61 | unmeasured |

Average pacing deviation is 0.5 ms (with spikes up to 200 ms on scene loads).

### Upscaling (`FG_Scale`)

RX 9070 XT, 100% MIT upscalers (2026-12-27 to 2026-12-28, 1440p FP16, `--sharp 0.5`). `FGNet v2` (4-pass FP16 CNN, 5,380 params, `8×8` hidden passes) and `FGHíbrido` (`FGNet v2` + `FGTemp` reusing optical flow and HUD mask on real frames only) replace CuNNy 3×12 DS (LGPL-3.0). `entero` (`FG_Scale=4`) adds Integer Scaling for pixel art (`VK_FILTER_NEAREST` / D3D11 point filtering, centered at the largest integer factor `k ≥ 2`, zero extra shader passes), alongside `anime` (`FG_Scale=5` / `2d`) for 2D / cel-shading and configurable aspect ratio (`FG_Aspect=mantener|llenar|estirar`):

| Mode | Scenario | PSNR static | PSNR motion | SSIM | HUD PSNR | GPU ms (1440p FP16) |
|---|---|---|---|---|---|---|
| `rapido` (FSR 1) | 720p / 1080p → 1440p | 22.84 *(1080p)* | 26.86 *(1080p)* | 0.9469 *(1080p)* | 24.90 *(1080p)* | **0.128–0.161** |
| `calidad` (**FGNet v2 `8×8`**) | 720p / 1080p → 1440p | — | — | — | — | **0.35–0.98** |
| `hibrido` (**FGHíbrido v2**) | 1080p → 1440p | **23.04** | **28.63** | **0.9513** | **29.32** | 1.19 *(1.188)* |
| `hibrido` (**FGHíbrido v2**) | 720p → 1440p | 21.25 | 24.75 | 0.8905 | **24.24** | **0.55** *(0.547)* |

- On `2×` motion, **FGHíbrido**'s temporal motion handling adds **`+0.34 / +0.39 dB`**.
- Held-out real validation set (6 images including native 2560×1440 V Rising with/without HUD, `--sharp 0.5`): `FSR 1` `37.699 / 0.95805`, `CuNNy` `38.390 / 0.95847`, `FGNet v2` **`38.696 / 0.96541`**.

*Note:* for scale factors ≤1.2× or GPUs without FP16 compute (Linux), `calidad`/`hibrido` automatically fall back to `rapido`. When `FG_Sharpen <= 0.01`, FSR 1 skips the RCAS pass. The bundled FSR 1 includes a fix for a divide-by-zero near clamped highlights.

### Recent real measurements (2026-12-28, RX 9070 XT, 180 Hz)

**Inside layer (`FG_Inside=1`) `×3` and `×4` vs `lsfg-vk` (LSFG 4.0) on *Zelda* (Longshot) and *Rift* (180 Hz):**

| Mode | `FG_Inside=1` latency | `lsfg-vk` (LSFG 4.0) latency | GPU power | Pacing at 180 Hz |
|---|---|---|---|---|
| `×3` | **22–26 ms** | 53.6 ms | **4–12 W lower** | **179.1 fps** *(dynamic auto-cap `99.5% → 98%`)* |
| `×4` | **27–31 ms** | 64.6 ms | **4–12 W lower** | **179.1 fps** *(dynamic auto-cap `99.5% → 98%`)* |

- **Dynamic auto-cap (`99.5% → 98%`):** at steady state caps at `99.5%` of Hz (`179.1 fps` on 180 Hz, minimizing repeated frames); if display queue delay (`behind`) exceeds half a refresh, drops temporarily to `98%` until the backlog clears.
- **Fades & `Search`/`Render` optimization (`fg.hlsl`):** structural cost in `cost()` and `Render` separates global brightness shifts from motion, reaching **`35.97 dB`** on real fades while cutting fade-scene GPU time by **`−35%` to `−41%`**.
- **Temporal HUD mask (ping-pong, Vulkan + D3D11, `75829f9`):** accumulates HUD stability across consecutive frames to stabilize translucent UI; measured on RX 9070 XT at **`+0.21 dB`** in `hud_only_db` with **`0.00 dB`** regression elsewhere.
- **Explicit limits of these measurements:** **1 run per mode**, with no paired visual quality captures of `×3`/`×4` vs LSFG yet; upscaler and fade benchmarks were measured on RX 9070 XT on Linux Vulkan (not yet measured on native Windows).

### HDR & Search LDS optimization (2026-12-24)

- Linux supports HDR10 and scRGB (both inside and outside via `wp_color_management_v1` + `VK_EXT_swapchain_colorspace`, compatible with `FG_Scale`). Windows supports optional scRGB HDR (`FG_HDR`). HLG and Dolby Vision are not supported.
- Fixing negative BT.2020 channels in `Hud` and moving the 8×8 `Search` patch into LDS shared memory (zero spills, **3× occupancy**):
  - Across 12 scenes: SDR `27.43 / 41.89 dB`, HDR10 `27.12 / 41.88 dB`, scRGB `29.47 / 42.20 dB` (thin lines on static background in scRGB jumped from `24.74` to **`32.29 dB`**, **+7.55 dB**).
  - Temporal predictor gain on moving sequences: **+3.31 dB**.
  - RX 9070 XT GPU cost: **−6% to −14%** in 1440p SDR (`0.72–1.18 ms`), **−13% to −14%** in 1440p scRGB (`1.06–1.38 ms`), and **−8% to −15%** in 4K (`1.65–2.30 ms` SDR; `1.88–2.50 ms` scRGB).

### Low-Latency Suite, Optional Vulkan FP16 & Experimental Extrapolation (2026-12-25)

**Automatic low-latency optimizations (always on, zero configuration):**
- **Linux (`FG_Inside=1`):**
  - **Just-in-time FPS limiter + hybrid spin-tail:** caps the game right inside `acquire()` (so input is sampled immediately before rendering) using a hybrid sleep (`target − 400 µs`) + short x86 pause spin-tail (`preciseSleepUntil()`) for sub-millisecond wakeup accuracy in both the limiter and the presentation pacer.
  - **`VK_AMD_anti_lag` & `VK_KHR_present_wait`:** enabled automatically in `CreateDevice` with silent fallback when supported by the GPU/driver and not already requested by the game. Calls `vkAntiLagUpdateAMD` at `INPUT` (`acquire`) and `PRESENT` (`present`), and uses `VkPresentIdKHR` + bounded `vkWaitForPresentKHR` to prevent compositor queue buildup when >1 present is in flight.
  - **`3x` / `4x` pipeline split:** when generating ≥2 frames, `recordFlow()` + the first generated frame (`recordGen(0, 1)`) are submitted separately from the remaining frames (`recordGen(1, n−1)`), allowing the first generated frame to reach the display immediately without waiting for the rest (verified bit-exact vs single-submit `record()` in SDR, HDR10, and scRGB).
  - **Automatic Vulkan FP16 (`shaderFloat16`, fallback to FP32):** enabled selectively on the two passes verified faster with **0.00 dB** difference on RX 9070 XT (RADV GFX1201, 4K `3840×2160`):
    - **`Layers` (`half2`):** VGPRs `120 → 84` (**−30%**), scratch `50 → 25 KB` (**−50%**), VMEM clauses `86 → 51` (**−41%**), 4K time `0.068 → 0.059 ms` (**−13.2%**), `0.00 dB` diff.
    - **`Median` (`half2`):** pre-sched VGPRs `26 → 16` (**−38%**), VALU `475 → 394` (**−17%**), 4K time `0.070 → 0.067 ms` (**−4.3%**), `0.00 dB` diff.
    - Total 4K A/B savings: `−0.008` to `−0.018 ms` (0 NaNs across SDR/HDR10/scRGB). `Search`, `Hud`, and `Render` intentionally remain in **FP32** (and `Hud` at full resolution in 4K) because RX 9070 XT benchmarks showed FP16 on those passes was neutral/slower and half-res `Hud` degraded HUD PSNR by `−17.36 dB` and 1 px reticles by `−8.78 dB`.
- **Windows (`dllmain.cpp`):**
  - **`BufferCount=2` + immediate `Flush` + hybrid spin-tail:** uses `BufferCount=2` whenever `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING` is available (3 otherwise), calls `ctx->Flush()` immediately after `ip->push(...)` and `renderAndPresent()`, and paces with 64-bit QPC + `SetWaitableTimer` waking ~0.4 ms early followed by a short `YieldProcessor()` spin-tail (capped ~0.6 ms so Win32 messages stay responsive).

**Optional low-latency modes:**
- **`FG_Low_Latency=1` (VRR-friendly):**
  - Shortens real-frame retention in classic mode (`0.65×` step inside Linux ≈ **−2.9 ms** at 60→120 FPS, with `minImageCount=2` on `FIFO_RELAXED` when supported; `0.67×` step on Windows ≈ **−2.75 ms** at 60→120 FPS).
  - In Linux external mode (`fuera`), connects **`wp_tearing_control_v1`** (`ASYNC` hint when not in `IMMEDIATE`), prefers `VK_PRESENT_MODE_IMMEDIATE_KHR` (fallback `MAILBOX`/`FIFO`), and trims swapchain images from `4` to `3` — live-reloadable.
- **`FG_Extrapolate=1` (experimental forward projection, `t > 1`):**
  - Presents the real game frame **immediately** (`t = 1.0`) without waiting for the next game frame, then generates `M−1` forward-extrapolated frames (`t = 1 + k/M`) from the current frame using iterative bidirectional flow projection, foreground/background layer support, previous-frame fallback on disocclusions, clamped edges, and static HUD pinning (standard interpolation `t ≤ 1.0` is untouched bit-for-bit).
  - **Honest trade-off:** eliminates the interpolation frame-wait delay completely, but because unseen areas behind moving objects or entering the screen edges cannot be observed yet, extrapolation produces **noticeably more edge, disocclusion, and fast-turn artifacts** than standard interpolation.

### v0.6.0: Menu Auto-Pause, Disocclusions, Direct Scanout & RCAS (2026-12-25)

- **Auto-pause on static menus & moving cursors (`fg.hlsl` `Cut` + `Render`):**
  - Adaptive 64×36 luminance grid (`thr = min(0.35, 0.05 + 0.006 * max(l.x, l.y))`) requiring ≥96% still cells (`gStill >= 2212`) and at most 4 active 4×4 zones (`az <= 4`), returning `T1` bit-exact for both `0 < t < 1` and `t > 1`.
  - **RX 9070 XT verified:** static menu + moving cursor jumped from `34.51 dB` (cursor ghosting) to **`∞ dB`** (SDR `M=2`/`M=3`/`t=1.5`, HDR10 `M=2`, scRGB `M=2`). **0/19 false positives** on real video (`real.py`: `42.72 / 33.96 → 42.72 / 33.96 dB`), dark slow pan preserved (`dark-pan`: **`56.14 dB`** vs `48.71 dB` static), and scene cuts unchanged (`cortes_gpu.py`: 20/20, `78.1 dB`).
- **Disocclusion & halo reduction (`fg.hlsl` `Render`):**
  - Flow-consistency check in `Layers` (`0 < t < 1`) and neighbor-confirmed weighting reduce occluder halos without harming edges or fades (`disocc` high-contrast band: `17.20 → 17.80 dB`, **`+0.60 dB`**).
  - Forward-extrapolation (`t > 1`) trail detector distinguishes newly uncovered backgrounds behind moving objects (`disocc` `t=1.5`: `18.40 → 18.75 dB`, **`+0.35 dB`**; 1440p `bench_extrap` 6 scenes border/rest/disocc: `28.57/45.88/18.91 → 28.92/46.02/19.10 dB`, **`+0.35 / +0.14 / +0.19 dB`**).
  - **RX 9070 XT GPU cost:** `±0.01 ms` (`0.00 ms` delta on `objeto`/`rapido` 1440p; 10/10 SPIR-V shaders valid; 8/8 D3D11 `cs_5_0` shaders clean).
- **Linux external mode (`fuera.cpp`) direct scanout & low-latency tuning:**
  - Declares `wl_surface_set_opaque_region(0, 0, layerW, layerH)` on every presented game/generated frame (and clears it on `hide()` / `resetPortalView()`), enabling **KWin direct scanout (`ZERO_COPY`)** while preserving premultiplied alpha hiding.
  - Lowers `FG_LOW_LATENCY=1` swapchain from `3` to `minImageCount=2`, enables real `0.65×` pacing without `lane()` wait, requires 2 consecutive late frames (`lateRun >= 2`) before lowering `cut`, fixes `ceil()` phase rounding in `snap()`, and resynchronizes `lastAt` after dropping queued frames.
- **Linux & Windows parity:**
  - Optional **`FG_SHARPEN` (`0..1`)** RCAS pass (zero cost when `0.0`, SDR/HDR10/scRGB compatible): `Rcas.comp` before HUD in Linux inside mode; lightweight RCAS-only D3D11 pass on Windows (also feeding Lanczos3 sharpness when active).
  - Live telemetry in both `Insert` HUDs (`GPU X.Xms | FP16 AL PW FR RCAS` on Linux; `GPU X.Xms · Tearing/Cola · HDR/SDR` on Windows) plus compact `FG_SHOW_FPS=1` mini-pill in Linux inside mode (`< 0.01 ms`, no MangoHud `exec=`).
  - Lightweight **JIT-only FPS limiter** (`FREEGENERATION_CAP_ONLY=1`) for clean games in Linux external mode without MangoHud.
  - Coherent **`Suavizar` + `Extrapolar` lock** across Linux HUD/UI and Windows GUI/HUD/DLL (20 exports).

### Known limits

- **Linux:** tested primarily on KDE Plasma Wayland (commercial games such as *Clair Obscur* tested manually without benchmarks; *Zelda* (Longshot) and *Rift* measured on 2026-12-28 with **1 run per mode** and **no paired visual quality captures of `×3`/`×4` vs LSFG yet**; XDG Desktop Portal fallback covers GNOME/Hyprland/Sway). Not yet tested on a TV. Outside mode has higher latency than inside mode.
- **Dual-GPU (`FG_GPU`):** GPU selection (`freegeneration gpus`, `FG_GPU=auto|igpu|secundaria|N|name`) is implemented for external mode (`fuera`), but **has not yet been tested live in a commercial game across two GPUs**.
- **Anticheat detection:** tested with mock folders and a minimal app; no real anticheat game has been tested.
- **Inside mode:** tested with `vkcube`, minimal D3D11/D3D12 apps in Wine, *Zelda* (Longshot), *Rift*, and manually in *Clair Obscur*. Never tested with an anticheat.
- **Windows:** earlier benchmarks predate the scene-cut detector and Catmull-Rom filter. Current code compiles cleanly with `mingw-w64` and matches Linux closely under Wine (avg diff ≤0.045/255 across 4 scenes; isolated pixel peaks up to 129), but **has not yet been compiled with MSVC or tested on a native Windows PC** (Wine lacks WGC).
- **`FG_Adaptive` & live updates:** verified with `vkcube` at 20 FPS on a virtual 60 Hz KDE display (iGPU, 720p), not yet with a commercial game.
- **Artifacts:** particles, transparencies, dark fog near edges, and fine repeating lines remain challenging.
- **GPU hang watchdog:** if the GPU takes >5 s to respond, freegeneration disables itself so the game keeps running; the UI reports the reason.
- **Windows GUI & installer:** `bash windows/prueba.sh` exercises them in Wine with a mock engine and game (profiles, hotkeys, errors, install/update/uninstall). Real capture on a native Windows machine remains untested.
- **No exclusive fullscreen on Windows** (WGC requires windowed or borderless windowed mode; Windows auto-selects the GPU driving the game's monitor).
- **Window borders & `entero` scaling:** Windows automatically crops to the client area; Linux external mode (`fuera`) adds client-area cropping to skip KWin title bars and integer scaling (`FG_Scale=4`), though **borderless windowed** remains recommended and both features still need broader live testing on windowed commercial games.
- **HUD detection:** works pixel-by-pixel by detecting static high-contrast features at 2 px and 12 px. Moving, translucent, or low-contrast HUDs may shimmer.

</details>

---

## License

**freegeneration** is licensed under the **MIT License** (see [`LICENSE`](LICENSE)).
All bundled upscalers are MIT-licensed:
- **AMD FidelityFX FSR 1:** MIT (`linux/escala/LICENCIA-FSR1.txt`)
- **FGNet v2 & FGTemp (FGHíbrido):** MIT
