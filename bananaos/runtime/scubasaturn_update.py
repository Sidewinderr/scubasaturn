#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""ScubaSaturn GitHub updater (exFAT-friendly, no symlinks).

Layout:
  <ROOT>/runtime/<version>/   scubasaturn, run.py, boxart.py, cheats.py,
                              scubasaturn_update.py, icon.png, VERSION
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

REPO = "Sidewinderr/scubasaturn"
API = f"https://api.github.com/repos/{REPO}/releases/latest"
ROOT = Path(os.environ.get("SCUBA_ROOT", "/data/banana/scubasaturn"))
TILES = Path("/data/store/tiles")
TILE = "ScubaSaturn.sh"
UA = {"User-Agent": "ScubaSaturn-updater/0.1", "Accept": "application/vnd.github+json"}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def current_version() -> str:
    cur = ROOT / "current"
    if cur.is_file():
        return cur.read_text(encoding="utf-8", errors="replace").strip()
    ver = Path(__file__).resolve().parent / "VERSION"
    if ver.is_file():
        return ver.read_text(encoding="utf-8", errors="replace").strip()
    return "0.0.0"


def ensure_gamelist() -> None:
    gl = TILES / "gamelist.xml"
    if not gl.is_file():
        return
    try:
        txt = gl.read_text(encoding="utf-8", errors="replace")
        if "ScubaSaturn.sh" in txt or "</gameList>" not in txt:
            return
        shutil.copy2(gl, gl.with_suffix(".xml.bak"))
        entry = (
            "\t<game>\n"
            "\t\t<path>./ScubaSaturn.sh</path>\n"
            "\t\t<name>ScubaSaturn</name>\n"
            "\t\t<desc>Dual-screen Sega Saturn emulator for Anbernic RG DS (BananaOS, Panfrost GLES 3.1).</desc>\n"
            "\t\t<image>./images/scubasaturn-icon.png</image>\n"
            "\t\t<genre>Emulator</genre>\n"
            "\t\t<players>1</players>\n"
            "\t</game>\n"
        )
        gl.write_text(txt.replace("</gameList>", entry + "</gameList>"), encoding="utf-8")
    except OSError:
        pass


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
    for fn in ("scubasaturn", "run.py", "boxart.py", "cheats.py", "scubasaturn_update.py"):
        fp = dst / fn
        if fp.is_file():
            os.chmod(fp, 0o755)
    cur_file = ROOT / "current"
    prev_file = ROOT / "previous"
    old = cur_file.read_text().strip() if cur_file.is_file() else ""
    if old and old != ver:
        prev_file.write_text(old + "\n")
    cur_file.write_text(ver + "\n")
    if TILES.is_dir():
        if (release_dir / "tiles" / TILE).is_file():
            shutil.copyfile(release_dir / "tiles" / TILE, TILES / TILE)
            os.chmod(TILES / TILE, 0o755)
        icon_src = release_dir / "tiles" / "images" / "scubasaturn-icon.png"
        if icon_src.is_file():
            (TILES / "images").mkdir(parents=True, exist_ok=True)
            shutil.copyfile(icon_src, TILES / "images" / "scubasaturn-icon.png")
        ensure_gamelist()
    print(f"RESULT installed {ver} ScubaSaturn {ver} installed", flush=True)
    return ver


def fetch_latest() -> dict:
    req = urllib.request.Request(API, headers=UA)
    return json.loads(urllib.request.urlopen(req, timeout=15).read().decode("utf-8"))


def install_latest() -> str:
    rel = fetch_latest()
    tag = rel["tag_name"].lstrip("v")
    assets = {a["name"]: a["browser_download_url"] for a in rel.get("assets", [])}
    name = f"scubasaturn-{tag}-bananaos-aarch64.tar.gz"
    if name not in assets or (name + ".sha256") not in assets:
        raise RuntimeError(f"Release {tag} is missing expected asset {name}")
    w = ROOT / "downloads"
    w.mkdir(parents=True, exist_ok=True)
    try:
        pkg = w / name
        urllib.request.urlretrieve(assets[name], pkg)
        want = urllib.request.urlopen(
            urllib.request.Request(assets[name + ".sha256"], headers=UA), timeout=20
        ).read().decode().split()[0]
        got = sha256(pkg)
        if got != want:
            raise RuntimeError(f"SHA-256 mismatch (got {got[:12]}, want {want[:12]})")
        extract_dir = w / "pkg"
        shutil.rmtree(extract_dir, ignore_errors=True)
        with tarfile.open(pkg) as t:
            t.extractall(extract_dir, filter="data")
        return place(extract_dir)
    finally:
        shutil.rmtree(w, ignore_errors=True)


def rollback() -> str:
    cur_file = ROOT / "current"
    prev_file = ROOT / "previous"
    if not prev_file.is_file():
        raise RuntimeError("No previous version recorded")
    old = cur_file.read_text().strip() if cur_file.is_file() else ""
    prev = prev_file.read_text().strip()
    if not (ROOT / "runtime" / prev / "run.py").is_file():
        raise RuntimeError(f"Previous runtime {prev} not found")
    cur_file.write_text(prev + "\n")
    if old:
        prev_file.write_text(old + "\n")
    print(f"RESULT rollback {prev} Rolled back to {prev}", flush=True)
    return prev


def main() -> int:
    try:
        if "--setup" in sys.argv:
            place(Path(sys.argv[sys.argv.index("--setup") + 1]))
            return 0
        if "--check" in sys.argv:
            rel = fetch_latest()
            latest = rel.get("tag_name", "").lstrip("v")
            cur = current_version()
            if latest and latest != cur:
                print(f"RESULT update {latest} Update available: v{cur} -> v{latest}", flush=True)
            else:
                print(f"RESULT uptodate {cur} Up to date (v{cur})", flush=True)
            return 0
        if "--install" in sys.argv:
            install_latest()
            return 0
        if "--rollback" in sys.argv:
            rollback()
            return 0
    except Exception as exc:
        print(f"RESULT error 0 {exc}", flush=True)
        return 1
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main())
