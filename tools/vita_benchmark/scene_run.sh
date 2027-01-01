#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
tool=tools/vita_benchmark
b=build/bench
id=$1 scene=$2 mode=$3 label=$4
shift 4
case "$id:$label" in *[!A-Za-z0-9_:-]*) exit 2;; esac
if [ "${1:-}" != --inner ]; then
    test ! -e "$b/runs/$label"
    test ! -e "$b/$label.lock.json"
    exec python3 "$tool/scene_lock.py" --report "$b/$label.lock.json" -- sh "$tool/scene_run.sh" "$id" "$scene" "$mode" "$label" --inner "$@"
fi
shift
test "${VTMB_BENCH_GUARD:-}" = "$PWD/$b/$label.lock.json"
dir=scene46
if [ "$mode" = control ]; then dir=arch46; fi
(cd "$b/$id" && sha256sum --quiet -c artifacts.sha256)
python3 "$tool/host.py" "$b/$label.tsv" --log "$b/sandbox-scene46/profile/ux0/data/vtmb/$dir/log.txt" --until "$b/runs/$label/result.json" &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
python3 "$tool/run.py" --architecture --scene-path "$mode" --display :97 --xvfb "$PWD/build/emulator/isolated/usr/bin/Xvfb" \
 "$b/$id/eboot.bin" "$scene" "$label" --ring 3 --reuse --direct-uniforms --cache-slots 64 --timeout 540 --cpu-opt true "$@"
wait "$pid"
trap - EXIT
