#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$VITASDK/bin:$PATH"
unset X87_REP_TAIL X87_COV X87_PROF X87_NOFP X87_NOMERGE X87_NOALIAS X87_NOCALL X87_THUMB X87_RANGE X87_NOTOPRANGE X87_HOT X87_FP X87_SINCOS X87_NATIVE_GATE
unset PROFILE_A PROFILE_C TREE_PROFILE ENGINE_TRIAL
sha256sum --quiet -c build/bench/cpu46/modules.sha256
export X87OPT="$PWD/build/bench/x87opt-edges" X87_OUT=guestEdges46 X87_VERIFY=1 LLC_JOBS=3
if [ "${1:-}" != --link ]; then
    mkdir -p build/bench
    mkdir "build/$X87_OUT"
    if [ "${1:-}" != --compiled ]; then X87OPT_OUT="$X87OPT" sh tools/x87/build.sh; fi
    X87_HOT_EDGES=1 X87_COLD_TRAPS=1 sh tools/x87/build_x87.sh vita engine
    for obj in build/guest46/vita/*.o; do
        test -e "build/$X87_OUT/vita/${obj##*/}" || ln -s "$PWD/$obj" "build/$X87_OUT/vita/"
    done
fi
grep -q 'fused loc_200CC960/loc_200CE380' build/$X87_OUT/vita/engine.log
grep -q 'fused loc_20030AA0/loc_200305E0' build/$X87_OUT/vita/engine.log
VITA_MACRO_ROOT=$(strings build/bench/cpu46/source/build/runtime-vita-gameos/obj/bl_gdi.o |
    sed -n 's@/runtime/\.\./third_party/stb/stb_truetype.h$@@p' | head -1)
test -n "$VITA_MACRO_ROOT"
export VITA_MACRO_ROOT
CPU46_RUNTIME=1 PROFILE_ELF_ONLY=1 JOBS=3 sh tools/vita_benchmark/build.sh edges46
tmp=$(mktemp -d build/bench/edges46/check.XXXXXX)
for label in cpu46 edges46; do
    folder="build/bench/$label"
    lib="$folder/source/build/runtime-vita-gameos/libbl_runtime.a"
    arm-vita-eabi-ar t "$lib" >"$tmp/$label-members.txt"
    arm-vita-eabi-ar p "$lib" >"$tmp/runtime.bin"
    sha256sum <"$tmp/runtime.bin" >>"$tmp/$label-members.txt"
done
cmp "$tmp/cpu46-members.txt" "$tmp/edges46-members.txt"
rm "$tmp/runtime.bin"
