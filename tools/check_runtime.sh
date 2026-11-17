#!/bin/sh
# Syntax-check every runtime file for a target and print the first errors of each.
HERE="$(cd "$(dirname "$0")/.." && pwd)"
TARGET="${TARGET:-vita}"
SUPPORT="$HERE/reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support"
B="$HERE/build/runtime-$TARGET"
mkdir -p "$B"
cd "$B"
[ -f com_gen.h ] || python3 -I "$HERE/reference/Bloodlines-MacOS-Metal/tools/gen_com.py" "$HERE/runtime/d3d9/com.def" com.llasm com_gen.c com_gen.h
[ -f imports_names.h ] || python3 -I "$HERE/reference/Bloodlines-MacOS-Metal/tools/gen_imports.py" "$HERE/runtime/imports.def" imports.llasm imports_names.h
if [ "$TARGET" = linux32 ]; then
    CC="clang -m32"; PF="-DBL_LINUX32=1 -I$HERE/third_party/khronos"; PLAT=plat/plat_linux32.c
else
    CC="$HOME/vitasdk/bin/arm-vita-eabi-gcc -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -marm"; PF="-DBL_VITA=1"; PLAT=plat/plat_vita.c
fi
for f in $(cat "$HERE/runtime/sources.txt") $PLAT; do
    out=$($CC -include bl_compat.h -std=gnu2x -fsyntax-only -Wall -Wno-unused-function $PF -I. -I"$HERE/runtime" \
        -I"$HERE/runtime/d3d9" -I"$HERE/runtime/plat" -I"$SUPPORT" "$HERE/runtime/$f" 2>&1 | grep -E "error" | head -${N:-5})
    [ -n "$out" ] && echo "== $f" && echo "$out"
done
