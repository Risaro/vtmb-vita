#!/bin/sh
# Linux host, no translated game objects required.
set -eu
cd "$(dirname "$0")/.."
ref=reference/Bloodlines-MacOS-Metal
support=$ref/third_party/SR/SR/llasm-support
out=build/x87-tests
mkdir -p "$out"
cp "$support/llasm_float.c" "$out/"
patch -s -d "$out" -p1 < "$ref/tools/sr-x87-flags.patch"
"${CC:-cc}" -std=gnu11 -O2 -fno-strict-aliasing -I"$support" \
    tests/x87_test.c "$out/llasm_float.c" -lm -o "$out/lightmap"
"$out/lightmap"
"${CC:-cc}" -std=gnu11 -O2 -fno-strict-aliasing -I"$support" -include runtime/plat/bl_compat.h \
    -no-pie -ffunction-sections -Wl,--gc-sections tests/x87_edges.c \
    runtime/bl_special.c runtime/bl_native.c -lm -o "$out/edges"
"$out/edges"
