#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
base=${1:-cpu45}
candidate=${2:-cpu46}
ref=${3:-visit45}
prefix=${4:-traps46}
for name in "$base" "$candidate" "$ref" "$prefix"; do
    case "$name" in ''|*[!A-Za-z0-9_-]*|??????????????????????????????*) exit 2;; esac
done
bench=build/bench
tool=tools/vita_benchmark
xvfb=${XVFB:-$PWD/build/emulator/isolated/usr/bin/Xvfb}
for id in "$base" "$candidate"; do
    (cd "$bench/$id" && sha256sum -c artifacts.sha256)
    sha256sum --quiet -c "$bench/$id/modules.sha256"
done
cmp "$bench/$base/source.sha256" "$bench/$candidate/source.sha256"
python3 - "$base" "$candidate" <<'PY'
import sys
from pathlib import Path
import re
def manifest(label):
    files = {}
    for line in (Path("build/bench")/label/"modules.sha256").read_text().splitlines():
        digest, path = line.split()
        path = re.sub('^build/[^/]+/vita/', 'vita/', path)
        if path in files:
            raise SystemExit('duplicate module')
        files[path] = digest
    return files
a,b = map(manifest, sys.argv[1:])
if a.keys()!=b.keys() or {k for k in a if a[k]!=b[k]}!={'vita/engine.o'}:
    raise SystemExit('expected only engine.o to differ')
PY
for scene in CITY BEACH; do
    label="${prefix}_$scene"
    if [ ! -e "$bench/runs/$label" ]; then
        python3 "$tool/run.py" --xvfb "$xvfb" "$bench/$candidate/eboot.bin" "$scene" "$label" \
            --ring 3 --reuse --direct-uniforms --cache-slots 64
    fi
    python3 - "${ref}_${scene}_64" "$base" "$label" "$candidate" "$scene" <<'PY'
import json,sys
from pathlib import Path
bench=Path('build/bench')
controls=[]
for name,build in [sys.argv[1:3],sys.argv[3:5]]:
    run=json.loads((bench/'runs'/name/'result.json').read_text())
    hashes={k:v for v,k in map(str.split,(bench/build/'artifacts.sha256').read_text().splitlines())}
    if not (run['scenario']==sys.argv[5] and run['eboot_sha256']==hashes['eboot.bin']
            and (run.get('subsystems') or {}).get('cache_slots')==64):
        raise SystemExit('unexpected configuration or binary')
    controls.append({k:v for k,v in run['config'].items() if k!='BL_DATA_DIR'})
if controls[0]!=controls[1]:
    raise SystemExit('different workload settings')
PY
done
python3 "$tool/pairs.py" "${ref}_CITY_64/${prefix}_CITY" \
    "${ref}_BEACH_64/${prefix}_BEACH" --output "$bench/$prefix.json"
