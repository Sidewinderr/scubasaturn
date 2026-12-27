#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn BananaOS launcher & Peel-style dual-screen library.

Layout:
  /data/banana/scubasaturn/{current,previous,runtime/<ver>,userdata/{config,saves,states,screenshots,logs,boxart}}
Games: /data/roms/saturn (.chd, .cue, .iso, .m3u)
BIOS:  /data/bios/saturn_bios.bin (optional; HLE works for most titles)
"""
import ctypes as c
import datetime
import fcntl
import json
import os
import select
import struct
import subprocess
import sys
import threading
import time
from pathlib import Path
import boxart
import cheats as cheats_mod

HERE = Path(__file__).resolve().parent
ROOT = Path(os.environ.get("SCUBA_ROOT", "/data/banana/scubasaturn"))
USER = ROOT / "userdata"
YABA_DIR = USER / ".yabasanshiro"
ROMS = Path("/data/roms/saturn")
BIOS_DIR = Path("/data/bios")
EXTS = {".chd", ".cue", ".iso", ".m3u"}
FONT_PATH = b"/usr/share/banana/banana/fonts/Inter-Regular.ttf"
LANGS = ["English", "Deutsch", "Francais", "Espanol", "Italiano", "Japanese"]


def log_line(path: Path, text: str) -> None:
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("a", encoding="utf-8") as f:
            f.write(text + "\n")
    except OSError:
        pass


class BacklightGuard:
    def __init__(self) -> None:
        self.saved = {}
        base = Path("/sys/class/backlight")
        for name in ("backlight0", "backlight1"):
            p = base / name / "brightness"
            try:
                self.saved[p] = p.read_text().strip()
            except OSError:
                pass

    def restore(self) -> None:
        for p, v in self.saved.items():
            try:
                p.write_text(v)
            except OSError:
                pass


def detect_theme() -> str:
    try:
        txt = Path("/data/banana/settings.conf").read_text(errors="replace")
        for line in txt.splitlines():
            s = line.replace(" ", "")
            if s.startswith("theme=light"):
                return "light"
            if s.startswith("theme=dark"):
                return "dark"
    except OSError:
        pass
    return "dark"


def load_json(path: Path, default):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except Exception:
        return default


def save_json(path: Path, obj) -> None:
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(obj, indent=2), encoding="utf-8")
    except OSError:
        pass


def scan_games() -> list:
    if not ROMS.is_dir():
        return []
    m3u_members = set()
    entries = []
    for p in sorted(ROMS.iterdir()):
        if not p.is_file() or p.name.startswith(".") or p.name.startswith("._"):
            continue
        if p.suffix.lower() == ".m3u":
            try:
                for line in p.read_text(errors="replace").splitlines():
                    line = line.strip()
                    if line and not line.startswith("#"):
                        m3u_members.add(Path(line).name.lower())
            except OSError:
                pass
    for p in sorted(ROMS.iterdir()):
        if not p.is_file() or p.name.startswith(".") or p.name.startswith("._"):
            continue
        ext = p.suffix.lower()
        if ext not in EXTS:
            continue
        if ext != ".m3u" and p.name.lower() in m3u_members:
            continue
        entries.append({
            "name": p.stem,
            "path": str(p),
            "ext": ext.upper().lstrip("."),
            "multi": ext == ".m3u",
        })
    return entries


def find_bios() -> str:
    for name in ("saturn_bios.bin", "sega_101.bin", "mpr-17933.bin"):
        p = BIOS_DIR / name
        if p.is_file():
            return str(p)
    if BIOS_DIR.is_dir():
        for p in sorted(BIOS_DIR.iterdir()):
            low = p.name.lower()
            if p.is_file() and p.stat().st_size == 524288 and ("saturn" in low or "sega" in low):
                return str(p)
    return ""


def write_yaba_config(rom_stem: str, settings: dict) -> None:
    YABA_DIR.mkdir(parents=True, exist_ok=True)
    cfg = {
        "Aspect rate": int(settings.get("aspect", 0)),
        "Resolution": int(settings.get("resolution", 3)),
        "Rotate screen": False,
        "Rotate screen resolution": 0,
        "Show Fps": 0,
        "Use compute shader": bool(settings.get("compute_shader", True)),
        "force 50hz": bool(settings.get("force_50hz", False)),
        "frame skip": bool(settings.get("frame_skip", False)),
        "texcache persist": True,
        "sound dsp": 1 if settings.get("dsp", True) else 0,
        "interlace half": 1 if settings.get("interlace_half", False) else 0,
        "cd volume": int(settings.get("cd_vol", 100)),
        "sfx volume": int(settings.get("sfx_vol", 100)),
        "system language": int(settings.get("language", 0)),
    }
    save_json(YABA_DIR / "default.config", cfg)
    if rom_stem:
        save_json(YABA_DIR / f"{rom_stem}.config", cfg)


class DualLibrary:
    """Peel-style 2-screen Saturn library with built-in Settings and Cheats views."""
    def __init__(self, games: list, state: dict, settings: dict) -> None:
        self.games = games
        self.state = state
        self.settings = settings
        self.tab = 0       # 0=All, 1=Recent, 2=Favorites
        self.view = 0      # 0=Library, 1=Settings, 2=Cheats, 3=CtrlTest, 4=SysInfo
        self.sel = 0
        self.page = 0
        self.set_sel = 0
        self.cht_sel = 0
        self.last_btn = "Press any button..."
        self.last_btn_code = -1
        self.last_btn_down = False
        self.cht_items = []
        self.cht_file = None
        self.cht_status = ""
        self.cht_filter = ""   # "", ":on", ":off"
        self.cht_page = 0
        self.ar_input = ""
        self.update_status = ""
        self.update_busy = False
        self.per_game = False
        self.app_version = "0.1.0"
        try:
            self.app_version = (HERE / "VERSION").read_text().strip() or "0.1.0"
        except OSError:
            pass
        self.logo_tex = None
        self.tabs = ["All", "Recent", "Favorites"]
        self.running = True
        self.chosen = None
        self.cover_cache = {}
        self.cover_dirty = False

        os.environ["SDL_VIDEODRIVER"] = "dummy"
        os.environ["SDL_BANANA_PANELS"] = "side"
        os.environ["SDL_BANANA_TOP"] = os.environ.get("BANANA_TOP", "DSI-2")

        self.sdl = c.CDLL("libSDL2-2.0.so.0")
        self.ttf = c.CDLL("libSDL2_ttf-2.0.so.0")
        try:
            self.img = c.CDLL("libSDL2_image-2.0.so.0")
            self.img_load_tex = self.img.IMG_LoadTexture
            self.img_load_tex.restype = c.c_void_p
            self.img_load_tex.argtypes = [c.c_void_p, c.c_char_p]
        except OSError:
            self.img = None
            self.img_load_tex = None

        P, I = c.c_void_p, c.c_int

        def api(lib, name, res, *args):
            f = getattr(lib, name)
            f.restype = res
            f.argtypes = list(args)
            return f

        class Color(c.Structure):
            _fields_ = [("r", c.c_uint8), ("g", c.c_uint8), ("b", c.c_uint8), ("a", c.c_uint8)]

        class Rect(c.Structure):
            _fields_ = [("x", I), ("y", I), ("w", I), ("h", I)]

        class DisplayMode(c.Structure):
            _fields_ = [("format", c.c_uint32), ("w", I), ("h", I), ("rate", I), ("data", P)]

        self.C, self.R = Color, Rect
        self.color = api(self.sdl, "SDL_SetRenderDrawColor", I, P, c.c_uint8, c.c_uint8, c.c_uint8, c.c_uint8)
        self.clear = api(self.sdl, "SDL_RenderClear", I, P)
        self.present = api(self.sdl, "SDL_RenderPresent", None, P)
        self.fill = api(self.sdl, "SDL_RenderFillRect", I, P, c.POINTER(Rect))
        self.outline = api(self.sdl, "SDL_RenderDrawRect", I, P, c.POINTER(Rect))
        self.poll_ev = api(self.sdl, "SDL_PollEvent", I, P)
        self.render_text = api(self.ttf, "TTF_RenderUTF8_Blended", P, P, c.c_char_p, Color)
        self.tex_from_surf = api(self.sdl, "SDL_CreateTextureFromSurface", P, P, P)
        self.free_surf = api(self.sdl, "SDL_FreeSurface", None, P)
        self.dtex = api(self.sdl, "SDL_DestroyTexture", None, P)
        self.qtex = api(self.sdl, "SDL_QueryTexture", I, P, P, P, c.POINTER(I), c.POINTER(I))
        self.rcopy = api(self.sdl, "SDL_RenderCopy", I, P, P, P, c.POINTER(Rect))
        self.quit_sdl = api(self.sdl, "SDL_Quit", None)
        self.quit_ttf = api(self.ttf, "TTF_Quit", None)

        api(self.sdl, "SDL_Init", I, c.c_uint32)(0x20)
        api(self.ttf, "TTF_Init", I)()
        mode = DisplayMode()
        api(self.sdl, "SDL_GetDesktopDisplayMode", I, I, c.POINTER(DisplayMode))(0, c.byref(mode))
        self.w = mode.w if mode.w > 0 else 1280
        self.h = mode.h if mode.h > 0 else 480
        self.pw = self.w // 2 if self.w >= self.h * 2 else self.w
        win = api(self.sdl, "SDL_CreateWindow", P, c.c_char_p, I, I, I, I, c.c_uint32)(
            b"ScubaSaturn Library", 0, 0, self.w, self.h, 1
        )
        mk = api(self.sdl, "SDL_CreateRenderer", P, P, I, c.c_uint32)
        self.r = mk(win, -1, 1) or mk(win, -1, 0)
        api(self.sdl, "SDL_RenderSetLogicalSize", I, P, I, I)(self.r, 1280, 480)
        self.pw, self.h = 640, 480
        open_font = api(self.ttf, "TTF_OpenFont", P, c.c_char_p, I)
        self.f_title = open_font(FONT_PATH, 24)
        self.f_med = open_font(FONT_PATH, 18)
        self.f_sm = open_font(FONT_PATH, 14)
        icon_p = HERE / "icon.png"
        if self.img_load_tex and icon_p.is_file():
            self.logo_tex = self.img_load_tex(self.r, str(icon_p).encode("utf-8"))

        self.ev_fd = None
        self.ax_min, self.ax_max = -32768, 32767
        self.ay_min, self.ay_max = -32768, 32767
        self.stick_u = self.stick_d = self.stick_l = self.stick_r = False
        for p in sorted(Path("/sys/class/input").glob("event*/device/phys")):
            try:
                if "rocknix-singleadc-joypad" in p.read_text():
                    ev_name = p.parent.parent.name
                    fd = os.open(f"/dev/input/{ev_name}", os.O_RDONLY | os.O_NONBLOCK)
                    buf = bytearray(24)
                    try:
                        fcntl.ioctl(fd, (2 << 30) | (24 << 16) | (ord("E") << 8) | (0x40 + 0x00), buf)
                        _v, mn, mx = struct.unpack_from("iii", buf, 0)
                        if mx > mn:
                            self.ax_min, self.ax_max = mn, mx
                        fcntl.ioctl(fd, (2 << 30) | (24 << 16) | (ord("E") << 8) | (0x40 + 0x01), buf)
                        _v, mn, mx = struct.unpack_from("iii", buf, 0)
                        if mx > mn:
                            self.ay_min, self.ay_max = mn, mx
                    except OSError:
                        pass
                    self.ev_fd = fd
                    break
            except OSError:
                pass

        # Read-only evdev bottom touchscreen for direct library touch
        self.ts_fd = None
        self.ts_min_x, self.ts_max_x = 0, 640
        self.ts_min_y, self.ts_max_y = 0, 480
        self.ts_x, self.ts_y = 320, 240
        self.ts_down = False
        self.ts_prev_down = False
        self.set_page = 0
        touch_bus = os.environ.get("BANANA_TOUCH", "fe5e0000.i2c")
        for p in sorted(Path("/sys/class/input").glob("event*/device")):
            try:
                rp = os.path.realpath(str(p))
                if touch_bus not in rp:
                    continue
                ev_name = p.parent.name
                fd = os.open(f"/dev/input/{ev_name}", os.O_RDONLY | os.O_NONBLOCK)
                # EVIOCGABS(code) = _IOR('E', 0x40 + code, struct input_absinfo[24 bytes])
                EVIOCGABS_MT_X = (2 << 30) | (24 << 16) | (ord("E") << 8) | (0x40 + 0x35)
                EVIOCGABS_MT_Y = (2 << 30) | (24 << 16) | (ord("E") << 8) | (0x40 + 0x36)
                buf = bytearray(24)
                try:
                    fcntl.ioctl(fd, EVIOCGABS_MT_X, buf)
                    _val, mn, mx = struct.unpack_from("iii", buf, 0)
                    if mx > mn:
                        self.ts_min_x, self.ts_max_x = mn, mx
                    fcntl.ioctl(fd, EVIOCGABS_MT_Y, buf)
                    _val, mn, mx = struct.unpack_from("iii", buf, 0)
                    if mx > mn:
                        self.ts_min_y, self.ts_max_y = mn, mx
                except OSError:
                    pass
                self.ts_fd = fd
                break
            except OSError:
                pass

        # Download missing cover art in the background (never stalls UI)
        boxart.download_all_missing_async(games, on_done=lambda n: setattr(self, "cover_dirty", n > 0))

    def palette(self):
        th = self.settings.get("theme", "auto")
        if th == "auto":
            th = detect_theme()
        if th == "light":
            return {
                "bg": (236, 233, 224), "card": (255, 253, 248), "border": (196, 192, 182),
                "ink": (20, 26, 36), "dim": (98, 106, 118), "accent": (214, 144, 0),
                "accent_ink": (255, 255, 255), "ring": (14, 138, 196),
            }
        # Matched to ScubaSaturn logo: deep ocean navy + Saturn ring cyan + banana gold
        return {
            "bg": (11, 22, 34), "card": (19, 34, 52), "border": (38, 66, 94),
            "ink": (244, 246, 248), "dim": (142, 162, 184), "accent": (245, 184, 40),
            "accent_ink": (14, 22, 32), "ring": (56, 189, 248),
        }

    def visible_games(self) -> list:
        favs = set(self.state.get("favorites", []))
        rec = self.state.get("recent", [])
        pt = self.state.get("playtime", {})
        if self.tab == 2:
            lst = [g for g in self.games if g["path"] in favs]
        elif self.tab == 1:
            by_path = {g["path"]: g for g in self.games}
            lst = [by_path[p] for p in rec if p in by_path]
        else:
            lst = list(self.games)
        so = self.settings.get("sort", "name")
        if so == "playtime" and self.tab != 1:
            lst.sort(key=lambda g: -int(pt.get(g["path"], 0)))
        elif so == "name" and self.tab != 1:
            lst.sort(key=lambda g: g["name"].lower())
        return lst

    def get_cover_tex(self, rom_stem: str):
        if self.cover_dirty:
            self.cover_cache.clear()
            self.cover_dirty = False
        if rom_stem in self.cover_cache:
            return self.cover_cache[rom_stem]
        tex = None
        if self.img_load_tex:
            p = boxart.cover_path(rom_stem)
            if p.is_file():
                tex = self.img_load_tex(self.r, str(p).encode("utf-8"))
        self.cover_cache[rom_stem] = tex
        return tex

    def draw_text(self, font, s: str, x: int, y: int, rgb, max_w: int = 0) -> None:
        if not font or not s:
            return
        surf = self.render_text(font, s.encode("utf-8"), self.C(*rgb, 255))
        if not surf:
            return
        tex = self.tex_from_surf(self.r, surf)
        self.free_surf(surf)
        if not tex:
            return
        tw, th = c.c_int(), c.c_int()
        self.qtex(tex, None, None, c.byref(tw), c.byref(th))
        dw, dh = tw.value, th.value
        if max_w > 0 and dw > max_w:
            scale = max_w / dw
            dw, dh = int(dw * scale), int(dh * scale)
        self.rcopy(self.r, tex, None, c.byref(self.R(x, y, dw, dh)))
        self.dtex(tex)

    def rect(self, x, y, w, h, rgb, fill=True):
        self.color(self.r, *rgb, 255)
        rc = self.R(x, y, w, h)
        if fill:
            self.fill(self.r, c.byref(rc))
        else:
            self.outline(self.r, c.byref(rc))

    def load_game_cheats(self, rom_stem: str) -> None:
        local = cheats_mod.list_local(rom_stem)
        if local:
            self.cht_file = local[0]
            self.cht_items = cheats_mod.parse_cht(self.cht_file)
            self.cht_status = f"Loaded {self.cht_file.name} ({len(self.cht_items)})"
        else:
            self.cht_file = None
            self.cht_items = []
            self.cht_status = "No local .cht found. Press A on Fetch."
        self.cht_sel = 0

    def active_settings(self) -> dict:
        if self.per_game:
            games = self.visible_games()
            if games:
                stem = games[self.sel]["name"]
                gp = USER / "config" / "games" / f"{stem}.json"
                ov = load_json(gp, {})
                merged = dict(self.settings)
                merged.update(ov)
                return merged
        return self.settings

    def save_active_setting(self, key: str, val) -> None:
        if self.per_game:
            games = self.visible_games()
            if games:
                stem = games[self.sel]["name"]
                gp = USER / "config" / "games" / f"{stem}.json"
                ov = load_json(gp, {})
                ov[key] = val
                save_json(gp, ov)
                return
        self.settings[key] = val

    def settings_rows(self) -> list:
        s = self.active_settings()
        bios_state = "Auto" if s.get("use_bios", False) else "HLE"
        games = self.visible_games()
        gname = games[self.sel]["name"][:14] if games else "None"
        scope_lbl = f"Game: {gname}" if self.per_game else "Global"
        return [
            ("Settings Scope", scope_lbl, "scope"),
            ("Game Screen", "Bottom" if s.get("swap", False) else "Top", "swap"),
            ("Companion Screen", ["Always On", "10s Idle Off", "Always Off"][int(s.get("dash_blank", 0)) % 3], "dash_blank"),
            ("Aspect / Fit", "Stretch" if int(s.get("aspect", 0)) else "4:3", "aspect"),
            ("Internal Resolution", "2x" if int(s.get("resolution", 3)) == 1 else "Original", "resolution"),
            ("FPS / Speed Overlay", "On" if s.get("fps_overlay", False) else "Off", "fps_overlay"),
            ("Theme", s.get("theme", "auto").capitalize(), "theme"),
            ("Compute Shader", "On" if s.get("compute_shader", True) else "Off", "compute_shader"),
            ("Half-Height BG", "On" if s.get("interlace_half", False) else "Off", "interlace_half"),
            ("Frame Skip", "On" if s.get("frame_skip", False) else "Off", "frame_skip"),
            ("Sound DSP (Reverb)", "On" if s.get("dsp", True) else "Off", "dsp"),
            ("CD Music Volume", f"{s.get('cd_vol', 100)}%", "cd_vol"),
            ("SFX Volume", f"{s.get('sfx_vol', 100)}%", "sfx_vol"),
            ("Button Layout", "Classic Arc" if int(s.get("layout_preset", 0)) == 1 else "RG DS Default", "layout_preset"),
            ("Analog Deadzone", f"{int(s.get('deadzone', 35))}%", "deadzone"),
            ("Save Slot Count", str(int(s.get("slot_count", 10))), "slot_count"),
            ("Auto-Save on Exit", "On" if s.get("auto_save", False) else "Off", "auto_save"),
            ("Auto-Load on Start", "On" if s.get("auto_load", False) else "Off", "auto_load"),
            ("Performance Profile", s.get("perf_profile", "balanced").capitalize(), "perf_profile"),
            ("RAM Cartridge", s.get("cart", "4mb").upper(), "cart"),
            ("Sort Order", s.get("sort", "name").capitalize(), "sort"),
            ("System Language", LANGS[int(s.get("language", 0)) % len(LANGS)], "language"),
            ("BIOS Mode", bios_state, "use_bios"),
            ("Controller Test", "Open", "ctrl_test"),
            ("System Info", "Open", "sys_info"),
            ("Check for Updates", "Busy..." if self.update_busy else (self.update_status[:18] if self.update_status else "GitHub"), "update"),
            ("Download Missing Covers", "Run", "dl_covers"),
            ("Reset Settings to Default", "Run", "reset"),
        ]

    def draw(self) -> None:
        pal = self.palette()
        self.color(self.r, *pal["bg"], 255)
        self.clear(self.r)
        games = self.visible_games()
        if games:
            self.sel = max(0, min(self.sel, len(games) - 1))
            self.page = self.sel // 8
        else:
            self.sel = 0
            self.page = 0

        # === TOP PANEL (left half, x=0): 4x2 game grid ===
        self.rect(12, 10, self.pw - 24, 50, pal["card"])
        self.rect(12, 10, self.pw - 24, 50, pal["border"], fill=False)
        self.rect(12, 58, self.pw - 24, 2, pal["ring"])
        if self.logo_tex:
            self.rcopy(self.r, self.logo_tex, None, c.byref(self.R(20, 15, 40, 40)))
        else:
            self.rect(20, 20, 52, 30, pal["accent"])
            self.draw_text(self.f_med, "SAT", 28, 24, pal["accent_ink"])
        self.draw_text(self.f_title, "ScubaSaturn", 70, 19, pal["ink"])
        self.rect(236, 23, 62, 24, pal["bg"])
        self.rect(236, 23, 62, 24, pal["border"], fill=False)
        self.draw_text(self.f_sm, f"v{self.app_version}", 246, 27, pal["ring"])
        self.draw_text(self.f_sm, f"{len(games)} games", self.pw - 108, 27, pal["dim"])

        cols, rows = 4, 2
        cw, ch, gx, gy = 142, 168, 12, 12
        sx, sy = 16, 70
        favs = set(self.state.get("favorites", []))
        start = self.page * 8
        for i in range(8):
            idx = start + i
            if idx >= len(games):
                break
            g = games[idx]
            col, row = i % cols, i // cols
            cx, cy = sx + col * (cw + gx), sy + row * (ch + gy)
            sel = (idx == self.sel)
            self.rect(cx, cy, cw, ch, pal["card"])
            self.rect(cx, cy, cw, ch, pal["accent"] if sel else pal["border"], fill=False)
            if sel:
                self.rect(cx + 1, cy + 1, cw - 2, ch - 2, pal["accent"], fill=False)
            self.rect(cx + 10, cy + 10, cw - 20, 104, pal["bg"])
            ctex = self.get_cover_tex(g["name"])
            if ctex:
                self.rcopy(self.r, ctex, None, c.byref(self.R(cx + 10, cy + 10, cw - 20, 104)))
            else:
                badge = "MULTI" if g["multi"] else g["ext"]
                self.draw_text(self.f_med, badge, cx + 44, cy + 50, pal["accent"])
            if g["path"] in favs:
                self.draw_text(self.f_sm, "*", cx + cw - 22, cy + 14, pal["accent"])
            self.draw_text(self.f_sm, g["name"][:18], cx + 10, cy + 124, pal["ink"], cw - 20)
            if len(g["name"]) > 18:
                self.draw_text(self.f_sm, g["name"][18:36], cx + 10, cy + 142, pal["dim"], cw - 20)
        if not games:
            self.draw_text(self.f_med, "No Saturn games found in /data/roms/saturn", 90, 220, pal["dim"])
        self.draw_text(self.f_sm, "D-pad: Select   L1/R1: Tab   Y: Favorite", 16, self.h - 26, pal["dim"])

        # === BOTTOM PANEL (right half, x=self.pw) ===
        ox = self.pw
        if self.view == 1:
            self.draw_settings(ox, pal)
        elif self.view == 2:
            self.draw_cheats(ox, pal, games)
        elif self.view == 3:
            self.draw_ctrl_test(ox, pal)
        elif self.view == 4:
            self.draw_sys_info(ox, pal)
        elif self.view == 5:
            self.draw_ar_keypad(ox, pal, games)
        else:
            self.draw_details(ox, pal, games, favs)

        self.present(self.r)

    def draw_details(self, ox: int, pal: dict, games: list, favs: set) -> None:
        tx = ox + 120
        for ti, tname in enumerate(self.tabs):
            tw = 130
            bx = tx + ti * (tw + 8)
            active = (ti == self.tab)
            self.rect(bx, 18, tw, 40, pal["accent"] if active else pal["card"])
            self.draw_text(self.f_med, tname, bx + 28, 27, pal["accent_ink"] if active else pal["ink"])

        if games:
            g = games[self.sel]
            self.rect(ox + 16, 76, self.pw - 32, 134, pal["card"])
            self.rect(ox + 28, 90, 106, 106, pal["bg"])
            dtex = self.get_cover_tex(g["name"])
            if dtex:
                self.rcopy(self.r, dtex, None, c.byref(self.R(ox + 28, 90, 106, 106)))
            else:
                self.draw_text(self.f_med, g["ext"], ox + 56, 130, pal["accent"])
            self.draw_text(self.f_title, g["name"], ox + 148, 98, pal["ink"], self.pw - 180)
            info = "Multi-disc (.m3u)" if g["multi"] else f"Format: {g['ext']}"
            self.draw_text(self.f_sm, info, ox + 148, 138, pal["dim"])
            self.draw_text(self.f_sm, "Favorite: " + ("Yes" if g["path"] in favs else "No"), ox + 148, 162, pal["dim"])
            bios = "Found" if find_bios() else "HLE"
            secs = int(self.state.get("playtime", {}).get(g["path"], 0))
            mins = secs // 60
            self.draw_text(self.f_sm, f"BIOS: {bios}   |   Played: {mins} min", ox + 148, 184, pal["dim"])

        # Action row: Settings / Cheats
        self.rect(ox + 16, 228, 296, 62, pal["card"])
        self.rect(ox + 16, 228, 296, 62, pal["border"], fill=False)
        self.draw_text(self.f_med, "X   SETTINGS", ox + 96, 248, pal["ink"])

        self.rect(ox + 328, 228, 296, 62, pal["card"])
        self.rect(ox + 328, 228, 296, 62, pal["border"], fill=False)
        self.draw_text(self.f_med, "L2   CHEATS", ox + 412, 248, pal["ink"])

        # Large Play button
        self.rect(ox + 16, 312, self.pw - 32, 74, pal["accent"])
        self.rect(ox + 16, 384, self.pw - 32, 3, pal["ring"])
        self.draw_text(self.f_title, "A   PLAY GAME", ox + self.pw // 2 - 84, 334, pal["accent_ink"])

        if self.update_status:
            self.draw_text(self.f_sm, self.update_status, ox + 20, self.h - 52, pal["ring"], self.pw - 40)
        self.draw_text(self.f_sm, "B: Exit   X: Settings   L2: Cheats   Y: Favorite", ox + 116, self.h - 28, pal["dim"])

    def draw_settings(self, ox: int, pal: dict) -> None:
        rows = self.settings_rows()
        per_page = 7
        total_pages = (len(rows) + per_page - 1) // per_page
        self.set_page = self.set_sel // per_page

        self.rect(ox + 16, 12, self.pw - 32, 46, pal["card"])
        self.draw_text(self.f_title, f"Settings ({self.set_page + 1}/{total_pages})", ox + 30, 19, pal["ink"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["bg"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["border"], fill=False)
        self.draw_text(self.f_sm, "B: BACK", ox + self.pw - 102, 26, pal["ink"])

        y0, rh = 68, 49
        start = self.set_page * per_page
        for vis in range(per_page):
            i = start + vis
            if i >= len(rows):
                break
            label, val, _key = rows[i]
            sel = (i == self.set_sel)
            ry = y0 + vis * rh
            pressed = self.ts_down and (y0 + vis * rh <= self.ts_y < y0 + (vis + 1) * rh)
            bg = pal["accent"] if (sel or pressed) else pal["card"]
            fg = pal["accent_ink"] if (sel or pressed) else pal["ink"]
            vfg = pal["accent_ink"] if (sel or pressed) else pal["accent"]
            self.rect(ox + 18, ry, self.pw - 36, rh - 5, bg)
            self.draw_text(self.f_med, label, ox + 32, ry + 11, fg)
            self.draw_text(self.f_med, val, ox + self.pw - 180, ry + 11, vfg, 160)

        # Page navigation buttons (thumb-friendly 48px height)
        if self.update_status:
            self.draw_text(self.f_sm, self.update_status, ox + 22, 400, pal["ring"], self.pw - 44)
        self.rect(ox + 18, 418, 290, 48, pal["card"])
        self.rect(ox + 18, 418, 290, 48, pal["border"], fill=False)
        self.draw_text(self.f_med, "<  PREV PAGE", ox + 96, 431, pal["ink"] if self.set_page > 0 else pal["dim"])
        self.rect(ox + 332, 418, 290, 48, pal["card"])
        self.rect(ox + 332, 418, 290, 48, pal["border"], fill=False)
        self.draw_text(self.f_med, "NEXT PAGE  >", ox + 408, 431, pal["ink"] if self.set_page + 1 < total_pages else pal["dim"])

    def draw_cheats(self, ox: int, pal: dict, games: list) -> None:
        self.rect(ox + 16, 12, self.pw - 32, 46, pal["card"])
        self.draw_text(self.f_title, "Cheats", ox + 30, 19, pal["ink"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["bg"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["border"], fill=False)
        self.draw_text(self.f_sm, "B: BACK", ox + self.pw - 102, 26, pal["ink"])

        # Top action bar (4 thumb-friendly buttons, 44px height)
        filt_lbl = "ALL" if not self.cht_filter else ("ON ONLY" if self.cht_filter == ":on" else "OFF ONLY")
        btns = [("FETCH", pal["card"]), ("ALL OFF", pal["card"]), ("+ AR CODE", pal["accent"]), (f"FILTER: {filt_lbl}", pal["card"])]
        bw = 146
        for bi, (lbl, bg) in enumerate(btns):
            bx = ox + 16 + bi * (bw + 8)
            self.rect(bx, 66, bw, 44, bg)
            self.rect(bx, 66, bw, 44, pal["border"], fill=False)
            fg = pal["accent_ink"] if bg == pal["accent"] else pal["ink"]
            self.draw_text(self.f_sm, lbl, bx + 16, 80, fg, bw - 20)

        shown = cheats_mod.filter_cheats(self.cht_items, self.cht_filter)
        per_page = 6
        total_pages = max(1, (len(shown) + per_page - 1) // per_page)
        self.cht_page = max(0, min(self.cht_page, total_pages - 1))
        start = self.cht_page * per_page

        y0, rh = 120, 48
        if not shown:
            self.draw_text(self.f_med, "No matching cheats loaded.", ox + 200, 210, pal["dim"])
            self.draw_text(self.f_sm, "Tap FETCH, + AR CODE, or put a .cht in userdata/cheats/", ox + 96, 244, pal["dim"])
        else:
            for vis in range(per_page):
                idx = start + vis
                if idx >= len(shown):
                    break
                ch = shown[idx]
                ry = y0 + vis * rh
                sel = (idx == self.cht_sel)
                self.rect(ox + 18, ry, self.pw - 36, rh - 4, pal["accent"] if sel else pal["card"])
                fg = pal["accent_ink"] if sel else pal["ink"]
                self.draw_text(self.f_sm, ch["desc"][:42], ox + 32, ry + 13, fg, 450)
                self.draw_text(self.f_med, "ON" if ch["enable"] else "OFF", ox + self.pw - 86, ry + 10,
                               pal["accent_ink"] if sel else (pal["accent"] if ch["enable"] else pal["dim"]))

        # Footer pagination & status
        self.rect(ox + 16, 418, 130, 46, pal["card"])
        self.rect(ox + 16, 418, 130, 46, pal["border"], fill=False)
        self.draw_text(self.f_sm, "< PREV", ox + 52, 433, pal["ink"] if self.cht_page > 0 else pal["dim"])

        self.rect(ox + 494, 418, 130, 46, pal["card"])
        self.rect(ox + 494, 418, 130, 46, pal["border"], fill=False)
        self.draw_text(self.f_sm, "NEXT >", ox + 530, 433, pal["ink"] if self.cht_page + 1 < total_pages else pal["dim"])

        self.draw_text(self.f_sm, f"Page {self.cht_page + 1}/{total_pages}  |  {self.cht_status}", ox + 158, 433, pal["dim"], 326)

    def draw_ar_keypad(self, ox: int, pal: dict, games: list) -> None:
        self.rect(ox + 16, 12, self.pw - 32, 46, pal["card"])
        self.draw_text(self.f_title, "Add Action Replay Code", ox + 30, 19, pal["ink"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["bg"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["border"], fill=False)
        self.draw_text(self.f_sm, "CANCEL", ox + self.pw - 102, 26, pal["ink"])

        # Display box
        self.rect(ox + 16, 68, self.pw - 32, 56, pal["card"])
        self.rect(ox + 16, 68, self.pw - 32, 56, pal["accent"], fill=False)
        shown = self.ar_input if self.ar_input else "160XXXXX YYYY"
        self.draw_text(self.f_title, shown, ox + 34, 82, pal["ink"] if self.ar_input else pal["dim"])

        keys = [
            ["0", "1", "2", "3", "4", "5"],
            ["6", "7", "8", "9", "A", "B"],
            ["C", "D", "E", "F", "DEL", "CLR"],
        ]
        kw, kh = 96, 68
        for r, row in enumerate(keys):
            for col, k in enumerate(row):
                bx = ox + 16 + col * (kw + 6)
                by = 140 + r * (kh + 8)
                self.rect(bx, by, kw, kh, pal["card"])
                self.rect(bx, by, kw, kh, pal["border"], fill=False)
                self.draw_text(self.f_title, k, bx + (22 if len(k) > 1 else 38), by + 18, pal["ink"])

        # Save button
        self.rect(ox + 16, 386, self.pw - 32, 70, pal["accent"])
        self.draw_text(self.f_title, "SAVE & ENABLE CODE", ox + self.pw // 2 - 124, 406, pal["accent_ink"])

    def draw_ctrl_test(self, ox: int, pal: dict) -> None:
        self.rect(ox + 16, 12, self.pw - 32, 46, pal["card"])
        self.draw_text(self.f_title, "Controller Test", ox + 30, 19, pal["ink"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["bg"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["border"], fill=False)
        self.draw_text(self.f_sm, "B: BACK", ox + self.pw - 102, 26, pal["ink"])

        self.rect(ox + 16, 76, self.pw - 32, 150, pal["card"])
        self.rect(ox + 16, 76, self.pw - 32, 150, pal["border"], fill=False)
        self.draw_text(self.f_sm, "Last Button Event (press Select+B or tap BACK to exit)", ox + 34, 96, pal["dim"])
        if self.last_btn_code >= 0:
            st = "DOWN" if self.last_btn_down else "UP"
            txt = f"{self.last_btn}  (evdev {self.last_btn_code})  {st}"
        else:
            txt = self.last_btn
        self.draw_text(self.f_title, txt, ox + 34, 146, pal["accent"], self.pw - 68)

        preset = "Classic Arc" if int(self.settings.get("layout_preset", 0)) == 1 else "RG DS Default"
        mapping = "X=A  Y=B  B=C  L1=X  A=Y  R1=Z  L2=L  R2=R" if preset == "Classic Arc" else "Y=A  B=B  A=C  L1=X  X=Y  R1=Z  L2=L  R2=R"
        self.rect(ox + 16, 248, self.pw - 32, 150, pal["card"])
        self.draw_text(self.f_med, f"Active Layout: {preset}", ox + 34, 268, pal["ink"])
        self.draw_text(self.f_sm, mapping, ox + 34, 306, pal["accent"])
        self.draw_text(self.f_sm, "F: In-Game Menu   |   Select+Start: Quit", ox + 34, 338, pal["dim"])
        self.draw_text(self.f_sm, "Select+R2: Fast Forward   |   Select+Up/Down: Brightness", ox + 34, 364, pal["dim"])

    def draw_sys_info(self, ox: int, pal: dict) -> None:
        self.rect(ox + 16, 12, self.pw - 32, 46, pal["card"])
        self.draw_text(self.f_title, "System Information", ox + 30, 19, pal["ink"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["bg"])
        self.rect(ox + self.pw - 122, 18, 96, 34, pal["border"], fill=False)
        self.draw_text(self.f_sm, "B: BACK", ox + self.pw - 102, 26, pal["ink"])

        def read_sys(p: str) -> str:
            try:
                return Path(p).read_text().strip()
            except OSError:
                return "n/a"

        ver = read_sys(str(HERE / "VERSION"))
        cpu_gov = read_sys("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor")
        gpu_gov = read_sys("/sys/class/devfreq/fde60000.gpu/governor")
        bios = find_bios()
        bios_txt = Path(bios).name if bios else "Not found (HLE active)"
        rows = [
            ("Version", f"ScubaSaturn {ver}"),
            ("GPU Driver", "Mali-G52 r1 (Panfrost GLES 3.1)"),
            ("CPU Governor", cpu_gov),
            ("GPU Governor", gpu_gov),
            ("Games found", str(len(self.games))),
            ("BIOS", bios_txt[:34]),
            ("ROMs Path", str(ROMS)),
            ("Userdata Path", str(USER)),
            ("License", "GPL-2.0-or-later"),
        ]
        self.rect(ox + 16, 72, self.pw - 32, 386, pal["card"])
        for i, (k, v) in enumerate(rows):
            ry = 90 + i * 39
            self.draw_text(self.f_sm, k, ox + 34, ry, pal["dim"])
            self.draw_text(self.f_sm, v, ox + 210, ry, pal["ink"], self.pw - 242)

    def adjust_setting(self, direction: int) -> None:
        rows = self.settings_rows()
        _lbl, _val, key = rows[self.set_sel]
        s = self.active_settings()
        if key == "scope":
            self.per_game = not self.per_game
        elif key == "swap":
            self.save_active_setting("swap", not s.get("swap", False))
        elif key == "dash_blank":
            self.save_active_setting("dash_blank", (int(s.get("dash_blank", 0)) + direction) % 3)
        elif key == "aspect":
            self.save_active_setting("aspect", 0 if int(s.get("aspect", 0)) else 1)
        elif key == "resolution":
            self.save_active_setting("resolution", 1 if int(s.get("resolution", 3)) == 3 else 3)
        elif key == "fps_overlay":
            self.save_active_setting("fps_overlay", not s.get("fps_overlay", False))
        elif key == "theme":
            order = ["auto", "dark", "light"]
            cur = s.get("theme", "auto")
            self.save_active_setting("theme", order[(order.index(cur) + direction) % 3])
        elif key in ("compute_shader", "interlace_half", "frame_skip", "dsp", "use_bios"):
            self.save_active_setting(key, not s.get(key, key in ("compute_shader", "dsp")))
        elif key == "cd_vol":
            self.save_active_setting("cd_vol", max(0, min(150, int(s.get("cd_vol", 100)) + direction * 25)))
        elif key == "sfx_vol":
            self.save_active_setting("sfx_vol", max(0, min(150, int(s.get("sfx_vol", 100)) + direction * 25)))
        elif key == "layout_preset":
            self.save_active_setting("layout_preset", 1 if int(s.get("layout_preset", 0)) == 0 else 0)
        elif key == "deadzone":
            opts = [20, 30, 35, 45, 55]
            cur = int(s.get("deadzone", 35))
            idx = opts.index(cur) if cur in opts else 2
            self.save_active_setting("deadzone", opts[(idx + direction) % len(opts)])
        elif key == "slot_count":
            opts = [5, 10, 20]
            cur = int(s.get("slot_count", 10))
            idx = opts.index(cur) if cur in opts else 1
            self.save_active_setting("slot_count", opts[(idx + direction) % len(opts)])
        elif key in ("auto_save", "auto_load"):
            self.save_active_setting(key, not s.get(key, False))
        elif key == "perf_profile":
            order = ["balanced", "performance"]
            cur = s.get("perf_profile", "balanced")
            self.save_active_setting("perf_profile", order[(order.index(cur) + direction) % 2])
        elif key == "cart":
            order = ["4mb", "1mb", "none"]
            cur = s.get("cart", "4mb")
            idx = order.index(cur) if cur in order else 0
            self.save_active_setting("cart", order[(idx + direction) % 3])
        elif key == "sort":
            order = ["name", "playtime"]
            cur = s.get("sort", "name")
            idx = order.index(cur) if cur in order else 0
            self.save_active_setting("sort", order[(idx + direction) % 2])
        elif key == "language":
            self.save_active_setting("language", (int(s.get("language", 0)) + direction) % len(LANGS))
        elif key == "ctrl_test":
            self.view = 3
        elif key == "sys_info":
            self.view = 4
        elif key == "update" and not self.update_busy:
            self.run_update_async()
        elif key == "dl_covers":
            boxart.download_all_missing_async(self.games, on_done=lambda n: setattr(self, "cover_dirty", True))
        elif key == "reset":
            if self.per_game:
                games = self.visible_games()
                if games:
                    gp = USER / "config" / "games" / f"{games[self.sel]['name']}.json"
                    if gp.is_file():
                        gp.unlink()
            else:
                self.settings.clear()
                self.settings.update({"theme": "auto", "swap": False, "compute_shader": True, "dsp": True, "cd_vol": 100, "sfx_vol": 100})

    def btn_name(self, code: int) -> str:
        return {
            304: "B", 305: "A", 307: "X", 308: "Y",
            310: "L1", 311: "R1", 312: "L2", 313: "R2",
            314: "SELECT", 315: "START", 316: "F / MODE",
            317: "L3", 318: "R3",
            544: "D-UP", 545: "D-DOWN", 546: "D-LEFT", 547: "D-RIGHT",
        }.get(code, f"KEY_{code}")

    def run_update_async(self) -> None:
        self.update_busy = True
        self.update_status = "Checking GitHub for updates..."

        def worker():
            try:
                upd = str(HERE / "scubasaturn_update.py")
                r = subprocess.run([sys.executable, upd, "--check"], capture_output=True, text=True, timeout=25)
                out = (r.stdout or "").strip()
                if "RESULT update " in out:
                    self.update_status = "Downloading & verifying update..."
                    r2 = subprocess.run([sys.executable, upd, "--install"], capture_output=True, text=True, timeout=90)
                    out2 = (r2.stdout or "").strip()
                    if r2.returncode == 0 and "RESULT installed " in out2:
                        self.update_status = "Updated! Restart ScubaSaturn to apply."
                    else:
                        self.update_status = out2.replace("RESULT error 0 ", "")[:64] or "Update failed"
                elif "RESULT uptodate " in out:
                    self.update_status = f"Up to date (v{self.app_version})"
                else:
                    self.update_status = out.replace("RESULT error 0 ", "")[:64] or "Check failed"
            except Exception as exc:
                self.update_status = f"Update error: {str(exc)[:48]}"
            finally:
                self.update_busy = False

        threading.Thread(target=worker, daemon=True).start()

    def handle_key(self, code: int, down: bool) -> None:
        self.last_btn_code = code
        self.last_btn_down = down
        self.last_btn = self.btn_name(code)
        if self.view == 3:  # Controller Test
            if down and code == 304:
                self.view = 1
            return
        if self.view == 4:  # System Info
            if down and code in (304, 305, 315):
                self.view = 1
            return
        if not down:
            return
        games = self.visible_games()
        if self.view == 1:  # Settings
            rows = self.settings_rows()
            if code == 544:
                self.set_sel = (self.set_sel - 1) % len(rows)
            elif code == 545:
                self.set_sel = (self.set_sel + 1) % len(rows)
            elif code == 546:
                self.adjust_setting(-1)
            elif code in (547, 305, 315):
                self.adjust_setting(1)
            elif code in (304, 307):
                self.view = 0
            return

        if self.view == 2:  # Cheats
            total = 2 + len(self.cht_items)
            if code == 544:
                self.cht_sel = (self.cht_sel - 1) % total
            elif code == 545:
                self.cht_sel = (self.cht_sel + 1) % total
            elif code in (304, 312):
                self.view = 0
            elif code in (305, 315) and games:
                stem = games[self.sel]["name"]
                if self.cht_sel == 0:
                    matches = cheats_mod.find_remote_matches(stem)
                    if matches:
                        p = cheats_mod.download_cht(matches[0])
                        self.load_game_cheats(stem)
                    else:
                        self.cht_status = "No .cht match in libretro-database for this title"
                elif self.cht_sel == 1:
                    if self.cht_file:
                        en = {c["idx"]: False for c in self.cht_items}
                        cheats_mod.write_cht_enables(self.cht_file, en)
                        self.load_game_cheats(stem)
                        self.cht_status = "All cheats turned OFF"
                else:
                    idx = self.cht_sel - 2
                    if 0 <= idx < len(self.cht_items) and self.cht_file:
                        item = self.cht_items[idx]
                        item["enable"] = not item["enable"]
                        cheats_mod.write_cht_enables(self.cht_file, {item["idx"]: item["enable"]})
            return

        # Library view
        if code == 310:
            self.tab = (self.tab + 2) % 3
            self.sel = 0
        elif code == 311:
            self.tab = (self.tab + 1) % 3
            self.sel = 0
        elif code == 546 and games:
            self.sel = (self.sel - 1) % len(games)
        elif code == 547 and games:
            self.sel = (self.sel + 1) % len(games)
        elif code == 544 and games:
            self.sel = max(0, self.sel - 4)
        elif code == 545 and games:
            self.sel = min(len(games) - 1, self.sel + 4)
        elif code == 308 and games:
            p = games[self.sel]["path"]
            favs = set(self.state.get("favorites", []))
            if p in favs:
                favs.remove(p)
            else:
                favs.add(p)
            self.state["favorites"] = sorted(favs)
        elif code == 307:  # X = Settings
            self.view = 1
        elif code == 312 and games:  # L2 = Cheats
            self.load_game_cheats(games[self.sel]["name"])
            self.view = 2
        elif code in (305, 315) and games:  # A / Start = Play
            self.chosen = games[self.sel]["path"]
            self.running = False
        elif code == 304:  # B = Exit app
            self.running = False

    def handle_touch_tap(self, px: int, py: int) -> None:
        games = self.visible_games()
        if self.view in (3, 4):  # Controller Test / System Info
            if py < 60:
                self.view = 1
            return
        if self.view == 1:  # Settings
            if py < 60:
                self.view = 0
                return
            rows = self.settings_rows()
            per_page = 7
            total_pages = (len(rows) + per_page - 1) // per_page
            if py >= 416:
                if px < 320 and self.set_page > 0:
                    self.set_page -= 1
                    self.set_sel = self.set_page * per_page
                elif px >= 320 and self.set_page + 1 < total_pages:
                    self.set_page += 1
                    self.set_sel = self.set_page * per_page
                return
            vis = (py - 68) // 49
            idx = self.set_page * per_page + vis
            if 0 <= vis < per_page and 0 <= idx < len(rows):
                self.set_sel = idx
                self.adjust_setting(1)
            return

        if self.view == 5:  # AR Keypad
            if py < 60:
                self.view = 2
                return
            keys = [
                ["0", "1", "2", "3", "4", "5"],
                ["6", "7", "8", "9", "A", "B"],
                ["C", "D", "E", "F", "DEL", "CLR"],
            ]
            if 140 <= py < 368:
                r = (py - 140) // 76
                col = (px - 16) // 102
                if 0 <= r < 3 and 0 <= col < 6:
                    k = keys[r][col]
                    if k == "DEL":
                        self.ar_input = self.ar_input[:-1]
                    elif k == "CLR":
                        self.ar_input = ""
                    elif len(self.ar_input) < 12:
                        self.ar_input += k
                return
            if 386 <= py <= 456 and games:
                norm = cheats_mod.validate_ar_code(self.ar_input)
                if norm:
                    stem = games[self.sel]["name"]
                    cheats_mod.append_manual_code(stem, f"Manual AR ({norm})", norm)
                    self.ar_input = ""
                    self.load_game_cheats(stem)
                    self.cht_status = f"Added {norm}"
                    self.view = 2
                else:
                    self.ar_input = ""
            return

        if self.view == 2:  # Cheats
            if py < 60:
                self.view = 0
                return
            # Top action bar
            if 66 <= py <= 110 and games:
                stem = games[self.sel]["name"]
                bi = (px - 16) // 154
                if bi == 0:  # FETCH
                    matches = cheats_mod.find_remote_matches(stem)
                    if matches:
                        cheats_mod.download_cht(matches[0])
                        self.load_game_cheats(stem)
                    else:
                        self.cht_status = "No .cht match in libretro-database"
                elif bi == 1:  # ALL OFF
                    if self.cht_file:
                        cheats_mod.write_cht_enables(self.cht_file, {c["idx"]: False for c in self.cht_items})
                        self.load_game_cheats(stem)
                        self.cht_status = "All cheats turned OFF"
                elif bi == 2:  # + AR CODE
                    self.ar_input = ""
                    self.view = 5
                elif bi == 3:  # FILTER
                    order = ["", ":on", ":off"]
                    self.cht_filter = order[(order.index(self.cht_filter) + 1) % 3]
                    self.cht_page = 0
                return
            # Footer pagination
            shown = cheats_mod.filter_cheats(self.cht_items, self.cht_filter)
            per_page = 6
            total_pages = max(1, (len(shown) + per_page - 1) // per_page)
            if py >= 416:
                if px < 160 and self.cht_page > 0:
                    self.cht_page -= 1
                elif px >= 480 and self.cht_page + 1 < total_pages:
                    self.cht_page += 1
                return
            # Cheat rows
            vis = (py - 120) // 48
            idx = self.cht_page * per_page + vis
            if 0 <= vis < per_page and 0 <= idx < len(shown) and self.cht_file:
                item = shown[idx]
                item["enable"] = not item["enable"]
                cheats_mod.write_cht_enables(self.cht_file, {item["idx"]: item["enable"]})
                self.cht_sel = idx
            return

        # Library details view (bottom panel 640x480)
        if 18 <= py <= 58:
            for ti in range(3):
                bx = 120 + ti * 138
                if bx <= px <= bx + 130:
                    self.tab = ti
                    self.sel = 0
                    return
        if 228 <= py <= 290:
            if 16 <= px <= 312:
                self.view = 1
                return
            if 328 <= px <= 624 and games:
                self.load_game_cheats(games[self.sel]["name"])
                self.view = 2
                return
        if 312 <= py <= 386 and 16 <= px <= 624 and games:
            self.chosen = games[self.sel]["path"]
            self.running = False

    def run(self):
        ev = c.create_string_buffer(64)
        while self.running:
            self.draw()
            while self.poll_ev(ev):
                pass
            fds = [fd for fd in (self.ev_fd, self.ts_fd) if fd is not None]
            if fds:
                ready, _, _ = select.select(fds, [], [], 0.06)
                if self.ev_fd in ready:
                    data = os.read(self.ev_fd, 4096)
                    for off in range(0, len(data) - 23, 24):
                        _sec, _usec, etype, code, val = struct.unpack_from("qqHHi", data, off)
                        if etype == 1 and val in (0, 1):
                            self.handle_key(code, val == 1)
                        elif etype == 3 and code == 0x00:  # ABS_X -> D-left/right
                            cx = 0.5 * (self.ax_min + self.ax_max)
                            half = 0.5 * (self.ax_max - self.ax_min)
                            nx = (val - cx) / half if half > 1.0 else 0.0
                            wl, wr = (nx < -0.45), (nx > 0.45)
                            if wl != self.stick_l:
                                self.stick_l = wl
                                self.handle_key(546, wl)
                            if wr != self.stick_r:
                                self.stick_r = wr
                                self.handle_key(547, wr)
                        elif etype == 3 and code == 0x01:  # ABS_Y -> D-up/down
                            cy = 0.5 * (self.ay_min + self.ay_max)
                            half = 0.5 * (self.ay_max - self.ay_min)
                            ny = (val - cy) / half if half > 1.0 else 0.0
                            wu, wd = (ny < -0.45), (ny > 0.45)
                            if wu != self.stick_u:
                                self.stick_u = wu
                                self.handle_key(544, wu)
                            if wd != self.stick_d:
                                self.stick_d = wd
                                self.handle_key(545, wd)
                if self.ts_fd in ready:
                    data = os.read(self.ts_fd, 4096)
                    for off in range(0, len(data) - 23, 24):
                        _sec, _usec, etype, code, val = struct.unpack_from("qqHHi", data, off)
                        if etype == 3:  # EV_ABS
                            if code in (0x35, 0x00) and self.ts_max_x > self.ts_min_x:
                                self.ts_x = max(0, min(639, (val - self.ts_min_x) * 640 // (self.ts_max_x - self.ts_min_x)))
                            elif code in (0x36, 0x01) and self.ts_max_y > self.ts_min_y:
                                self.ts_y = max(0, min(479, (val - self.ts_min_y) * 480 // (self.ts_max_y - self.ts_min_y)))
                            elif code == 0x39:  # ABS_MT_TRACKING_ID
                                self.ts_down = (val >= 0)
                        elif etype == 1 and code == 330:  # BTN_TOUCH
                            self.ts_down = (val != 0)
                        elif etype == 0 and code == 0:  # SYN_REPORT
                            if self.ts_prev_down and not self.ts_down:
                                self.handle_touch_tap(self.ts_x, self.ts_y)
                            self.ts_prev_down = self.ts_down
            else:
                time.sleep(0.03)
        if self.ev_fd is not None:
            os.close(self.ev_fd)
        if self.ts_fd is not None:
            os.close(self.ts_fd)
        self.quit_ttf()
        self.quit_sdl()
        return self.chosen


def apply_perf_profile(profile: str) -> None:
    gov = "performance" if profile == "performance" else "schedutil"
    for p in (
        "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor",
        "/sys/class/devfreq/fde60000.gpu/governor",
    ):
        try:
            Path(p).write_text(gov)
        except OSError:
            pass


def show_error_screen(code: int, log_path: Path) -> None:
    """Readable error screen if scubasaturn exits unexpectedly."""
    try:
        tail = log_path.read_text(encoding="utf-8", errors="replace").splitlines()[-6:]
    except OSError:
        tail = ["Could not read log file."]
    try:
        os.environ["SDL_VIDEODRIVER"] = "dummy"
        os.environ["SDL_BANANA_PANELS"] = "side"
        sdl = c.CDLL("libSDL2-2.0.so.0")
        ttf = c.CDLL("libSDL2_ttf-2.0.so.0")
        P, I = c.c_void_p, c.c_int

        class Color(c.Structure):
            _fields_ = [("r", c.c_uint8), ("g", c.c_uint8), ("b", c.c_uint8), ("a", c.c_uint8)]

        class Rect(c.Structure):
            _fields_ = [("x", I), ("y", I), ("w", I), ("h", I)]

        sdl.SDL_Init(0x20)
        ttf.TTF_Init()
        win = sdl.SDL_CreateWindow(b"ScubaSaturn Error", 0, 0, 1280, 480, 1)
        r = sdl.SDL_CreateRenderer(win, -1, 1) or sdl.SDL_CreateRenderer(win, -1, 0)
        ttf.TTF_OpenFont.restype = P
        font = ttf.TTF_OpenFont(FONT_PATH, 18)
        ttf.TTF_RenderUTF8_Blended.restype = P
        ttf.TTF_RenderUTF8_Blended.argtypes = [P, c.c_char_p, Color]
        sdl.SDL_CreateTextureFromSurface.restype = P
        sdl.SDL_SetRenderDrawColor(r, 24, 18, 22, 255)
        sdl.SDL_RenderClear(r)
        y = 80
        lines = [f"ScubaSaturn exited with code {code}", f"Log: {log_path}", ""] + [l[:70] for l in tail]
        for ln in lines:
            if not font or not ln:
                y += 28
                continue
            s = ttf.TTF_RenderUTF8_Blended(font, ln.encode("utf-8"), Color(244, 240, 231, 255))
            if s:
                t = sdl.SDL_CreateTextureFromSurface(r, s)
                sdl.SDL_FreeSurface(s)
                tw, th = I(), I()
                sdl.SDL_QueryTexture(t, None, None, c.byref(tw), c.byref(th))
                sdl.SDL_RenderCopy(r, t, None, c.byref(Rect(40, y, tw.value, th.value)))
                sdl.SDL_DestroyTexture(t)
            y += 30
        sdl.SDL_RenderPresent(r)
        time.sleep(3.5)
        ttf.TTF_Quit()
        sdl.SDL_Quit()
    except Exception:
        pass


def merge_overrides(settings: dict) -> None:
    ov = USER / "config" / "scuba_overrides.conf"
    if not ov.is_file():
        return
    try:
        for line in ov.read_text(encoding="utf-8", errors="replace").splitlines():
            if "=" not in line:
                continue
            k, v = line.split("=", 1)
            k, v = k.strip(), v.strip()
            if k in ("swap", "frame_skip", "fps_overlay", "interlace_half", "dsp", "compute_shader"):
                settings[k] = (v == "1")
            elif k in ("aspect", "resolution", "cd_vol", "sfx_vol", "layout_preset", "language", "dash_blank"):
                settings[k] = int(v)
            elif k == "theme" and v in ("light", "dark", "auto"):
                settings[k] = v
        ov.unlink()
    except Exception:
        pass


def main() -> int:
    USER.mkdir(parents=True, exist_ok=True)
    for sub in ("config", "saves", "states", "screenshots", "logs", "boxart", "cheats", ".yabasanshiro/cheats"):
        (USER / sub).mkdir(parents=True, exist_ok=True)
    cheats_mod.sync_visible_dir()

    log = USER / "logs" / ("run-" + datetime.datetime.now().strftime("%Y%m%d-%H%M%S") + ".log")
    settings_path = USER / "config" / "scubasaturn.json"
    state_path = USER / "config" / "library_state.json"
    settings = load_json(settings_path, {"theme": "auto", "swap": False, "compute_shader": True, "dsp": True, "cd_vol": 100, "sfx_vol": 100})
    state = load_json(state_path, {"recent": [], "favorites": []})

    bl = BacklightGuard()
    log_line(log, f"ScubaSaturn launch {datetime.datetime.now().isoformat()}")

    try:
        while True:
            games = scan_games()
            lib = DualLibrary(games, state, settings)
            chosen = lib.run()
            save_json(settings_path, settings)
            save_json(state_path, state)
            if not chosen:
                log_line(log, "Exited from library")
                return 0

            rom_stem = Path(chosen).stem
            cheats_mod.sync_visible_dir()
            eff = dict(settings)
            gp = USER / "config" / "games" / f"{rom_stem}.json"
            eff.update(load_json(gp, {}))
            write_yaba_config(rom_stem, eff)

            rec = [p for p in state.get("recent", []) if p != chosen]
            rec.insert(0, chosen)
            state["recent"] = rec[:20]
            save_json(state_path, state)

            env = dict(os.environ)
            env["HOME"] = str(USER)
            env["SDL_VIDEODRIVER"] = "offscreen"
            env["SDL_BANANA_PANELS"] = "side"
            env["SDL_BANANA_TOP"] = os.environ.get("BANANA_TOP", "DSI-2")
            env["SDL_VIDEO_EGL_DRIVER"] = "libEGL.so.1"
            env["SDL_VIDEO_GL_DRIVER"] = "libGLESv2.so.2"
            env["SCUBA_STATS"] = "1"
            if eff.get("swap", False):
                env["SCUBA_SWAP"] = "1"
            else:
                env.pop("SCUBA_SWAP", None)
            if eff.get("fps_overlay", False):
                env["SCUBA_FPS_OVERLAY"] = "1"
            else:
                env.pop("SCUBA_FPS_OVERLAY", None)
            env["SCUBA_LAYOUT"] = str(int(eff.get("layout_preset", 0)))
            env["SCUBA_DEADZONE"] = str(int(eff.get("deadzone", 35)))
            env["SCUBA_SLOTS"] = str(int(eff.get("slot_count", 10)))
            env["SCUBA_CART"] = str(eff.get("cart", "4mb"))
            env["SCUBA_DASH_BLANK"] = str(int(eff.get("dash_blank", 0)) % 3)
            if eff.get("auto_save", False):
                env["SCUBA_AUTO_SAVE"] = "1"
            else:
                env.pop("SCUBA_AUTO_SAVE", None)
            if eff.get("auto_load", False):
                env["SCUBA_AUTO_LOAD"] = "1"
            else:
                env.pop("SCUBA_AUTO_LOAD", None)
            apply_perf_profile(eff.get("perf_profile", "balanced"))
            cv = boxart.cover_path(rom_stem)
            if cv.is_file():
                env["SCUBA_COVER"] = str(cv)
            else:
                env.pop("SCUBA_COVER", None)
            th = eff.get("theme", "auto")
            if th in ("light", "dark"):
                env["SCUBA_THEME"] = th
            else:
                env.pop("SCUBA_THEME", None)

            cmd = [str(HERE / "scubasaturn"), "-i", chosen, "-r", "3"]
            if not eff.get("frame_skip", False):
                cmd.append("-nf")
            if eff.get("use_bios", False):
                b = find_bios()
                if b:
                    cmd += ["-b", b]

            log_line(log, "Running: " + " ".join(cmd))
            t_start = time.time()
            with log.open("a", encoding="utf-8") as lf:
                proc = subprocess.run(cmd, env=env, stdout=lf, stderr=subprocess.STDOUT)
            elapsed = max(0, int(time.time() - t_start))
            pt = state.setdefault("playtime", {})
            pt[chosen] = int(pt.get(chosen, 0)) + elapsed
            save_json(state_path, state)
            log_line(log, f"EXIT={proc.returncode} elapsed={elapsed}s (returning to library)")
            merge_overrides(settings)
            save_json(settings_path, settings)
            if proc.returncode not in (0, -15, -2):
                show_error_screen(proc.returncode, log)
    except Exception as exc:
        log_line(log, f"ERROR: {exc}")
        return 1
    finally:
        bl.restore()


if __name__ == "__main__":
    sys.exit(main())
