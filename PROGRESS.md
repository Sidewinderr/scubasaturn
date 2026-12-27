# ScubaSaturn Progress

Dual-screen Sega Saturn emulator for the Anbernic RG DS running BananaOS (Linux, Panfrost GLES 3.1), based on `yabasanshiro-pirry` (`381d4ad`).

Everything (UI, docs, logs, commits) is in **English**.

## Milestones

- [x] **Step 0 — Reference study**: Cloned and inspected `yabasanshiro-pirry` (`381d4ad`), `yabasanshiro-pirry-release` (`c53fa35`), `BananaLinux` (`644f9793`), `easycast` (`5b5982c1a`), `easypsp` (`3c9d36cf82`), and `Peel` (`49615e1`). Verified `systems.conf` has no Saturn entry at `644f9793`, audited `ygles.c` unscissored clears, verified `0002-banana-zero-copy-panels.patch` behavior, and inspected Peel/EasyPSP screenshots.
- [x] **M0 — Single-panel Panfrost baseline**: Cross-compiled `yabasanshiro-pirry` (`381d4ad`) with Bootlin GCC 14.3 (`-mcpu=cortex-a55`), verified on real RG DS (BananaOS 0.8.1, kernel `7.2.7-banana`, glibc `2.41`).
  - `GL_VENDOR = Mesa`, `GL_RENDERER = Mali-G52 r1 (Panfrost)`, `GL_VERSION = OpenGL ES 3.1 Mesa 25.0.7`, `GL_SHADING_LANGUAGE_VERSION = OpenGL ES GLSL ES 3.10`.
  - Zero missing libs (`ldd` clean).
  - `Prisoner of Ice` (Original res, CS ON, `schedutil`/`simple_ondemand`): locked **59–60/60 FPS, `skip=0`, `vdp1=30–60`**, `EXIT=0`.
  - **Zero-copy two-panel SDL2 confirmed** (`SDL_VIDEODRIVER=offscreen`, `SDL_BANANA_PANELS=side`, `SDL_BANANA_TRACE=1`): `EGL on GBM: 0 (ok)`, `gbm surface 1280x480`, **59–60/60 FPS, `skip=0`, `vdp1=30–61`**, `EXIT=0`, no CRTC restore errors.
  - Note: `Show Fps=1` triggered a segfault (`EXIT=139`) in NanoVG OSD during the earlier `kmsdrm` run — to be investigated/replaced by our dashboard FPS readout.
- [x] **M1 — 1280×480 two-panel window**: Game isolated on top panel `(0,0,640x480)` via `g_scuba_panel_x/w/h` in `vidogl.c` and scissored clears in `ygles.c`; companion test pattern + live touch marker rendered on bottom panel `(640,0,640x480)`. Verified on real RG DS (`m1-run.log`):
  - Zero-copy GBM surface `1280x480`, `EGL on GBM: 0 (ok)`, no CRTC restore errors.
  - `Prisoner of Ice` (`schedutil`/`simple_ondemand`): **59–60/60 FPS, `skip=0`, `vdp1=30–61`** (**~0% overhead vs M0**, well under 2% target).
  - Live touch verified across bottom panel (`panel=(3,350)`..`(601,213)`).
  - `EXIT=0`.
- [x] **M2 — Core integration & lifecycle**: Verified on real RG DS (`m2-btn.log`):
  - Read-only evdev `ScubaJoypad` (`scuba_input.h`) reads `/dev/input/event7` (`rocknix-singleadc-joypad`) **without `EVIOCGRAB`**. Verified all 17 buttons (`304..318`, `544..547`).
  - Default Saturn mapping: `Y=A, B=B, A=C, L1=X, X=Y, R1=Z, L2=L, R2=R, Start=Start, D-pad`.
  - Quit requires two buttons (`Select+F` or `Select+Start`); `F` (`BTN_MODE`, `316`) toggles menu; `Select+Up/Down` adjusts brightness.
  - `SIGTERM` flushes backup RAM and exits cleanly (`EXIT=0`).
  - ALSA `default` confirmed 48 kHz S16 stereo (`/run/banana/asound.conf`).
  - Note: still need to verify `.m3u` multi-disc switching and lid close `SIGSTOP`/`SIGCONT` in final QA pass.
- [x] **M3 — In-game touch dashboard**: Implemented crash-proof CPU RGBA8888 640×480 dashboard (`scuba_dashboard.h`, EasyPSP/EasyCast-style, English, light/dark themes synced with `/data/banana/settings.conf`, ≥64 px targets, 2.4 s `TAP AGAIN` confirm, separate speed% / VDP1 FPS, clock, battery, Hardcore guards, disc switch).
  - Verified on real RG DS: dashboard renders cleanly, touch buttons respond, physical buttons respond, **59–60/60 FPS, `skip=0`, `vdp1=30–61`**, `EXIT=0` via `Select+Start`, zero crashes.
  - Note: NanoVG (`MenuScreen` / `OSDNnovg`) is broken on Mesa 25.0.7 Panfrost GLES 3.1 (caused segfault in M0/M3 and black top screen on `F`/`MENU`); will be replaced by our own CPU RGBA menu/library in M4.
- [x] **M4 — Peel-style library & CPU in-game menu**: Built crash-proof `ScubaMenu` (`scuba_menu.h`, zero NanoVG: Resume, Save/Load, Reset, live Screen Swap, Theme toggle, CD/SFX volume, DSP, Half-Height BG, Quit) + Peel-style 2-screen Python library (`bananaos/runtime/run.py`, 4×2 grid, L/R tabs All/Recent/Favorites, `.m3u` single entry, Play button, BacklightGuard). Deployed to real RG DS as `runtime/0.1.0/` under single `Apps → ScubaSaturn` tile.
- [ ] **M5 — Remapping, screen swap, themes, RetroAchievements, error recovery**: Live screen swap + theme toggle + Hardcore guards implemented; awaiting device test of full v0.1.0 flow.
- [ ] **M6 — Installer, updater, English README with screenshots, release archive + SHA-256**: Draft `Install-ScubaSaturn.sh`, `scubasaturn_update.py`, and `ScubaSaturn.sh` created; awaiting device verification and release packaging.

## Host Environment Notes

- Cross-toolchain: Bootlin `aarch64--glibc--stable-2025.08-1` (installed locally in `toolchain/`, gitignored).
- CMake: `3.31.6` (installed locally in `toolchain/`, gitignored).
- `gh` CLI: not yet installed on build host (needed only for final GitHub step).

## Blockers / Waiting On

- RG DS SSH address (to verify installed BananaOS version, `systems.conf`, SDL2 zero-copy patch, and pull `sysroot/` headers & libraries for M0 build).
- Test game selection from `tested-games-fps-vdp1.md` (including sub-60 games such as Burning Rangers, D-Xhird, Battle Arena Toshinden URA).
