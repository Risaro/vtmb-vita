#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
id=${1:-device46}
scene=${2:-BEACH}
label=${3:-${id}_${scene}_smoke}
case "$id:$label" in *[!A-Za-z0-9_:-]*) exit 2;; esac
(cd "build/bench/$id" && sha256sum -c artifacts.sha256)
python3 tools/vita_benchmark/run.py --architecture --xvfb "$PWD/build/emulator/isolated/usr/bin/Xvfb" \
    "build/bench/$id/eboot.bin" "$scene" "$label" --ring 3 --reuse --direct-uniforms --cache-slots 64 --timeout "${ARCH_TIMEOUT:-900}" --cpu-opt "${4:-true}" --end "${5:-600}"
