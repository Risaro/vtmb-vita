#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export PATH="${VITASDK:-$HOME/vitasdk}/bin:$PATH"
mkdir -p build/bench
out=$(mktemp -d build/bench/dxt.XXXXXXXX)
echo "$out"
git show 897d55f:runtime/d3d9/d3d9_pack.c > "$out/pre.c"
for f in pre post; do
    src="$out/pre.c"
    if [ "$f" = post ]; then src=runtime/d3d9/d3d9_pack.c; fi
    arm-vita-eabi-gcc -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -marm -std=gnu2x -O2 \
        -Wall -fno-strict-aliasing -DBL_VITA=1 -Iruntime -Iruntime/plat -Iruntime/d3d9 \
        -fdata-sections -ffunction-sections -nostdlib -Wl,--gc-sections,-Ttext=0x10000,-e,d3d_pack \
        "$src" -o "$out/$f.elf"
    arm-vita-eabi-objcopy -O binary "$out/$f.elf" "$out/$f.bin"
done
"${PYTHON:-python3}" tools/vita_benchmark/pack.py "$out"
