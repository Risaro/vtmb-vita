#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
id=${1:-cpu45}
prefix=${2:-pack45}
for name in "$id" "$prefix"; do
    case "$name" in ''|*[!A-Za-z0-9_-]*|??????????????????????????????*) exit 2;; esac
done
bench=build/bench
tool=tools/vita_benchmark
xvfb=${XVFB:-$PWD/build/emulator/isolated/usr/bin/Xvfb}
(cd "$bench/$id" && sha256sum -c artifacts.sha256)
for mode in packed_full packed_half; do
    label="${prefix}_$mode"
    dir="$bench/runs/$label"
    if [ ! -e "$dir" ]; then
        python3 "$tool/host.py" "$bench/$label.tsv" --until "$dir/result.json" \
            --log "$bench/sandbox-$mode/profile/ux0/data/vtmb/log.txt" &
        pid=$!
        trap 'kill "$pid" 2>/dev/null || true' EXIT
        python3 "$tool/run.py" --xvfb "$xvfb" "$bench/$id/eboot.bin" BEACH "$label" \
            --ring 3 --reuse --direct-uniforms --cache-slots 64 --mode "$mode"
        wait "$pid"
        trap - EXIT
    fi
    python3 - "$dir" "$bench/$id/artifacts.sha256" "$mode" <<'PY'
import json,sys
from pathlib import Path
folder=Path(sys.argv[1])
run=json.loads((folder/'result.json').read_text())
hashes={k:v for v,k in map(str.split,Path(sys.argv[2]).read_text().splitlines())}
meta=json.loads((folder/'rain.json').read_text())
if not (run['valid'] and run['complete'] and not run['eligible'] and run['mode']==sys.argv[3]
        and run['scenario']=='BEACH' and run['eboot_sha256']==hashes['eboot.bin']
        and (meta['original']==meta['fixture'])==(run['mode']=='packed_full')):
    raise SystemExit('unexpected packed rain capture')
print(meta['rates'])
PY
done
