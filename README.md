<p align="center">
  <img src="assets/scubasaturn-logo.png" width="320" alt="ScubaSaturn Logo"/>
</p>

# ScubaSaturn

A dual-screen **Sega Saturn** emulator app for the **Anbernic RG DS running BananaOS (Linux, Panfrost GLES 3.1)**, ported from [`pirrypirrypirry/yabasanshiro-pirry`](https://github.com/pirrypirrypirry/yabasanshiro-pirry) (GPL-2.0-or-later).

- **Game screen (640×480):** Full-speed Saturn rendering via BananaOS zero-copy two-panel SDL (`SDL_VIDEODRIVER=offscreen`, `SDL_BANANA_PANELS=side`).
- **Companion touch screen (640×480):** Peel-style dual-screen library before launch and a crash-proof CPU RGBA8888 touch dashboard with anti-aliased **Inter** TTF typography during gameplay.
- **Language:** English only.

> **Out of scope:** live game companions, reading emulated game memory, per-game overlay definitions, per-game hacks.

---

## Features

- **Zero-copy Panfrost GLES 3.1:** Tested on BananaOS `0.8.1`, Mali-G52 r1 (Mesa 25.0.7), Cortex-A55 (`-O3 -mcpu=cortex-a55`).
- **Dual-screen Library (`run.py`):**
  - 4×2 game grid on top; tabs (`All`, `Recent`, `Favorites`), cover art, play time, `SETTINGS`, `CHEATS`, and large `PLAY GAME` button on bottom.
  - Full direct touch support (bottom Goodix evdev `fe5e0000.i2c`) plus D-pad and left analog stick.
  - Background cover art fetching from `libretro-thumbnails/Sega_-_Saturn`.
  - Background `.cht` cheat fetching from `libretro/libretro-database`, filter (`ALL / ON / OFF`), pagination, and an on-screen **Action Replay hex keypad** (`+ AR CODE`).
  - Live **Controller Test** and **System Info** screens.
  - Readable crash/error screen with exit code and log tail.
- **In-Game Dashboard & Menu (`scuba_dashboard.h`, `scuba_menu.h`):**
  - Pure CPU RGBA8888 + isolated GLES2 quad blitter (avoids NanoVG crashes on Mesa 25.0.7 Panfrost).
  - Anti-aliased **Inter** TTF font with UTF-8/Latin decoding and fallback box for unsupported glyphs.
  - Dashboard buttons: `PAUSE`, `FAST FWD` (`2x / 3x / Max`), `MUTE`, `SAVE` / `SLOT < >` / `LOAD` (tap-again confirmation), `NEXT DISC` (`.m3u`), `MENU`, `CHEATS`, `SCREENSHOT`.
  - Center card displays cached cover art when available.
  - Optional CPU-drawn **FPS / Speed Overlay** badge (`% speed`, `VDP1 fps`).
  - In-game menu views: `Cheats` (auto save-state before first enable, Hardcore blocked), `Video & Display` (swap screens, 4:3/Stretch, Original/2x, frame skip, half-height BG, compute shader, theme), `Audio & Core` (CD/SFX volume, DSP, mute, Saturn system language, open CD tray), `Controls & Test` (presets + live evdev test), `System Info`.
- **Single-source settings sync:** In-game changes are written to `userdata/config/scuba_overrides.conf` and merged back into `userdata/config/scubasaturn.json` on exit.
- **Hardware & OS integration:**
  - Read-only evdev `rocknix-singleadc-joypad` (**never** `EVIOCGRAB`s).
  - Left analog stick (`ABS_X`/`ABS_Y`) mapped to D-pad with configurable deadzone (OR'd with physical D-pad).
  - Direct top touchscreen reader (`fe5c0000.i2c`) when `SCUBA_SWAP=1` (gracefully disabled on RG DS Plus).
  - Configurable RAM cartridge (`4mb`, `1mb`, `none`), save slot count (`5 / 10 / 20`), auto-save on exit / auto-load on start, performance profile (`balanced` / `performance`).
  - Clean `SIGTERM` shutdown with backup RAM flush.

---

## Controls (Default — RG DS)

| RG DS Button | Saturn Button |
|---|---|
| Y / B / A | A / B / C |
| L1 / X / R1 | X / Y / Z |
| L2 / R2 | L / R |
| Start | Start |
| D-pad / Left Stick | D-pad |
| **F** (`BTN_MODE`) | Open/close in-game menu |
| **Select + Start** (or **Select + F**) | Quit to library |
| **Select + R2** | Cycle Fast Forward (`Off → 2x → 3x → Max`) |
| **Select + Up / Down** | Backlight brightness |

Switch between `RG DS Default` and `Classic Arc` layouts in `Settings`.

---

## Directory Layout (Device)

```text
/data/banana/scubasaturn/
  current -> 0.1.0
  runtime/0.1.0/{scubasaturn, run.py, boxart.py, cheats.py, scubasaturn_update.py, VERSION}
  userdata/
    config/{scubasaturn.json, library_state.json}
    saves/
    states/
    screenshots/
    boxart/
    logs/
    .yabasanshiro/cheats/
/data/roms/saturn/   (.chd, .cue, .iso, .m3u)
/data/bios/          (optional: saturn_bios.bin / sega_101.bin / mpr-17933.bin)
```

---

## Building from Source

Requires the Bootlin `aarch64--glibc--stable-2025.08-1` toolchain, CMake `3.31.6`, and target headers/libraries under `sysroot/` (see `scripts/build.sh`).

```bash
./scripts/build.sh
```

`scripts/build.sh` automatically compiles host `bin2c` with `/usr/bin/gcc`, swaps `libpng16.a` to `-lpng16` for the target shared library, builds `yabasanshiro` with `-O3 -mcpu=cortex-a55`, and outputs the stripped binary to `build/m0-a55/scubasaturn`.

---

## Installing on BananaOS

### Option 1: One-file installer (Recommended)
1. Download [`Install-ScubaSaturn.sh`](https://github.com/Sidewinderr/scubasaturn/releases/latest/download/Install-ScubaSaturn.sh) (or from `bananaos/Install-ScubaSaturn.sh` in this repository).
2. Copy it into `/data/store/tiles/` on your RG DS (via Banana share / SD card / SSH).
3. Launch **Apps → Install-ScubaSaturn** on the handheld.
   - Downloads the latest release from GitHub, verifies **SHA-256**, installs under `/data/banana/scubasaturn/`, adds the **ScubaSaturn** tile with icon, and removes itself.
4. Put your Saturn games (`.chd`, `.cue`, `.iso`, `.m3u`) in `/data/roms/saturn/`.
5. *(Optional)* Put a Saturn BIOS (`saturn_bios.bin`, `sega_101.bin`, or `mpr-17933.bin`) in `/data/bios/`. HLE BIOS is active by default if no BIOS is present.

### Option 2: Updating
Open **ScubaSaturn → Settings → Check for Updates**. It checks GitHub Releases, verifies SHA-256, keeps the previous version for rollback, and preserves all saves and settings under `/data/banana/scubasaturn/userdata/`.

### Option 3: Manual install
Download `scubasaturn-0.1.0-bananaos-aarch64.tar.gz` and its `.sha256` from the [Releases](https://github.com/Sidewinderr/scubasaturn/releases/latest) page, verify the checksum, extract, and run:
```bash
python3 runtime/0.1.0/scubasaturn_update.py --setup .
```

*(No BIOS, ROMs, saves, or cover art are included in the repository or releases.)*

---

## Credits & Licensing

Licensed under **GPL-2.0-or-later**.

- Based on [`pirrypirrypirry/yabasanshiro-pirry`](https://github.com/pirrypirrypirry/yabasanshiro-pirry) by **pirry**, **devMiyax** (YabaSanshiro), and the **Yabause team**.
- BananaOS dual-panel architecture and launcher references from **EasyCast** (`GPL-2.0`, artmanul7) and **EasyPSP** (`GPL-2.0-or-later`, artmanul7).
- No code was copied from Peel (`GPL-3.0`).
- **Inter** font by Rasmus Andersson (SIL OFL) loaded from BananaOS system fonts.
- No BIOS, ROMs, saves, logs, or cover art are distributed with this project.
