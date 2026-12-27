#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn BananaOS launcher & Peel-style dual-screen library.

Layout:
  /data/banana/scubasaturn/{current,previous,runtime/<ver>,userdata/{config,saves,states,screenshots,logs}}
Games: /data/roms/saturn (.chd, .cue, .iso, .m3u)
BIOS:  /data/bios/saturn_bios.bin (optional; HLE works for most titles)
"""
import ctypes as c
import datetime
import json
import os
import select
import subprocess
import sys
import time
from pathlib import Path
import boxart
import cheats as cheats_mod

HERE = Path(__file__).resolve().parent
ROOT = Path(os.environ.get("SCUBA_ROOT", "/data/banana/scubasaturn"))
USER = ROOT / "userdata"
ROMS = Path("/data/roms/saturn")
BIOS_DIR = Path("/data/bios")
EXTS = {".chd", ".cue", ".iso", ".m3u"}
FONT_PATH = b"/usr/share/banana/banana/fonts/Inter-Regular.ttf"


def log_line(path: Path, text: str) -> None:
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("a", encoding="utf-8") as f:
            f.write(text + "\n")
    except OSError:
        pass


class BacklightGuard:
    """Save and restore both panel backlights on exit."""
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
        if not p.is_file():
            continue
        if p.name.startswith(".") or p.name.startswith("._"):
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
        if not p.is_file():
            continue
        if p.name.startswith(".") or p.name.startswith("._"):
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


class DualLibrary:
    """Peel-style 2-screen Saturn library (top: 4x2 grid, bottom: details + Play)."""
    def __init__(self, games: list, state: dict, settings: dict) -> None:
        self.games = games
        self.state = state
        self.settings = settings
        self.tab = 0  # 0=All, 1=Recent, 2=Favorites
        self.sel = 0
        self.page = 0
        self.tabs = ["All", "Recent", "Favorites"]
        self.running = True
        self.chosen = None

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
        self.cover_cache = {}
        self.cover_dirty = False
        self.cheat_status = ""
        boxart.download_all_missing_async(games, on_done=lambda n: setattr(self, "cover_dirty", n > 0))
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
        open_font = api(self.ttf, "TTF_OpenFont", P, c.c_char_p, I)
        self.f_title = open_font(FONT_PATH, 24)
        self.f_med = open_font(FONT_PATH, 18)
        self.f_sm = open_font(FONT_PATH, 14)

        self.ev_fd = None
        for p in sorted(Path("/sys/class/input").glob("event*/device/phys")):
            try:
                if "rocknix-singleadc-joypad" in p.read_text():
                    ev_name = p.parent.parent.name
                    self.ev_fd = os.open(f"/dev/input/{ev_name}", os.O_RDONLY | os.O_NONBLOCK)
                    break
            except OSError:
                pass
        self.select_held = False

    def palette(self):
        th = self.settings.get("theme", "auto")
        if th == "auto":
            th = detect_theme()
        if th == "light":
            return {
                "bg": (238, 234, 224), "card": (255, 252, 246), "border": (200, 194, 182),
                "ink": (32, 30, 39), "dim": (108, 102, 110), "accent": (210, 138, 0),
                "accent_ink": (255, 255, 255),
            }
        return {
            "bg": (18, 18, 24), "card": (30, 30, 40), "border": (64, 60, 74),
            "ink": (244, 240, 231), "dim": (152, 148, 162), "accent": (245, 184, 40),
            "accent_ink": (23, 23, 28),
        }

    def visible_games(self) -> list:
        favs = set(self.state.get("favorites", []))
        rec = self.state.get("recent", [])
        if self.tab == 2:
            return [g for g in self.games if g["path"] in favs]
        if self.tab == 1:
            by_path = {g["path"]: g for g in self.games}
            return [by_path[p] for p in rec if p in by_path]
        return self.games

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
        self.rect(12, 10, self.pw - 24, 44, pal["card"])
        self.rect(20, 17, 56, 30, pal["accent"])
        self.draw_text(self.f_med, "SAT", 30, 21, pal["accent_ink"])
        self.draw_text(self.f_title, "ScubaSaturn", 86, 17, pal["ink"])
        self.draw_text(self.f_sm, f"{len(games)} games", self.pw - 110, 24, pal["dim"])

        # Grid 4x2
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
            short = g["name"][:18]
            self.draw_text(self.f_sm, short, cx + 10, cy + 124, pal["ink"], cw - 20)
            if len(g["name"]) > 18:
                self.draw_text(self.f_sm, g["name"][18:36], cx + 10, cy + 142, pal["dim"], cw - 20)

        if not games:
            self.draw_text(self.f_med, "No Saturn games found in /data/roms/saturn", 90, 220, pal["dim"])
        self.draw_text(self.f_sm, "D-pad: Select   L/R: Tab   Y: Favorite", 16, self.h - 26, pal["dim"])

        # === BOTTOM PANEL (right half, x=self.pw): Tabs + details + Play ===
        ox = self.pw
        tx = ox + 120
        for ti, tname in enumerate(self.tabs):
            tw = 130
            bx = tx + ti * (tw + 8)
            active = (ti == self.tab)
            self.rect(bx, 18, tw, 40, pal["accent"] if active else pal["card"])
            self.draw_text(self.f_med, tname, bx + 28, 27, pal["accent_ink"] if active else pal["ink"])

        if games:
            g = games[self.sel]
            self.rect(ox + 16, 76, self.pw - 32, 130, pal["card"])
            self.rect(ox + 28, 90, 102, 102, pal["bg"])
            dtex = self.get_cover_tex(g["name"])
            if dtex:
                self.rcopy(self.r, dtex, None, c.byref(self.R(ox + 28, 90, 102, 102)))
            else:
                self.draw_text(self.f_med, g["ext"], ox + 56, 130, pal["accent"])
            self.draw_text(self.f_title, g["name"], ox + 146, 98, pal["ink"], self.pw - 180)
            info = "Multi-disc (.m3u)" if g["multi"] else f"Format: {g['ext']}"
            self.draw_text(self.f_sm, info, ox + 146, 138, pal["dim"])
            self.draw_text(self.f_sm, "Favorite: " + ("Yes" if g["path"] in favs else "No"), ox + 146, 162, pal["dim"])

        # Settings card
        self.rect(ox + 16, 222, self.pw - 32, 128, pal["card"])
        scr = "Bottom" if self.settings.get("swap", False) else "Top"
        th = self.settings.get("theme", "auto").capitalize()
        cs = "On" if self.settings.get("compute_shader", True) else "Off"
        bios = "Found" if find_bios() else "HLE"
        self.draw_text(self.f_med, f"Game Screen (X): {scr}", ox + 34, 240, pal["ink"])
        self.draw_text(self.f_med, f"Theme (SELECT): {th}", ox + 34, 272, pal["ink"])
        self.draw_text(self.f_med, f"Compute Shader: {cs}", ox + 34, 304, pal["ink"])
        self.draw_text(self.f_sm, f"BIOS: {bios}   |   Games: /data/roms/saturn", ox + 34, 328, pal["dim"])

        # Large Play button
        self.rect(ox + 16, 368, self.pw - 32, 66, pal["accent"])
        self.draw_text(self.f_title, "A   PLAY GAME", ox + self.pw // 2 - 80, 386, pal["accent_ink"])
        self.draw_text(self.f_sm, "B: Exit   X: Swap Screen   Y: Favorite   SELECT: Theme", ox + 110, self.h - 28, pal["dim"])

        self.present(self.r)

    def handle_key(self, code: int, down: bool) -> None:
        if code == 314:  # SELECT
            self.select_held = down
            if down:
                order = ["auto", "dark", "light"]
                cur = self.settings.get("theme", "auto")
                self.settings["theme"] = order[(order.index(cur) + 1) % 3]
            return
        if not down:
            return
        games = self.visible_games()
        if code == 310:  # L1
            self.tab = (self.tab + 2) % 3
            self.sel = 0
        elif code == 311:  # R1
            self.tab = (self.tab + 1) % 3
            self.sel = 0
        elif code == 546 and games:  # LEFT
            self.sel = (self.sel - 1) % len(games)
        elif code == 547 and games:  # RIGHT
            self.sel = (self.sel + 1) % len(games)
        elif code == 544 and games:  # UP
            self.sel = max(0, self.sel - 4)
        elif code == 545 and games:  # DOWN
            self.sel = min(len(games) - 1, self.sel + 4)
        elif code == 308 and games:  # Y = favorite
            p = games[self.sel]["path"]
            favs = set(self.state.get("favorites", []))
            if p in favs:
                favs.remove(p)
            else:
                favs.add(p)
            self.state["favorites"] = sorted(favs)
        elif code == 307:  # X = swap game screen
            self.settings["swap"] = not self.settings.get("swap", False)
        elif code in (305, 315) and games:  # A / Start = play
            self.chosen = games[self.sel]["path"]
            self.running = False
        elif code == 304:  # B = quit
            self.running = False

    def run(self):
        ev = c.create_string_buffer(64)
        while self.running:
            self.draw()
            while self.poll_ev(ev):
                pass
            if self.ev_fd is not None and select.select([self.ev_fd], [], [], 0.08)[0]:
                import struct
                data = os.read(self.ev_fd, 4096)
                for off in range(0, len(data) - 23, 24):
                    _sec, _usec, etype, code, val = struct.unpack_from("qqHHi", data, off)
                    if etype == 1 and val in (0, 1):
                        self.handle_key(code, val == 1)
            else:
                time.sleep(0.03)
        if self.ev_fd is not None:
            os.close(self.ev_fd)
        self.quit_ttf()
        self.quit_sdl()
        return self.chosen


def main() -> int:
    USER.mkdir(parents=True, exist_ok=True)
    for sub in ("config", "saves", "states", "screenshots", "logs", ".yabasanshiro"):
        (USER / sub).mkdir(parents=True, exist_ok=True)

    log = USER / "logs" / ("run-" + datetime.datetime.now().strftime("%Y%m%d-%H%M%S") + ".log")
    settings_path = USER / "config" / "scubasaturn.json"
    state_path = USER / "config" / "library_state.json"
    settings = load_json(settings_path, {"theme": "auto", "swap": False, "compute_shader": True})
    state = load_json(state_path, {"recent": [], "favorites": []})

    bl = BacklightGuard()
    log_line(log, f"ScubaSaturn launch {datetime.datetime.now().isoformat()}")

    try:
        games = scan_games()
        lib = DualLibrary(games, state, settings)
        chosen = lib.run()
        save_json(settings_path, settings)
        save_json(state_path, state)
        if not chosen:
            log_line(log, "Exited from library")
            return 0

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
        if settings.get("swap", False):
            env["SCUBA_SWAP"] = "1"
        else:
            env.pop("SCUBA_SWAP", None)
        th = settings.get("theme", "auto")
        if th in ("light", "dark"):
            env["SCUBA_THEME"] = th
        else:
            env.pop("SCUBA_THEME", None)

        cmd = [str(HERE / "scubasaturn"), "-i", chosen, "-r", "3", "-nf"]
        log_line(log, "Running: " + " ".join(cmd))
        with log.open("a", encoding="utf-8") as lf:
            proc = subprocess.run(cmd, env=env, stdout=lf, stderr=subprocess.STDOUT)
        log_line(log, f"EXIT={proc.returncode}")
        return proc.returncode
    except Exception as exc:
        log_line(log, f"ERROR: {exc}")
        return 1
    finally:
        bl.restore()


if __name__ == "__main__":
    sys.exit(main())
