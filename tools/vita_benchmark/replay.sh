#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
bench=build/bench
ref=${1:-cpu46}
out=${2:-cpu46replay}
for name in "$ref" "$out"; do
    case "$name" in ''|.|..|*[!A-Za-z0-9._-]*) exit 2;; esac
done
(cd "$bench/$ref" && sha256sum -c artifacts.sha256)
sha256sum --quiet -c "$bench/$ref/modules.sha256"
grep -E '  (runtime|third_party)/' "$bench/$ref/source.sha256" | sha256sum --quiet -c -
if [ ! -e "$bench/$out" ]; then
    X87_OUT=$(sed -n 's/^X87_OUT=//p' "$bench/$ref/build.info")
    VITA_MACRO_ROOT=$(sed -n 's/^VITA_MACRO_ROOT=//p' "$bench/$ref/build.info")
    if [ -z "$VITA_MACRO_ROOT" ]; then
        VITA_MACRO_ROOT=$(strings "$bench/$ref/source/build/runtime-vita-gameos/obj/bl_gdi.o" |
            sed -n 's@/runtime/\.\./third_party/stb/stb_truetype.h$@@p' | head -1)
    fi
    test -n "$X87_OUT" && test -n "$VITA_MACRO_ROOT" || exit 2
    case "$VITA_MACRO_ROOT" in *[!A-Za-z0-9._/-]*) exit 2;; esac
    export X87_OUT VITA_MACRO_ROOT
    sh tools/vita_benchmark/build.sh "$out"
fi
(cd "$bench/$out" && sha256sum -c artifacts.sha256)
cmp "$bench/$ref/modules.sha256" "$bench/$out/modules.sha256"
for file in vtmb.elf vtmb.velf eboot.bin; do
    cmp "$bench/$ref/$file" "$bench/$out/$file"
done
python3 - "$bench/$ref" "$bench/$out" <<'PY'
from pathlib import Path
import sys
import zipfile
a,b=map(Path,sys.argv[1:])
for name in ("vtmb.vpk","vtmb_ru.vpk"):
    with zipfile.ZipFile(a/name) as old, zipfile.ZipFile(b/name) as new:
        if sorted(old.namelist())!=sorted(new.namelist()) or len(set(old.namelist()))!=len(old.namelist()):
            raise SystemExit("VPK manifest mismatch")
        for path in old.namelist():
            if old.read(path)!=new.read(path):
                raise SystemExit(f"{name} payload differs at {path}")
        print(name,len(old.namelist()),"identical payloads")
PY
