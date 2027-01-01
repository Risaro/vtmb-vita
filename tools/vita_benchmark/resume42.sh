#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
bench=build/bench
tool=tools/vita_benchmark
xvfb=${XVFB:-$PWD/build/emulator/isolated/usr/bin/Xvfb}
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$PATH"
for id in cpu40 cpu41 cpu42; do
    (cd "$bench/$id" && sha256sum -c artifacts.sha256)
done
cmp "$bench/cpu41/source.sha256" "$bench/cpu42/source.sha256"
cmp "$bench/cpu40/modules.sha256" "$bench/cpu41/modules.sha256"
for spec in 'CITY cpu40 city40ac production' 'CITY cpu41 city41 production' 'CITY cpu42 city42 production' 'BEACH cpu42 beach42 production' 'BEACH cpu42 rain42full rain_full' 'BEACH cpu42 rain42half rain_half'; do
    set -- $spec
    path="$bench/runs/$3"
    extra=
    if [ "$2" != cpu40 ]; then extra=--direct-uniforms; fi
    if [ ! -e "$path" ]; then
        python3 "$tool/run.py" --xvfb "$xvfb" "$bench/$2/eboot.bin" "$1" "$3" --ring 3 --reuse --mode "$4" $extra
    fi
    python3 - "$path/result.json" "$bench/$2/artifacts.sha256" "$1" "$4" <<'PY'
import json, sys
from pathlib import Path
run = json.loads(Path(sys.argv[1]).read_text())
hashes = {k:v for v,k in map(str.split,Path(sys.argv[2]).read_text().splitlines())}
if not (run['valid'] and run['complete'] and run['eboot_sha256'] == hashes['eboot.bin'] and
        run['scenario'] == sys.argv[3] and run['mode'] == sys.argv[4]):
    raise SystemExit('invalid existing run, preserve this capture and retry with a fresh label')
PY
done
labels=$(python3 -c 'import json; print(" ".join(json.load(open("perf/optimization-state.json"))["benchmark_configuration"]["runs"]))')
python3 "$tool/series.py" $labels city40ac city41 city42 beach42 rain42full rain42half
if [ ! -d "$bench/runs/cityprof" ]; then
    python3 "$tool/run.py" --xvfb "$xvfb" build/vita-gameos-prof35/eboot.bin CITY cityprof --profile --end 660 || test -s "$bench/runs/cityprof/result.json"
fi
python3 tools/native/hotspots.py "$bench/runs/cityprof" build/vita-gameos-prof35 --asm
python3 "$tool/pairs.py" CITY_trig01_control/CITY_trig01_paired BEACH_trig01_control/BEACH_trig01_paired \
    BEACH_trig01_control/beach40 beach40/beach41 beach41/beach42 CITY_trig01_control/city40ac city40ac/city41 city41/city42
