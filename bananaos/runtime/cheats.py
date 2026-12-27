#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn cheat fetcher & cache (libretro-database Sega Saturn .cht).

Uses the GitHub recursive tree index (cached in userdata/.yabasanshiro/cheats/_index.json)
for reliable loose matching across all Sega Saturn .cht files.
Downloads only the selected game's .cht file. Never silently applies another game's codes.
"""
import json
import re
import shutil
import urllib.parse
import urllib.request
from pathlib import Path

RAW_BASE = "https://raw.githubusercontent.com/libretro/libretro-database/master/cht/Sega%20-%20Saturn/"
TREE_URL = "https://api.github.com/repos/libretro/libretro-database/git/trees/master?recursive=1"
USER_CHEAT_DIR = Path("/data/banana/scubasaturn/userdata/cheats")
CHEAT_DIR = Path("/data/banana/scubasaturn/userdata/.yabasanshiro/cheats")
CACHE_IDX = CHEAT_DIR / "_index.json"
UA = {"User-Agent": "ScubaSaturn/0.1", "Accept": "application/vnd.github+json"}


def sync_visible_dir() -> None:
    """Mirror .cht files between visible userdata/cheats/ and core .yabasanshiro/cheats/."""
    USER_CHEAT_DIR.mkdir(parents=True, exist_ok=True)
    CHEAT_DIR.mkdir(parents=True, exist_ok=True)
    for src_dir, dst_dir in ((USER_CHEAT_DIR, CHEAT_DIR), (CHEAT_DIR, USER_CHEAT_DIR)):
        for p in src_dir.glob("*.cht"):
            dst = dst_dir / p.name
            try:
                if not dst.is_file() or p.stat().st_mtime > dst.stat().st_mtime:
                    shutil.copy2(p, dst)
            except OSError:
                pass


def norm_key(name: str) -> str:
    n = re.sub(r"[\(\[].*?[\)\]]", "", name)
    return re.sub(r"[^a-z0-9]", "", n.lower())


def list_local(rom_stem: str) -> list:
    sync_visible_dir()
    if not CHEAT_DIR.is_dir():
        return []
    gk = norm_key(rom_stem)
    return [p for p in sorted(CHEAT_DIR.glob("*.cht")) if norm_key(p.stem) == gk]


def list_all_local() -> list:
    if not CHEAT_DIR.is_dir():
        return []
    return [p for p in sorted(CHEAT_DIR.glob("*.cht"))]


def filter_cheats(items: list, query: str) -> list:
    if not query:
        return list(items)
    q = query.strip().lower()
    if q == ":on":
        return [c for c in items if c.get("enable")]
    if q == ":off":
        return [c for c in items if not c.get("enable")]
    return [c for c in items if q in c.get("desc", "").lower() or q in c.get("code", "").lower()]


def validate_ar_code(code: str) -> str:
    """Normalize and validate Saturn Action Replay code (e.g. '160FF000 0000')."""
    s = re.sub(r"[^0-9A-Fa-f\s+]", "", code or "").upper()
    s = re.sub(r"\s+", " ", s).strip()
    if not s:
        return ""
    parts = [p.strip() for p in s.split("+") if p.strip()]
    norm = []
    for p in parts:
        hx = re.sub(r"\s+", "", p)
        if len(hx) == 12:
            norm.append(f"{hx[:8]} {hx[8:]}")
        elif len(hx) == 8:
            norm.append(f"{hx[:8]} 0000")
        else:
            return ""
    return "+".join(norm)


def fetch_index(force: bool = False) -> list:
    CHEAT_DIR.mkdir(parents=True, exist_ok=True)
    if CACHE_IDX.is_file() and not force:
        try:
            data = json.loads(CACHE_IDX.read_text(encoding="utf-8"))
            if isinstance(data, list) and data:
                return data
        except Exception:
            pass
    try:
        req = urllib.request.Request(TREE_URL, headers=UA)
        with urllib.request.urlopen(req, timeout=25) as r:
            obj = json.loads(r.read().decode("utf-8"))
        prefix = "cht/Sega - Saturn/"
        names = [
            it["path"][len(prefix):]
            for it in obj.get("tree", [])
            if isinstance(it, dict)
            and it.get("path", "").startswith(prefix)
            and it.get("path", "").lower().endswith(".cht")
        ]
        if names:
            CACHE_IDX.write_text(json.dumps(names), encoding="utf-8")
        return names
    except Exception:
        return []


def find_remote_matches(rom_stem: str) -> list:
    gk = norm_key(rom_stem)
    if not gk:
        return []
    names = fetch_index()
    exact = [n for n in names if norm_key(Path(n).stem) == gk]
    if exact:
        return exact
    return [n for n in names if gk in norm_key(Path(n).stem)][:20]


def download_cht(filename: str) -> Path:
    CHEAT_DIR.mkdir(parents=True, exist_ok=True)
    url = RAW_BASE + urllib.parse.quote(filename)
    dest = CHEAT_DIR / filename
    req = urllib.request.Request(url, headers=UA)
    with urllib.request.urlopen(req, timeout=12) as r:
        data = r.read()
    tmp = dest.with_suffix(".tmp")
    tmp.write_bytes(data)
    tmp.replace(dest)
    sync_visible_dir()
    return dest


def parse_cht(path: Path) -> list:
    """Parse a libretro .cht file into list of dicts {idx, desc, code, enable}."""
    txt = path.read_text(encoding="utf-8", errors="replace")
    entries = {}
    for m in re.finditer(r'^cheat(\d+)_(desc|code|enable)\s*=\s*(?:"([^"]*)"|(true|false))', txt, re.M):
        idx = int(m.group(1))
        key = m.group(2)
        val = m.group(3) if m.group(3) is not None else m.group(4)
        e = entries.setdefault(idx, {"idx": idx, "desc": f"Cheat {idx+1}", "code": "", "enable": False})
        if key == "enable":
            e["enable"] = (val.lower() == "true")
        else:
            e[key] = val
    return [entries[k] for k in sorted(entries)]


def write_cht_enables(path: Path, enables: dict) -> None:
    txt = path.read_text(encoding="utf-8", errors="replace")
    for idx, on in enables.items():
        pat = rf"^(cheat{idx}_enable\s*=\s*)(true|false)"
        rep = rf"\1{'true' if on else 'false'}"
        if re.search(pat, txt, re.M):
            txt = re.sub(pat, rep, txt, flags=re.M)
    path.write_text(txt, encoding="utf-8")


def append_manual_code(rom_stem: str, desc: str, code: str) -> Path:
    CHEAT_DIR.mkdir(parents=True, exist_ok=True)
    dest = CHEAT_DIR / f"{rom_stem}.cht"
    existing = dest.read_text(encoding="utf-8", errors="replace") if dest.is_file() else ""
    m = re.findall(r"^cheat(\d+)_code", existing, re.M)
    idx = (max(int(x) for x in m) + 1) if m else 0
    block = (
        f'\ncheat{idx}_desc = "{desc}"\n'
        f'cheat{idx}_code = "{code}"\n'
        f'cheat{idx}_enable = true\n'
    )
    total = idx + 1
    if re.search(r"^cheats\s*=", existing, re.M):
        existing = re.sub(r"^cheats\s*=\s*\d+", f"cheats = {total}", existing, flags=re.M)
    else:
        existing = f"cheats = {total}\n" + existing
    dest.write_text(existing + block, encoding="utf-8")
    sync_visible_dir()
    return dest
