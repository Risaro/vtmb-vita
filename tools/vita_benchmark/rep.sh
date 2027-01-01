#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$PATH"
out=$(mktemp -d build/rep-check.XXXXXXXX)
echo "$out"
support=reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support
git show fbdcbd4:runtime/bl_rep.c > "$out/before.c"
cp runtime/bl_rep.c "$out/after.c"
for name in before after; do
    arm-vita-eabi-gcc -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -marm -include bl_compat.h \
        -std=gnu2x -O2 -Wall -fno-strict-aliasing -DBL_VITA=1 -DBL_GAMEOS=1 -Iruntime \
        -Iruntime/plat -I"$support" -c "$out/$name.c" -o "$out/$name.o"
    arm-vita-eabi-objdump -dr --disassemble=x86_repe_cmpsb "$out/$name.o" > "$out/$name.asm"
done
"${PYTHON:-python3}" tools/vita_benchmark/rep.py "$out/before.o" "$out/after.o" > "$out/results.json"
cat "$out/results.json"
