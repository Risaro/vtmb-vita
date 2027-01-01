#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
d=$(mktemp -d build/bench/test-scene.XXXXXX)
CFLAGS="-std=gnu11 -Wall -Werror -O2"
if [ "${SANITIZE:-0}" = 1 ]; then
    CFLAGS="-std=gnu11 -Wall -Werror -fno-omit-frame-pointer -fsanitize=address,undefined -O1 -g -no-pie"
fi
cc $CFLAGS -Wextra -Iruntime runtime/bl_scene_index.c tests/scene_index.c -lz -o "$d/index"
"$d/index"
cc $CFLAGS -DBL_SCENE_BENCH -DBL_ARCH_BENCH -no-pie -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Iruntime -Iruntime/plat -Ireference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support tests/scene_prepare.c -o "$d/prepare"
"$d/prepare"
python3 -m unittest discover -s tests -p 'test_vita_*.py'
python3 -m unittest discover -s tests -p 'vita_*_test.py'
