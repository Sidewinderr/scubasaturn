#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn cheat fetcher & cache (libretro-database Sega Saturn .cht).

Downloads only the selected game's .cht file from libretro/libretro-database
into userdata/.yabasanshiro/cheats/ (the path yabasanshiro-pirry loads).
Never silently applies another game's codes.
"""
import json
import re
import urllib.parse
import urllib.request
from pathlib import Path

RAW_BASE = "https://raw.githubusercontent.com/libretro/libretro-database/master/cht/Sega%20-%20Saturn/"
API_DIR = "https://api.github.com/repos/libretro/libretro-database/contents/cht/Sega%20-%20Saturn"
CHEAT_DIR = Path("/data/banana/scubasaturn/userdata/.yabasanshiro/cheats")
CACHE_IDX = CHEAT_DIR / "_index.json"
UA = {"User-Agent": "ScubaSaturn/0.1", "Accept": "application/vnd.github+json"}


def norm_key(name: str) -> str:
    n = re.sub(r"[\(\[].*?[\)\]]", "", name)
    return re.sub(r"[^a-z0-9]", "", n.lower())


def list_local(rom_stem: str) -> list:
    if not CHEAT_DIR.is_dir():
        return []
    gk = norm_key(rom_stem)
    return [p for p in sorted(CHEAT_DIR.glob("*.cht")) if norm_key(p.stem) == gk]


def fetch_index(force: bool = False) -> list:
    CHEAT_DIR.mkdir(parents=True, exist_ok=True)
    if CACHE_IDX.is_file() and not force:
        try:
            return json.loads(CACHE_IDX.read_text(encoding="utf-8"))
        except Exception:
            pass
    try:
        req = urllib.request.Request(API_DIR, headers=UA)
        with urllib.request.urlopen(req, timeout=12) as r:
            items = json.loads(r.read().decode("utf-8"))
            names = [it["name"] for it in items if isinstance(it, dict) and it.get("name", "").endswith(".cht")]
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
    return dest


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
    return dest
