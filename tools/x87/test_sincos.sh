#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
out=$(mktemp -d build/sincos.XXXXXXXX)
echo "$out"
export X87_VERIFY=1 PATH="${VITASDK:-$HOME/vitasdk}/bin:$PATH"
for mode in before after; do
    if [ "$mode" = after ]; then export X87_SINCOS=1; else unset X87_SINCOS; fi
    "${X87OPT:-build/tools/x87opt}" tests/x87_sincos.ll "$out/$mode.bc"
    clang -O2 -Wno-override-module -Ireference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support \
        -include runtime/plat/bl_compat.h -ffunction-sections -Wl,--gc-sections \
        tests/x87_sincos.c runtime/bl_special.c "$out/$mode.bc" -lm -o "$out/$mode"
    "$out/$mode"
    flags="-O2 -mtriple=armv7a-none-eabihf -mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"
    opt $flags "$out/$mode.bc" -o "$out/$mode.opt.bc"
    llc $flags -relocation-model=static -filetype=obj "$out/$mode.opt.bc" -o "$out/$mode.o"
    arm-vita-eabi-objdump -dr "$out/$mode.o" > "$out/$mode.asm"
    arm-vita-eabi-nm -S "$out/$mode.o" | grep ' [Tt] '
done
grep -q bl_x87_fsincos "$out/before.asm"
grep -q bl_x87_fsincos "$out/after.asm"
if sed -n '/<pair>:/,/<live>:/p' "$out/after.asm" | grep -q bl_x87_fsincos; then exit 1; fi
grep -q 'R_ARM_CALL.*sin$' "$out/after.asm"
grep -q 'R_ARM_CALL.*cos$' "$out/after.asm"
