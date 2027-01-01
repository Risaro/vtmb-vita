#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
bench=build/bench
tool=tools/vita_benchmark
prefix=${1:-hw46_jit}
case "$prefix" in ''|*[!A-Za-z0-9_-]*) exit 2;; esac
for mode in on off; do
    label="${prefix}_$mode"
    value=true
    end=600
    if [ "$mode" = off ]; then value=false; end=480; fi
    test ! -e "$bench/runs/$label"
    test ! -e "$bench/$label.tsv"
    python3 "$tool/host.py" "$bench/$label.tsv" --log "$bench/sandbox/profile/ux0/data/vtmb/arch46/log.txt" \
        --until "$bench/runs/$label/result.json" &
    pid=$!
    trap 'kill "$pid" 2>/dev/null || true' EXIT
    sh "$tool/architecture_smoke.sh" device46 BEACH "$label" "$value" "$end"
    wait "$pid"
    trap - EXIT
done
python3 "$tool/backend_pair.py" --on "${prefix}_on" --off "${prefix}_off" --out "$bench/$prefix.json"
