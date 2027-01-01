#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
bench=build/bench
tool=tools/vita_benchmark
prefix=${1:?supply a unique series label}
case "$prefix" in ''|*[!A-Za-z0-9_-]*|??????????????????????????????*) exit 2;; esac
xvfb=${XVFB:-$PWD/build/emulator/isolated/usr/bin/Xvfb}
for id in cpu46 cpu47; do
    (cd "$bench/$id" && sha256sum -c artifacts.sha256)
done
cmp "$bench/cpu46/modules.sha256" "$bench/cpu47/modules.sha256"
case ${2:-forward} in
    forward) set -- 'CITY cpu46' 'CITY cpu47' 'BEACH cpu47' 'BEACH cpu46';;
    reverse) set -- 'BEACH cpu46' 'BEACH cpu47' 'CITY cpu47' 'CITY cpu46';;
    *) exit 2;;
esac
for spec do
    set -- $spec
    name="${prefix}_${1}_$2"
    dir="$bench/runs/$name"
    if [ ! -e "$dir" ]; then
        test ! -e "$bench/$name.tsv"
        python3 "$tool/host.py" "$bench/$name.tsv" --until "$dir/result.json" &
        pid=$!
        trap 'kill "$pid" 2>/dev/null || true' EXIT
        python3 "$tool/run.py" --xvfb "$xvfb" "$bench/$2/eboot.bin" "$1" "$name" \
            --ring 3 --reuse --direct-uniforms --cache-slots 64
        wait "$pid"
        trap - EXIT
    fi
    python3 - "$dir/result.json" "$bench/$2/artifacts.sha256" "$1" <<'PY'
import json,sys
from pathlib import Path
run=json.loads(Path(sys.argv[1]).read_text())
hashes={k:v for v,k in map(str.split,Path(sys.argv[2]).read_text().splitlines())}
flags=run['config']
if not (run['scenario']==sys.argv[3] and run['eboot_sha256']==hashes['eboot.bin']
        and run['eligible'] and run['valid'] and run['complete'] and run['mode']=='production'
        and flags.get('BL_DIRECT_UNIFORMS')==1 and flags.get('BL_VS_REUSE')==1
        and flags.get('BL_RING_MB')==3 and (run.get('subsystems') or {}).get('cache_slots')==64):
    raise SystemExit('unexpected run, preserve this capture and use a fresh label')
PY
done
python3 "$tool/pairs.py" "${prefix}_CITY_cpu46/${prefix}_CITY_cpu47" \
    "${prefix}_BEACH_cpu46/${prefix}_BEACH_cpu47" --output "$bench/$prefix.json" \
    --host "$bench/${prefix}_CITY_cpu46.tsv" "$bench/${prefix}_CITY_cpu47.tsv" \
           "$bench/${prefix}_BEACH_cpu46.tsv" "$bench/${prefix}_BEACH_cpu47.tsv"
