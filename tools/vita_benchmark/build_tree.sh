#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export PATH="$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
export X87OPT="${X87OPT:-$PWD/build/bench/laneB/build/tools/x87opt}"
export X87_OUT=tree46 X87_VERIFY=1 X87_TREE=1 LLC_JOBS=3 TREE_PROFILE=1 JOBS=3
test -x "$X87OPT"
mkdir "build/$X87_OUT"
X87_COLD_TRAPS=1 sh tools/x87/build_x87.sh vita engine
X87_REP_TAIL=1 X87_COLD_TRAPS=0 sh tools/x87/build_x87.sh vita shaderapidx9
sh tools/x87/build_x87.sh vita StudioRender MaterialSystem
for obj in build/guest46/vita/*.o; do
    test -e "build/$X87_OUT/vita/${obj##*/}" || ln -s "$PWD/$obj" "build/$X87_OUT/vita/"
done
PROFILE_ELF_ONLY=1 sh tools/vita_benchmark/build.sh "${1:-stack46}"
