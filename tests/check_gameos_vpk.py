"""Verify the bundled installer and title-specific files after a GAMEOS=1 build."""
from pathlib import Path
import os
import sys
import zipfile


def check(out, release):
    with zipfile.ZipFile(release) as source:
        expected = {"gameos_" + p: source.read(p) for p in source.namelist()
                    if p.startswith("data/") and not p.endswith("/")}
    assert "gameos_data/gameos_loader.skprx" in expected
    for fw in ("fw360", "fw365"):
        assert expected[f"gameos_data/{fw}/gameos.skprx"]
    expected["eboot.bin"] = (out / "eboot.bin").read_bytes()
    titles = (b"VTMB00461",b"VTMB00462") if os.getenv("ARCH_BENCH")=="1" else (b"VTMB00001",b"VTMB00002")
    if os.getenv("ARCH_BENCH")=="1" and os.getenv("ARCH_ITERATOR")=="1":
        titles = (b"VTMB00463",b"VTMB00464")
    if os.getenv("SCENE_BENCH")=="1" and os.getenv("ARCH_BENCH")=="1":
        titles = (b"VTMB00465",b"VTMB00466")
    for suffix, title in zip(("","_ru"),titles):
        expected["sce_sys/param.sfo"] = (out / f"param{suffix}.sfo").read_bytes()
        assert title in expected["sce_sys/param.sfo"]
        path = out / f"vtmb{suffix}.vpk"
        with zipfile.ZipFile(path) as game:
            assert sorted(game.namelist()) == sorted(expected), path
            for name, content in expected.items():
                assert game.read(name) == content, (path, name)
        print(f"{path}: {title.decode()}, all {len(expected)} files match")


if __name__ == "__main__":
    check(Path(sys.argv[1]), Path(sys.argv[2]))
