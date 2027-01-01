#!/bin/sh
# Build the native runtime (C, SR llasm helpers, import/COM thunks) into
# build/runtime-<target>/libbl_runtime.a. Contains no game code.
#   TARGET=linux32 (i686, EGL/GLES2, for bring-up on the PC) or TARGET=vita (default)
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
SUPPORT="$REF/third_party/SR/SR/llasm-support"
TARGET="${TARGET:-vita}"
VITASDK="${VITASDK:-$HOME/vitasdk}"
OUT="$HERE/build/runtime-$TARGET"
if [ "${GAMEOS:-0}" = 1 ]; then
    [ "$TARGET" = vita ] || { echo "GAMEOS=1 requires TARGET=vita" >&2; exit 1; }
    SDK="${GAMEOS_SDK_DIR:-$HERE/reference/PSP2-GameOS/sdk}"
    [ -f "$SDK/include/gameos_sdk.h" ] || { echo "GameOS SDK missing at $SDK (see docs/VITA_INSTALL.md)" >&2; exit 1; }
    SDK="$(cd "$SDK" && pwd)"
    OUT="$OUT-gameos"
    export VITASDK PATH="$VITASDK/bin:$PATH"
    cmake -S "$SDK" -B "$OUT/sdk"
    cmake --build "$OUT/sdk" --target gameos_sdk
fi
if [ "$TARGET" = linux32 ]; then
    CC="clang -m32"
    AR="llvm-ar"
    TRIPLE="i686-pc-linux-gnu"; LLC_FLAGS="-mcpu=pentium4"
    PFLAGS="-DBL_LINUX32=1 -g -I$HERE/third_party/khronos"
elif [ "$TARGET" = linux64 ]; then
    # x86_64 stand for gdb debugging: same guest IR, host-only change (no -m32;
    # Arch here has no multilib, so i686 libc/crt are unavailable).
    CC="clang"
    AR="llvm-ar"
    TRIPLE="x86_64-unknown-linux-gnu"; LLC_FLAGS=""
    PFLAGS="-DBL_LINUX32=1 -g -I$HERE/third_party/khronos"
else
    CC="$VITASDK/bin/arm-vita-eabi-gcc -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -marm"
    AR="$VITASDK/bin/arm-vita-eabi-ar"
    TRIPLE="armv7a-none-eabihf"; LLC_FLAGS="-mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard -relocation-model=static"
    PFLAGS="-DBL_VITA=1 -fmacro-prefix-map=$HERE=${VITA_MACRO_ROOT:-.}"
    if [ "${GAMEOS:-0}" = 1 ]; then
        PFLAGS="$PFLAGS -DBL_GAMEOS=1 -I$SDK/include"
    fi
fi
mkdir -p "$OUT/obj"
cd "$OUT"
rm -f obj/*.o libbl_runtime.a

python3 -I "$REF/tools/gen_imports.py" "$HERE/runtime/imports.def" imports.llasm imports_names.h
python3 -I "$REF/tools/gen_com.py" "$HERE/runtime/d3d9/com.def" com.llasm com_gen.c com_gen.h

CFLAGS="-include bl_compat.h -std=gnu2x -O2 -Wall -Wno-unused-function -Wno-unknown-pragmas -fno-strict-aliasing $PFLAGS -I. -I$HERE/runtime -I$HERE/runtime/d3d9 -I$HERE/runtime/plat -I$SUPPORT"
PLAT=plat/plat_vita.c
[ "${GAMEOS:-0}" = 1 ] && PLAT="$PLAT plat/gameos_start.c"
case "$TARGET" in linux32|linux64) PLAT=plat/plat_linux32.c ;; esac
# One compiler per core; xargs fails if any of them does.
if [ "${TREE_PROFILE:-0}" = 1 ]; then
    CFLAGS="$CFLAGS -DBL_TREE"
    PLAT="$PLAT bl_tree.c"
fi
if [ "${ENGINE_TRIAL:-0}" = 1 ]; then
    CFLAGS="$CFLAGS -DBL_ENGINE_TRIAL"
    PLAT="$PLAT bl_engine_trial.c bl_particle_fast.c bl_model_fast.c"
fi
if [ "${ARCH_BENCH:-0}" = 1 ]; then
    test "$TARGET" = vita
    CFLAGS="$CFLAGS -DBL_ARCH_BENCH"
    PLAT="$PLAT bl_arch_bench.c"
fi
if [ "${CALL_TIME:-0}" = 1 ]; then  # runtime/calltime.def: guest functions timed, link.sh puts the timers in
    CFLAGS="$CFLAGS -DBL_CALL_TIME"
    PLAT="$PLAT bl_calltime.c"
fi
if [ "${WARP_DEVICE:-0}" = 1 ]; then CFLAGS="$CFLAGS -DBL_WARP_DEVICE"; fi
export CC CFLAGS HERE TREE_PROFILE
for f in $(cat "$HERE/runtime/sources.txt") $PLAT com_gen.c; do
    case "$f" in /*|com_gen.c) echo "$f" ;; *) echo "$HERE/runtime/$f" ;; esac
done | xargs -P "${JOBS:-4}" -I{} sh -c '
    trace=
    if [ "${TREE_PROFILE:-0}" = 1 ]; then
        case "$1" in
            */d3d9/*.c|*/bl_cache.c|*/bl_studio.c|*/bl_special.c|*/bl_rep.c|*/bl_bulk.c|*/bl_dsp.c|*/bl_crt.c|*/bl_sendtable.c|*/bl_kernel32.c|*/bl_hud.c)
                trace="-finstrument-functions -finstrument-functions-exclude-file-list=.h" ;;
        esac
    fi
    case "$1" in
        */bl_particle_fast.c) trace="-Dbl_particle_fast=bl_particle_kernel -ffp-contract=off" ;;
        */bl_model_fast.c) trace="-Dbl_model_fast=bl_model_kernel -ffp-contract=off" ;;
    esac
    $CC $CFLAGS $trace -c "$1" -o "obj/$(basename "$1" .c).o"' sh {}

rm -rf sr-src && mkdir sr-src && cp "$SUPPORT"/llasm_*.c sr-src/
patch -s -d sr-src -p1 < "$REF/tools/sr-x87-flags.patch"
# Keep SR's scalar fallbacks alongside the bulk helpers in bl_rep.c.
export SR_REP="-Dx86_rep_movsd=bl_scalar_movsd -Dx86_rep_stosd=bl_scalar_stosd -Dx86_repe_cmpsb=bl_scalar_cmpsb"
ls sr-src/llasm_*.c | xargs -P "${JOBS:-4}" -I{} sh -c '$CC $CFLAGS $SR_REP -w -c "$1" -o "obj/sr_$(basename "$1" .c).o"' sh {}

cp "$HERE"/runtime/llasm/*.llasm .
export SUPPORT TRIPLE LLC_FLAGS
ls *.llasm | xargs -P "${JOBS:-4}" -I{} sh -ec '
    b="${1%.llasm}"
    "$HERE/build/tools/llasm" -O -I "$SUPPORT" -I "$HERE/runtime/llasm" "$1" -o "$b.ll" 2>&1 | grep -v "^Replacing datasegment" || true
    opt -O2 -mtriple="$TRIPLE" "$b.ll" -o "$b.bc"
    llc -O2 -mtriple="$TRIPLE" $LLC_FLAGS -filetype=obj "$b.bc" -o "obj/llasm_$b.o"' sh {}

rm -f libbl_runtime.a
$AR rcs libbl_runtime.a obj/*.o
echo "built: $OUT/libbl_runtime.a"
