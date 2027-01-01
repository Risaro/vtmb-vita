#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
id=${1:-cpu45}
prefix=${2:-visit45}
for name in "$id" "$prefix"; do
    case "$name" in ''|*[!A-Za-z0-9_-]*|??????????????????????????????*) exit 2;; esac
done
bench=build/bench
tool=tools/vita_benchmark
xvfb=${XVFB:-$PWD/build/emulator/isolated/usr/bin/Xvfb}
(cd "$bench/$id" && sha256sum -c artifacts.sha256)
case ${3:-forward} in
    forward) set -- 'BEACH 64' 'BEACH 512' 'CITY 512' 'CITY 64';;
    reverse) set -- 'CITY 64' 'CITY 512' 'BEACH 512' 'BEACH 64';;
    *) exit 2;;
esac
for spec do
    set -- $spec
    label="${prefix}_${1}_$2"
    dir="$bench/runs/$label"
    if [ ! -e "$dir" ]; then
        python3 "$tool/run.py" --xvfb "$xvfb" "$bench/$id/eboot.bin" "$1" "$label" \
            --ring 3 --reuse --direct-uniforms --cache-slots "$2"
    fi
    python3 - "$dir/result.json" "$bench/$id/artifacts.sha256" "$1" "$2" <<'PY'
import json, sys
from pathlib import Path
run = json.loads(Path(sys.argv[1]).read_text())
hashes = {k:v for v,k in map(str.split,Path(sys.argv[2]).read_text().splitlines())}
flags = run['config']
if not (run['valid'] and run['complete'] and run['eligible'] and run['mode']=='production'
        and (run['start'],run['end'])==(360,600) and run['environment']=='vita3k'
        and flags.get('BL_DIRECT_UNIFORMS')==1 and flags.get('BL_VS_REUSE')==1
        and flags.get('BL_RING_MB')==3 and flags.get('BL_CACHE_SLOTS')==int(sys.argv[4])
        and run['eboot_sha256']==hashes['eboot.bin'] and run['scenario']==sys.argv[3]
        and (run.get('subsystems') or {}).get('cache_slots')==int(sys.argv[4])):
    raise SystemExit('unexpected capture, preserve it and use a fresh prefix')
PY
done
python3 "$tool/pairs.py" "${prefix}_BEACH_64/${prefix}_BEACH_512" \
    "${prefix}_CITY_64/${prefix}_CITY_512" --output "$bench/$prefix.json"
