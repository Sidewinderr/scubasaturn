#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn updater (exFAT-friendly, no symlinks).

Layout:
  <ROOT>/runtime/<version>/   scubasaturn, run.py, scubasaturn_update.py, VERSION
  <ROOT>/current              active version text file
  <ROOT>/previous             previous version text file (rollback kept)
  <ROOT>/userdata/            settings, saves, states, screenshots, logs (never wiped)
"""
import hashlib
import json
import os
import shutil
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

REPO = "scubasaturn/scubasaturn"  # Update once repository is published
API = f"https://api.github.com/repos/{REPO}/releases/latest"
ROOT = Path(os.environ.get("SCUBA_ROOT", "/data/banana/scubasaturn"))
TILES = Path("/data/store/tiles")
TILE = "ScubaSaturn.sh"
UA = {"User-Agent": "ScubaSaturn-updater", "Accept": "application/vnd.github+json"}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def place(release_dir: Path) -> str:
    vdirs = [p for p in (release_dir / "runtime").iterdir() if p.is_dir()]
    if len(vdirs) != 1:
        raise RuntimeError("Release package must contain exactly one runtime/<version> directory")
    src = vdirs[0]
    ver = src.name
    (ROOT / "runtime").mkdir(parents=True, exist_ok=True)
    dst = ROOT / "runtime" / ver
    with tempfile.TemporaryDirectory(prefix=".install-", dir=ROOT) as tmp:
        staged = Path(tmp) / "runtime"
        shutil.copytree(src, staged)
        if dst.exists():
            shutil.rmtree(dst)
        staged.rename(dst)
    cur_file = ROOT / "current"
    prev_file = ROOT / "previous"
    old = cur_file.read_text().strip() if cur_file.is_file() else ""
    if old and old != ver:
        prev_file.write_text(old + "\n")
    cur_file.write_text(ver + "\n")
    if TILES.is_dir() and (release_dir / "tiles" / TILE).is_file():
        shutil.copyfile(release_dir / "tiles" / TILE, TILES / TILE)
    print(f"RESULT installed {ver} ScubaSaturn {ver} installed", flush=True)
    return ver


def main() -> int:
    if "--setup" in sys.argv:
        place(Path(sys.argv[sys.argv.index("--setup") + 1]))
        return 0
    if "--check" in sys.argv:
        try:
            req = urllib.request.Request(API, headers=UA)
            rel = json.loads(urllib.request.urlopen(req, timeout=15).read().decode())
            print("RESULT latest " + rel.get("tag_name", "?"), flush=True)
            return 0
        except Exception as exc:
            print(f"RESULT error 0 {exc}", flush=True)
            return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
