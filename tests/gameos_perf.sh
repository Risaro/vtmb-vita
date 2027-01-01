#!/bin/sh
# Linux host tests. 32-bit guest addresses require a non-PIE binary.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build/gameos
compile_test() {
    extra=
    if [ "$1" = constants ]; then extra=build/gameos/glsl_test.o; fi
    if [ "$1" = crt ]; then extra=-lm; fi
    if [ "$1" = queue ]; then extra=runtime/d3d9/d3d9_pack.c; fi
    "${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -pthread -no-pie -ffunction-sections -fdata-sections \
        -Wl,--gc-sections -DBL_GAMEOS -Iruntime -Iruntime/plat -Iruntime/d3d9 \
        -Ireference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support \
        "tests/gameos_${1}_test.c" "runtime/$2.c" $extra -o "build/gameos/${1}_test"
}
support=reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support
"${CC:-cc}" -std=gnu11 -O1 -no-pie -ffunction-sections -fdata-sections -include bl_compat.h \
    -Iruntime -Iruntime/plat -I"$support" -Wl,--gc-sections,--wrap=write \
    tests/gameos_write_test.c runtime/bl_kernel32.c -o build/gameos/write_test
timeout 5 build/gameos/write_test
"${CC:-cc}" -std=gnu11 -O1 -no-pie -ffunction-sections -fdata-sections -include bl_compat.h \
    -Iruntime -Iruntime/plat -I"$support" -Wl,--gc-sections,--wrap=read \
    tests/gameos_read_test.c runtime/bl_kernel32.c -o build/gameos/read_test
BL_BENCH=0 timeout 5 build/gameos/read_test
BL_BENCH=1 timeout 5 build/gameos/read_test
compile_test studio bl_studio
build/gameos/studio_test
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -Iruntime/d3d9 -Iruntime/plat tests/gameos_scale_test.c -o build/gameos/scale_test
build/gameos/scale_test
for op in movs stos cmps; do
    "${CC:-cc}" -O2 -fno-strict-aliasing -Dx86_rep_movsd=bl_scalar_movsd -Dx86_rep_stosd=bl_scalar_stosd \
        -Dx86_repe_cmpsb=bl_scalar_cmpsb -c "$support/llasm_$op.c" -o "build/gameos/ref_$op.o"
done
"${CC:-cc}" -O2 -Wall -Werror -no-pie -I"$support" tests/gameos_rep_test.c runtime/bl_rep.c \
    build/gameos/ref_movs.o build/gameos/ref_stos.o build/gameos/ref_cmps.o -o build/gameos/rep_test
build/gameos/rep_test
"${CC:-cc}" -O2 -Wall -Werror -Iruntime tests/gameos_frame_times_test.c -o build/gameos/frame_times_test
build/gameos/frame_times_test
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -Iruntime/plat tests/vita_sticks_test.c -o build/gameos/sticks_test
build/gameos/sticks_test
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Iruntime -Iruntime/d3d9 -Iruntime/plat tests/vita_actions_test.c runtime/plat/input.c -o build/gameos/actions_test
build/gameos/actions_test
"${CC:-cc}" -std=gnu11 -O2 -Iruntime/d3d9 -c runtime/d3d9/d3d9_glsl.c -o build/gameos/glsl_test.o
compile_test constants d3d9/d3d9_cg
build/gameos/constants_test
compile_test pack d3d9/d3d9_pack
for mask in 1 3 7 13 15; do
    timeout 20 build/gameos/pack_test "$mask"
    timeout 20 build/gameos/pack_test "$mask" mesh
done
compile_test queue d3d9/d3d9_render_mt
for batch in 1 16 64; do BL_RENDER_STREAMS=1 timeout 20 build/gameos/queue_test "$batch"; done
timeout 20 build/gameos/queue_test 16
BL_RENDER_STREAMS=0 timeout 20 build/gameos/queue_test 16
BL_QUEUE_FUZZ=1 BL_BENCH=1 timeout 20 build/gameos/queue_test 16 0
BL_BENCH=1 BL_RENDER_STREAMS=1 timeout 20 build/gameos/queue_test 16 1
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -Iruntime -Iruntime/d3d9 \
    tests/gameos_state_test.c -o build/gameos/state_test
build/gameos/state_test
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -pthread -Iruntime tests/gameos_asset_test.c -o build/gameos/asset_test
build/gameos/asset_test
compile_test crt bl_crt
build/gameos/crt_test
compile_test cache bl_cache
timeout 20 build/gameos/cache_test
timeout 20 build/gameos/cache_test stock
timeout 20 build/gameos/cache_test off
compile_test visits bl_cache
timeout 20 build/gameos/visits_test 64
timeout 20 build/gameos/visits_test 512
"${CC:-cc}" -std=gnu11 -O2 -Wall -Werror -Iruntime/d3d9 tests/gameos_uniform_test.c -o build/gameos/uniform_test
build/gameos/uniform_test

"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Iruntime/d3d9 tests/gameos_paging_test.c -o build/gameos/paging_test
build/gameos/paging_test
echo 'GameOS memory, frame timing, texture, render queue, GXM state, asset lookup, CRT and cache tests passed'
