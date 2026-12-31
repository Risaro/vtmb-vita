#!/bin/sh
# The game code from the decompiled sources (reference/vampire-decomp), native instead of
# recompiled:  build_native.sh <client|vampire> [vita|linux64]
#   build/native/<m>/*.bc (split.py, cc.sh) + <m>.tab (tables.py)
#     -> bridge -> <m>_native.bc, <m>.hooks
#     -> patch_ll.py: build/<m>/<m>.ll with the hooked procs jumping to the native ones
#     -> build/native/<target>/<m>[.x64].o, which link.sh takes with NATIVE=1.
# deny.txt: "<module> <address> <why>", functions left to the recompiled code.
set -e
HERE="$(cd "$(dirname "$0")/../.." && pwd)"; m=$1; TARGET=${2:-vita}
N="$HERE/build/native"; O="$N/$TARGET"; mkdir -p "$O"; cd "$O"
{ cat "$N/$m.tab"; sed -n "s/^$m \([0-9A-Fa-f]*\).*/deny \1/p" "$HERE/tools/native/deny.txt"; } > "$m.tab"
if [ "$TARGET" = vita ]; then
    T=armv7a-none-eabihf; CPU="-mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"; SUF=""; LD="ld.lld"
else
    T=x86_64-unknown-linux-gnu; CPU=""; SUF=.x64; LD="ld.lld"
fi
"$HERE/build/tools/bridge" "$m" "$N/$m" "$m.tab" "$m.n.bc" "$m.hooks" > "$m.log"; head -1 "$m.log"
python3 -I "$HERE/tools/native/patch_ll.py" "$m" "$HERE/build/$m/$m.ll" "$m.hooks" "$m.h.ll"
native() {
    # The code has 32-bit pointers: on the x86_64 stand a table of pointers made by the optimiser is wrong.
    J=; [ "$TARGET" = vita ] || J='s/^attributes #[0-9]* = {/& "no-jump-tables"="true"/'
    llvm-dis "$m.n.bc" -o - | sed "$J" | opt -O2 -mtriple=$T $CPU - -o - | llvm-dis - -o - | sed 's/ptrtoaddr/ptrtoint/g' > "$m.n.ll"
    llc -O2 -mtriple=$T $CPU -relocation-model=static -filetype=obj "$m.n.ll" -o "$m.n.o"; rm "$m.n.ll"
}
native & NP=$!
opt -passes=globaldce "$m.h.ll" -o "$m.h.bc"; rm "$m.h.ll" "$m".part* 2>/dev/null || true
if [ -n "$KEEP_H" ]; then wait $NP; echo "ready for tools/x87/build_x87.sh: $m"; exit 0; fi
llvm-split -j 12 -o "$m.part" "$m.h.bc"; rm "$m.h.bc"
export T CPU
ls "$m".part* | xargs -P "${LLC_JOBS:-2}" -I{} sh -c '
    opt -O2 -mtriple=$T "$1" -o "$1.bc" && llc -O2 -mtriple=$T $CPU -relocation-model=static -filetype=obj "$1.bc" -o "$1.o"' sh {}
wait $NP
$LD -r -o "$m$SUF.o" "$m".part*.o "$m.n.o"
llvm-objcopy --wildcard --keep-global-symbols="$HERE/build/$m/keep-global.txt" "$m$SUF.o"
rm -f "$m".part* "$m.n.o"
echo "built: $O/$m$SUF.o"
