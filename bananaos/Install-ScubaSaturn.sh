#!/bin/sh
# Install ScubaSaturn (dual-screen Sega Saturn emulator, Panfrost GLES 3.1) on BananaOS.
# Copy this single file into /data/store/tiles and run it from Apps.
# Downloads the latest release, verifies SHA-256, installs under /data/banana/scubasaturn,
# adds the "ScubaSaturn" tile, and removes itself.
# Games: /data/roms/saturn (.chd .cue .iso .m3u). BIOS (optional): /data/bios/saturn_bios.bin.
R=/data/banana/scubasaturn
W=$R/downloads
mkdir -p "$W"
exec > "$W/install.log" 2>&1
python3 - "$0" <<'PYEOF'
import hashlib, json, os, shutil, sys, tarfile, urllib.request
from pathlib import Path

SELF = Path(sys.argv[1])
R = Path('/data/banana/scubasaturn')
W = R / 'downloads'
REPO = 'scubasaturn/scubasaturn'  # Update once repository is public
UA = {'User-Agent': 'ScubaSaturn-installer'}

try:
    rel = json.loads(urllib.request.urlopen(urllib.request.Request(
        f'https://api.github.com/repos/{REPO}/releases/latest', headers=UA), timeout=20).read())
    tag = rel['tag_name'].lstrip('v')
    assets = {a['name']: a['browser_download_url'] for a in rel['assets']}
    name = f'scubasaturn-{tag}-bananaos-aarch64.tar.gz'
    urllib.request.urlretrieve(assets[name], W / name)
    want = urllib.request.urlopen(urllib.request.Request(assets[name + '.sha256'], headers=UA), timeout=20).read().decode().split()[0]
    h = hashlib.sha256()
    with open(W / name, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    if h.hexdigest() != want:
        raise RuntimeError('SHA-256 mismatch — download corrupted')
    shutil.rmtree(W / 'pkg', ignore_errors=True)
    with tarfile.open(W / name) as t:
        t.extractall(W / 'pkg', filter='data')
    import subprocess
    tool = next((W / 'pkg' / 'runtime').iterdir()) / 'scubasaturn_update.py'
    subprocess.run([sys.executable, str(tool), '--setup', str(W / 'pkg')], check=True,
                   env={**os.environ, 'SCUBA_ROOT': str(R)})
    shutil.rmtree(W, ignore_errors=True)
    SELF.unlink(missing_ok=True)
except Exception as exc:
    print('ERROR:', exc, flush=True)
    sys.exit(1)
PYEOF
