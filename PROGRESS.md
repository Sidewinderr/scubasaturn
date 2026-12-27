# ScubaSaturn Progress

## Branch
- `main`: `d3b2c32` (baseline pre-TTF/cheats-UI)
- `wip/post-m4-ttf-cheats-touch`: active development branch

## Completed Milestones & Features
- **M0:** Unmodified source cross-compiled (`-O3 -mcpu=cortex-a55`) running on Panfrost GLES 3.1 (`Mali-G52 r1`, Mesa 25.0.7), 59–60/60 FPS (`skip=0`, `vdp1=30–61`).
- **M1:** Zero-copy 1280×480 dual-panel SDL (`offscreen`, `SDL_BANANA_PANELS=side`), panel-isolated `vidogl.c` / `ygles.c` scissor fixes.
- **M2:** Read-only evdev `ScubaJoypad` (`rocknix-singleadc-joypad`, never `EVIOCGRAB`), hotkeys (`F`, `Select+Start`, `Select+R2`, `Select+Up/Down`), ALSA 48 kHz S16 stereo, `SIGTERM` backup RAM flush.
- **M3:** Crash-proof CPU RGBA8888 640×480 dashboard (replaces NanoVG which segfaults on Mesa 25.0.7 Panfrost).
- **M4:** Peel-style dual-screen Python library (`bananaos/runtime/run.py`), multi-disc `.m3u` listing fix, background `boxart.py` (2,540 indexed) and `cheats.py` (192 indexed).
- **Section A (A1–A6):**
  - Branch + commits (`073c847`, `e119388`).
  - Single-source settings sync (`scuba_overrides.conf` merged back into `scubasaturn.json`; verified on RG DS in `run-20261227-164717.log`).
  - UTF-8 / Latin-1 / Latin Extended-A anti-aliased Inter TTF font (`scuba_font.h`, `STBTT_STATIC`) with hollow-box fallback for unsupported codepoints.
  - `InGameMenu::on_touch()` wired in `main.cpp`.
  - Fast forward root cause documented (`BP_GBM_Present()` / `bp_wait_flips()` 60 Hz wait; `run-20261227-161656.log` proof: `59/60 → 111/60 → 59/60 FPS`).
  - Fully reproducible single-command `scripts/build.sh` (auto host `bin2c` + `libpng16` link patch).
- **Section B & C1:**
  - Dashboard `CHEATS` button + cached cover art (`stb_image.h`, `SCUBA_COVER`) + CPU-drawn `FpsOverlay`.
  - In-game menu `Compute Shader`, `Saturn System Language`, `Open CD Tray`.
  - `run.py` direct bottom touchscreen support, 49 px paginated Settings with pressed highlight, `Controller Test`, `System Info`.
  - `cheats.py` + `run.py` filter (`ALL / ON / OFF`), pagination, `list_all_local()`, and on-screen Action Replay hex keypad (`+ AR CODE`).
  - Left analog stick (`ABS_X`/`ABS_Y`) mapped to D-pad with configurable deadzone in both game and library.
  - Auto-save on exit / auto-load on start, crash error screen with exit code & log tail, save slot count (`5/10/20`), performance profile, RAM cartridge select (`4mb/1mb/none`), play time tracking, sort order.
- **M6 (Packaging & Docs):** English `README.md`, `PROGRESS.md`, `dist/scubasaturn-0.1.0-aarch64.tar.gz` + `.sha256`.

## Known Open / Deferred Items
1. **Static-scene Fast Forward:** User still reports static scenes feel stalled during fast forward (saved for last by user request).
2. **Manual device verification pending** for latest `.m3u` disc switch, real `.cht` game toggle + Hardcore block, `SIGSTOP`/`SIGCONT`, and `SCUBA_SWAP=1` top touch.
3. **GitHub publication:** Not pushed yet; `gh` CLI not installed on host.
