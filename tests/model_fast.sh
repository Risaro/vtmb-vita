#!/bin/sh
# Linux x86-64. Build just the translated guest solver using an existing
# StudioRender build and x87opt. Pass the main repository as $1 in a worktree.
set -eu
cd "$(dirname "$0")/.."
base=${1:-.}
out=build/model-test
mkdir -p "$out"
python3 - "$base/build/StudioRender/StudioRender" > "$out/guest.ll" <<'PY'
import sys
import struct
module = sys.argv[1]
# This PE maps .rdata at RVA == file offset 0x6c000.
with open(module + '.pe', 'rb') as pe:
    for rva in (0x6c118, 0x6c14c):
        pe.seek(rva)
        val, = struct.unpack('<I', pe.read(4))
        print(f'@loc_2C0{rva:05X} = private constant i32 {val}')
copy = False
with open(module + '.ll') as ir:
    for line in ir:
        if line.startswith('define internal fastcc void @loc_2C002D90('):
            copy = True
        if line.startswith('define internal fastcc void @loc_2C0030A0('):
            break
        if copy or line.startswith('%_cpu =') or (
            line.startswith('declare ') and ('@x87_' in line or '@bl_simd_trap' in line)):
            print(line, end='')
print('define void @guest(ptr %c) { call fastcc void @loc_2C002D90(ptr %c)\nret void }')
PY
X87_NATIVE_GATE='' "$base/build/tools/x87opt" "$out/guest.ll" "$out/guest.bc"
clang -Wno-override-module -O2 -c "$out/guest.bc" -o "$out/guest.o"
"${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -no-pie -Iruntime \
    -I"$base/reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support" \
    tests/model_fast.c runtime/bl_model_fast.c "$out/guest.o" -o "$out/check"
"$out/check"
