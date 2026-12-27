#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn background cover art fetcher & cache (libretro-thumbnails).

Fetches Named_Boxarts from thumbnails.libretro.com using the cached
libretro-thumbnails/Sega_-_Saturn file index for accurate loose matching.
Never overwrites user-chosen covers (marked with <stem>.custom).
Never stalls the UI or blocks startup when offline.
"""
import json
import re
import threading
import urllib.parse
import urllib.request
from pathlib import Path

BASE_URL = "https://thumbnails.libretro.com/Sega%20-%20Saturn/Named_Boxarts/"
TREE_URL = "https://api.github.com/repos/libretro-thumbnails/Sega_-_Saturn/git/trees/master?recursive=1"
RAW_FALLBACK = "https://raw.githubusercontent.com/libretro-thumbnails/Sega_-_Saturn/master/Named_Boxarts/"
BOXART_DIR = Path("/data/banana/scubasaturn/userdata/boxart")
INDEX_FILE = BOXART_DIR / "_index.json"
UA = {"User-Agent": "ScubaSaturn/0.1"}


def norm_key(name: str) -> str:
    n = re.sub(r"[\(\[].*?[\)\]]", "", name)
    return re.sub(r"[^a-z0-9]", "", n.lower())


def cover_path(rom_stem: str) -> Path:
    return BOXART_DIR / f"{rom_stem}.png"


def is_custom(rom_stem: str) -> bool:
    return (BOXART_DIR / f"{rom_stem}.custom").is_file()


def load_index(force: bool = False) -> list:
    BOXART_DIR.mkdir(parents=True, exist_ok=True)
    if INDEX_FILE.is_file() and not force:
        try:
            data = json.loads(INDEX_FILE.read_text(encoding="utf-8"))
            if isinstance(data, list) and data:
                return data
        except Exception:
            pass
    try:
        req = urllib.request.Request(TREE_URL, headers=UA)
        with urllib.request.urlopen(req, timeout=20) as r:
            obj = json.loads(r.read().decode("utf-8"))
        prefix = "Named_Boxarts/"
        names = [
            it["path"][len(prefix):]
            for it in obj.get("tree", [])
            if isinstance(it, dict)
            and it.get("path", "").startswith(prefix)
            and it.get("path", "").lower().endswith(".png")
        ]
        if names:
            INDEX_FILE.write_text(json.dumps(names), encoding="utf-8")
        return names
    except Exception:
        return []


def score_match(rom_stem: str, filename: str) -> int:
    rk = norm_key(rom_stem)
    fk = norm_key(Path(filename).stem)
    if not rk or not fk:
        return -1
    score = 0
    if fk == rk:
        score += 100
    elif rk in fk:
        score += 50 - min(30, abs(len(fk) - len(rk)))
    else:
        return -1
    low_f = filename.lower()
    low_r = rom_stem.lower()
    for reg in ("usa", "europe", "japan"):
        if reg in low_r and reg in low_f:
            score += 20
    if "usa" in low_f:
        score += 5
    elif "europe" in low_f:
        score += 3
    elif "japan" in low_f:
        score += 1
    return score


def find_best_matches(rom_stem: str, index: list) -> list:
    scored = []
    for name in index:
        sc = score_match(rom_stem, name)
        if sc >= 0:
            scored.append((sc, name))
    scored.sort(key=lambda x: (-x[0], x[1]))
    return [name for _sc, name in scored[:10]]


def download_cover(rom_stem: str, force: bool = False) -> bool:
    BOXART_DIR.mkdir(parents=True, exist_ok=True)
    dest = cover_path(rom_stem)
    if dest.is_file() and (not force or is_custom(rom_stem)):
        return True
    index = load_index()
    cands = find_best_matches(rom_stem, index)
    if not cands:
        return False
    for name in cands[:3]:
        encoded = urllib.parse.quote(name)
        for base in (BASE_URL, RAW_FALLBACK):
            try:
                req = urllib.request.Request(base + encoded, headers=UA)
                with urllib.request.urlopen(req, timeout=12) as r:
                    data = r.read()
                if data[:8] == b"\x89PNG\r\n\x1a\n" and len(data) > 512:
                    tmp = dest.with_suffix(".tmp")
                    tmp.write_bytes(data)
                    tmp.replace(dest)
                    return True
            except Exception:
                continue
    return False


def download_all_missing_async(games: list, on_done=None) -> threading.Thread:
    def worker():
        updated = 0
        for g in games:
            stem = Path(g["path"]).stem
            if not cover_path(stem).is_file():
                if download_cover(stem):
                    updated += 1
        if on_done:
            try:
                on_done(updated)
            except Exception:
                pass

    th = threading.Thread(target=worker, daemon=True)
    th.start()
    return th
