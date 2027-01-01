#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
sh tests/gameos_perf.sh
sh tests/x87.sh
for test in tests/vita_*_test.py tests/test_vita_*.py tools/native/test_replacements.py; do
    python3 "$test"
done
out=build/gameos
python3 -I reference/Bloodlines-MacOS-Metal/tools/gen_com.py runtime/d3d9/com.def \
    "$out/com.llasm" "$out/com_gen.c" "$out/com_gen.h"
"${CC:-cc}" -no-pie -O2 -ffunction-sections -Wl,--gc-sections -I"$out" -Iruntime \
    -Iruntime/plat -Iruntime/d3d9 tests/gameos_d3d_stats_test.c runtime/d3d9/d3d9_device.c \
    runtime/d3d9/d3d9_resources.c -o "$out/d3d_stats_test"
"$out/d3d_stats_test"
"${CC:-cc}" -std=gnu11 -Wall -Werror -O2 -pthread -no-pie -Iruntime -Iruntime/plat \
    tests/vita_tree_sampler.c runtime/bl_tree.c -o "$out/tree_sampler"
"$out/tree_sampler" > "$out/tree_sampler.log"
awk '/tree-fn/ && $3 == "1235" { a=$4; b=$5 }
     /tree-fn/ && $3 == "5678" { c=$4; d=$5 }
     /tree-fn/ && $2 == 1 && $3 == "9876" { e=$4; f=$5 }
     END {exit !(a>0 && b==0 && c==a && d==a && e>0 && e==f)}' "$out/tree_sampler.log"
