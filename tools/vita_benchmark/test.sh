#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
sh tests/gameos_perf.sh
sh tests/x87.sh
for test in tests/vita_*_test.py tests/test_vita_report.py tools/native/test_replacements.py; do
    python3 "$test"
done
out=build/gameos
python3 -I reference/Bloodlines-MacOS-Metal/tools/gen_com.py runtime/d3d9/com.def \
    "$out/com.llasm" "$out/com_gen.c" "$out/com_gen.h"
"${CC:-cc}" -no-pie -O2 -ffunction-sections -Wl,--gc-sections -I"$out" -Iruntime \
    -Iruntime/plat -Iruntime/d3d9 tests/gameos_d3d_stats_test.c runtime/d3d9/d3d9_device.c \
    runtime/d3d9/d3d9_resources.c -o "$out/d3d_stats_test"
"$out/d3d_stats_test"
