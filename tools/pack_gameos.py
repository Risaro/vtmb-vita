"""Package both Vita editions with the installer matching the pinned GameOS SDK."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile


VERSION = "v1.1.5"
URL = f"https://github.com/shoui520/PSP2-GameOS/releases/download/{VERSION}/GameOS.vpk"
SHA256 = "e3e0d75eab72aa2b146a6f2e9cdd4cb32fac9623a26b65650181a02ce1bb68c6"
CACHE = Path(__file__).resolve().parents[1] / "build" / "gameos" / f"GameOS-{VERSION}.vpk"


def verify(path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != SHA256:
        raise SystemExit(f"{path}: expected the official GameOS {VERSION} VPK (SHA-256 mismatch)")


def installer():
    path = Path(os.environ.get("GAMEOS_VPK", CACHE))
    if "GAMEOS_VPK" in os.environ or path.exists():
        verify(path)
        return path
    CACHE.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=CACHE.parent) as tmp:
        download = Path(tmp) / "GameOS.vpk"
        subprocess.run(["curl", "-fsSL", "--proto", "=https", "--retry", "2",
                        "--max-time", "180", "-o", download, URL], check=True)
        verify(download)
        download.replace(CACHE)
    return CACHE


def pack(out):
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        stage = Path(tmp)
        with zipfile.ZipFile(installer()) as manager:
            # Only the SDK installer files. The game keeps its own SELF and title ID.
            files = [p for p in manager.namelist() if p.startswith("data/") and not p.endswith("/")]
            manager.extractall(stage, members=files)
        for suffix in ("", "_ru"):
            target = stage / f"vtmb{suffix}.vpk"
            subprocess.run(["vita-pack-vpk", "-s", out / f"param{suffix}.sfo",
                            "-b", out / "eboot.bin", "-a", f"{stage}/data=gameos_data",
                            target], check=True)
        for filename in ("vtmb.vpk", "vtmb_ru.vpk"):
            (stage / filename).replace(out / filename)
        print(f"Included GameOS {VERSION} installer ({len(files)} files per VPK)")


if __name__ == "__main__":
    pack(Path(sys.argv[1]))
