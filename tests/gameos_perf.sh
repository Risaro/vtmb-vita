#!/bin/sh
# Linux host tests. 32-bit guest addresses require a non-PIE binary.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build/gameos
compile_test() {
    "${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -pthread -no-pie -ffunction-sections -fdata-sections \
        -Wl,--gc-sections -DBL_GAMEOS -Iruntime -Iruntime/plat -Iruntime/d3d9 \
        -Ireference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support \
        "tests/gameos_${1}_test.c" "runtime/$2.c" -o "build/gameos/${1}_test"
}
compile_test pack d3d9/d3d9_pack
for mask in 1 7 13 15; do timeout 20 build/gameos/pack_test "$mask"; done
compile_test queue d3d9/d3d9_render_mt
timeout 20 build/gameos/queue_test
compile_test cache bl_cache
timeout 20 build/gameos/cache_test
echo 'GameOS texture, render queue and cache tests passed'
