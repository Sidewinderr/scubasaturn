# ScubaSaturn — Agent Notes

## Language & Scope
- Write **all** UI text, documentation, code, comments, commit messages, and user communication in **English**.
- Out of scope: live game companions, reading emulated memory, per-game overlay definitions, per-game hacks.

## Base & Upstream Strategy
- Root git repo preserves `pirrypirrypirry/yabasanshiro-pirry` history (`main` @ `381d4ad`, GPL-2.0-or-later).
- Keep upstream modifications small and isolated so future pirry releases can be merged cleanly.
- Do **not** copy any code from Peel (GPL-3.0). Keep GPL-2.0 / GPL-2.0-or-later notices and credits to devMiyax, the Yabause team, pirry, EasyCast, and EasyPSP.
- Never commit BIOS, ROMs, saves, logs, SSH addresses, keys, tokens, or `refs/`, `toolchain/`, `sysroot/`, `build/`, `dist/`.

## Target Hardware & OS (Anbernic RG DS / BananaOS)
- RK3568, 4× Cortex-A55, Mali-G52 2EE, 3 GB RAM, two 640×480 IPS touch panels.
- aarch64 glibc, **Panfrost** (OpenGL ES 3.1).
- Top panel `$BANANA_TOP` (default `DSI-2`). Bottom touch bus `$BANANA_TOUCH` (default `fe5e0000.i2c`); top touch bus on RG DS is `fe5c0000` (RG DS Plus has no top touch).
- Buttons: evdev `rocknix-singleadc-joypad` — **never** `EVIOCGRAB` it. F = `BTN_MODE`.
- Audio: ALSA `default`, 48 kHz S16 stereo.
- Lid close sends `SIGSTOP`/`SIGCONT`. `SIGTERM` must flush backup RAM and saves within 5 s.
- `/usr` is read-only. All writes go under `/data/banana/scubasaturn/`.
- Never change panel timing.

## Build
- Reproducible script: `scripts/build.sh`
- Toolchain: `toolchain/aarch64--glibc--stable-2025.08-1` (Bootlin, GCC 14.3)
- CMake: `toolchain/cmake-3.31.6-linux-x86_64/bin/cmake`
- Sysroot: `sysroot/` (headers and libraries pulled from the target RG DS).
- Key flags: `-DCMAKE_BUILD_TYPE=Release -DYAB_PORTS=retro_arena -DYAB_WANT_DYNAREC_DEVMIYAX=ON -DYAB_WANT_VULKAN=OFF -DUSE_EGL=ON -mcpu=cortex-a55`

## Key Technical Findings
- `yabause/src/ygles.c` lines 4933–4972 disable scissor test before `glClear(GL_COLOR_BUFFER_BIT)` on `FXAA`, `SCANLINE_FILTER`, and `resolution_mode != RES_NATIVE`. Must scissor to game rect for two-panel mode (M1).
- `BananaLinux` `0002-banana-zero-copy-panels.patch` flips one 1280×480 GBM surface to both CRTCs (`x=0` top, `x=640` bottom).
- `SDL_evdev.c` maps touch to panel 1 (bottom/right) only; top touch (for swapped layout) must be read via evdev directly.
- `yabause/src/retro_arena/InputManager.cpp` already uses `stat()` instead of `boost::filesystem`.
- Always prove changes on the real RG DS with logs/measurements before claiming they work.
