#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
bench=build/bench
tool=tools/vita_benchmark
id=${1:-cpu48}
prefix=${2:-draw48}
for token in "$id" "$prefix"; do
    case "$token" in ''|*[!A-Za-z0-9_-]*|??????????????????????????????*) exit 2;; esac
done
xvfb=${XVFB:-$PWD/build/emulator/isolated/usr/bin/Xvfb}
(cd "$bench/$id" && sha256sum -c artifacts.sha256)
case "${3:-gxm}" in
    gxm) set -- 'BEACH production' 'BEACH no_gxm_draws' 'CITY no_gxm_draws' 'CITY production';;
    phases) set -- 'BEACH profile_scene' 'BEACH no_draw_commands' 'BEACH no_static_props' 'BEACH no_entities' 'CITY profile_scene' 'CITY no_draw_commands';;
    tree) set -- 'BEACH call_tree' 'CITY call_tree';;
    models) set -- 'BEACH profile_scene' 'CITY profile_scene';;
    server) set -- 'CITY production' 'BEACH production';;
    native) set -- 'BEACH production 3' 'CITY production 3';;
    native_control) set -- 'CITY production 0' 'BEACH production 0';;
    beach) set -- 'BEACH profile_scene';;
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
        extra=
        if [ -n "${3:-}" ]; then extra="--engine-trial $3"; fi
        python3 "$tool/run.py" --xvfb "$xvfb" "$bench/$id/eboot.bin" "$1" "$name" \
            --ring 3 --reuse --direct-uniforms --cache-slots 64 --mode "$2" --timeout 480 $extra
        wait "$pid"
        trap - EXIT
    fi
    python3 - "$dir/result.json" "$bench/$id/artifacts.sha256" "$1" "$2" "${3:-}" <<'PY'
import json,sys
from pathlib import Path
run=json.loads(Path(sys.argv[1]).read_text())
hashes={k:v for v,k in map(str.split,Path(sys.argv[2]).read_text().splitlines())}
flags=run['config']
if sys.argv[5] and flags.get('BL_ENGINE_TRIAL')!=int(sys.argv[5]):
    raise SystemExit('engine flags differ')
if not (run['scenario']==sys.argv[3] and run['eboot_sha256']==hashes['eboot.bin']
        and run['valid'] and run['complete'] and run['mode']==sys.argv[4]
        and run['eligible']==(sys.argv[4]=='production') and run['start']==360 and run['end']==600
        and flags.get('BL_DIRECT_UNIFORMS')==1 and flags.get('BL_VS_REUSE')==1
        and flags.get('BL_RING_MB')==3 and (run.get('subsystems') or {}).get('cache_slots')==64):
    raise SystemExit('unexpected run, preserve this capture and use a fresh label')
PY
    if [ "$2" = call_tree ]; then
        python3 "$tool/tree.py" "$dir/log.txt" "$bench/$id/vtmb.elf" "$dir/tree.json"
    fi
done
