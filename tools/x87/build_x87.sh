#!/bin/sh
# Every module through x87opt:  build_x87.sh [vita|linux64] [module...]   -> build/x87/<target>/<m>[.x64].o,
# which link.sh takes with X87=1.  client and vampire: the native build of tools/native (run it before with
# KEEP_H=1, which leaves <m>.h.bc and <m>.n.o).
set -e
HERE="$(cd "$(dirname "$0")/../.." && pwd)"; TARGET=${1:-vita}; [ $# -gt 0 ] && shift
O="$HERE/build/${X87_OUT:-x87}/$TARGET"; mkdir -p "$O"
if [ "$TARGET" = vita ]; then
    T=armv7a-none-eabihf; CPU="-mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"; SUF=""
    # X87_THUMB=1: Thumb-2 code, smaller, for the 32 KB instruction cache.
    [ -z "$X87_THUMB" ] || { T=thumbv7a-none-eabihf; CPU="-mcpu=cortex-a9 -mattr=+neon,+vfp3,+thumb-mode -float-abi=hard"; }
else
    T=x86_64-unknown-linux-gnu; CPU=""; SUF=.x64
fi
export T CPU
[ $# -gt 0 ] || set -- $(grep -v '^#' "$HERE/reference/Bloodlines-MacOS-Metal/modules/modules.txt")
for m; do
    cd "$O"; rm -f "$m".part*
    in="$HERE/build/$m/$m.ll"; n=
    [ -f "$HERE/build/native/$TARGET/$m.h.bc" ] && in="$HERE/build/native/$TARGET/$m.h.bc" n="$HERE/build/native/$TARGET/$m.n.o"
    [ -z "$X87_COV" ] || export X87_COV="$m"; export X87_MOD="$m"
    # hot.txt: functions that run during play (X87_COV=1 builds on the stand), kept together in memory.
    [ "$TARGET" = vita ] && export X87_HOT="${X87_HOT-$HERE/tools/x87/hot.txt}"
    "${X87OPT:-$HERE/build/tools/x87opt}" "$in" "$m.x.bc" > "$m.log"; echo "$m: $(cat "$m.log")"
    P=4; [ "$(stat -c %s "$m.x.bc")" -gt 8000000 ] && P=12
    llvm-split -j $P -o "$m.part" "$m.x.bc"; rm "$m.x.bc"
    # The stand is x86_64 and the code has 32-bit pointers: no tables of pointers made by the optimiser.
    ls "$m".part* | xargs -P "${LLC_JOBS:-4}" -I{} sh -c '
        J=; case $T in x86*) J="s/^attributes #[0-9]* = {/& \"no-jump-tables\"=\"true\"/";; esac
        [ -z "$X87_COV$X87_FP" ] || J="$J;s/^attributes #[0-9]* = {/& \"frame-pointer\"=\"all\"/"
        llvm-dis "$1" -o - | sed "$J" | opt -O2 -mtriple=$T $CPU - -o "$1.bc" && llc -O2 -mtriple=$T $CPU -relocation-model=static -filetype=obj "$1.bc" -o "$1.o"' sh {}
    ld.lld -r -o "$m$SUF.o" "$m".part*.o $n
    llvm-objcopy --wildcard --keep-global-symbols="$HERE/build/$m/keep-global.txt" "$m$SUF.o"
    rm -f "$m".part*
done
