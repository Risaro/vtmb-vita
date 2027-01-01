#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export PATH="$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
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
export VITA_MACRO_ROOT="$PWD/build/bench/cpu46/source"
CPU46_RUNTIME=1 PROFILE_ELF_ONLY=1 JOBS=3 sh tools/vita_benchmark/build.sh edges46
cmp build/bench/cpu46/source/build/runtime-vita-gameos/libbl_runtime.a build/bench/edges46/source/build/runtime-vita-gameos/libbl_runtime.a
