#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn background cover art fetcher & cache (libretro thumbnails).

Source: https://thumbnails.libretro.com/Sega - Saturn/Named_Boxarts/<Name>.png
Never overwrites user-chosen covers (marked with <stem>.custom).
Never stalls the UI or blocks startup when offline.
"""
import re
import threading
import urllib.parse
import urllib.request
from pathlib import Path

BASE_URL = "https://thumbnails.libretro.com/Sega%20-%20Saturn/Named_Boxarts/"
BOXART_DIR = Path("/data/banana/scubasaturn/userdata/boxart")
UA = {"User-Agent": "ScubaSaturn/0.1"}


def sanitize_libretro_name(name: str) -> str:
    return re.sub(r'[&*/:`<>?\\|"]', "_", name)


def strip_tags(name: str) -> str:
    n = re.sub(r"[\(\[].*?[\)\]]", "", name)
    return re.sub(r"[^a-z0-9]", "", n.lower())


def cover_path(rom_stem: str) -> Path:
    return BOXART_DIR / f"{rom_stem}.png"


def is_custom(rom_stem: str) -> bool:
    return (BOXART_DIR / f"{rom_stem}.custom").is_file()


def candidate_names(rom_stem: str) -> list:
    clean = sanitize_libretro_name(rom_stem)
    base = re.sub(r"\s*[\(\[].*?[\)\]]", "", rom_stem).strip()
    cands = [clean]
    if base and base != clean:
        for reg in ("(USA)", "(Europe)", "(Japan)"):
            cands.append(f"{sanitize_libretro_name(base)} {reg}")
    return cands


def download_cover(rom_stem: str, force: bool = False) -> bool:
    BOXART_DIR.mkdir(parents=True, exist_ok=True)
    dest = cover_path(rom_stem)
    if dest.is_file() and (not force or is_custom(rom_stem)):
        return True
    for cand in candidate_names(rom_stem):
        url = BASE_URL + urllib.parse.quote(cand + ".png")
        try:
            req = urllib.request.Request(url, headers=UA)
            with urllib.request.urlopen(req, timeout=8) as r:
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
