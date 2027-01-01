#!/bin/sh
# Measure a six-function sample from the local translator. Keep game code in build/.
set -eu
cd "$(dirname "$0")/../.."
CFG="${LLVM_CONFIG:-$(ls "$HOME"/.local/opt/LLVM-*/bin/llvm-config | tail -1)}"
export PATH="$("$CFG" --bindir):${VITASDK:-$HOME/vitasdk}/bin:$PATH"
mkdir -p build/flags
X87_MOD=shaderapidx9 X87_HOT=$PWD/tools/x87/hot.txt build/tools/x87opt \
    build/shaderapidx9/shaderapidx9.ll build/flags/orig.bc
cd build/flags
../tools/dead_flags orig.bc dead.bc
../tools/dead_flags orig.bc sink.bc --sink
cpu="-mtriple=armv7a-none-eabihf -mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"
for f in orig dead sink; do
    llvm-extract --func=loc_2A001290 --func=loc_2A002210 --func=loc_2A01B420 \
        --func=loc_2A025180 --func=loc_2A02AD60 --func=loc_2A051660 "$f.bc" -o "$f.hot.bc"
    opt -O2 $cpu "$f.hot.bc" -o "$f.o2.bc"
    llc -O2 $cpu -relocation-model=static -filetype=obj "$f.o2.bc" -o "$f.hot.o"
done
../tools/dead_flags orig.o2.bc sink.late.bc --sink
llc -O2 $cpu -relocation-model=static -filetype=obj sink.late.bc -o sink.late.hot.o
for f in orig dead sink sink.late; do
    llvm-size "$f.hot.o"
    llvm-objdump -dr "$f.hot.o" >"$f.dis"
    # Place external call targets at stable trace boundaries, never execute them.
    llvm-nm -u "$f.hot.o" | awk '{ print "--defsym=" $2 "=" 196608+NR*4 }' >"$f.syms"
    arm-vita-eabi-ld -e loc_2A025180 -Ttext=0x10000 @"$f.syms" "$f.hot.o" -o "$f.elf"
    arm-vita-eabi-objcopy -O binary "$f.elf" "$f.bin"
done
