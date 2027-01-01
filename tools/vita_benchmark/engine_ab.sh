#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
label=${1:?supply a unique series label}
case "$label" in *[!A-Za-z0-9_-]*|??????????????????????????????*) exit 2;; esac
export VITASDK=${VITASDK:-$HOME/vitasdk}
cfg=${LLVM_CONFIG:-$(ls "$HOME"/.local/opt/LLVM-*/bin/llvm-config | tail -1)}
export PATH="$("$cfg" --bindir):$VITASDK/bin:$PATH"
export X87_VERIFY=1 LLC_JOBS=${LLC_JOBS:-2}
unset X87_COLD_TRAPS X87_REP_TAIL X87_COV X87_PROF X87_NOFP X87_NOMERGE X87_NOALIAS X87_NOCALL X87_THUMB X87_RANGE X87_NOTOPRANGE X87_HOT X87_FP
base=${BASE_OBJECTS:-guest38}
test -s "build/$base/vita/engine.o"
for side in control paired; do
    test ! -e "build/${label}_$side"
    test ! -e "build/bench/${label}_$side"
done
if [ -z "${X87OPT:-}" ]; then sh tools/x87/build.sh; fi
for side in control paired; do
    export X87_OUT="${label}_$side"
    mkdir "build/$X87_OUT" "build/$X87_OUT/vita"
    for obj in "build/$base/vita/"*.o; do
        case "$obj" in */engine.o) continue;; esac
        ln -s "$PWD/$obj" "build/$X87_OUT/vita/"
    done
    unset X87_SINCOS
    if [ "$side" = paired ]; then export X87_SINCOS=1; fi
    sh tools/x87/build_x87.sh vita engine
    sh tools/vita_benchmark/build.sh "$X87_OUT"
    sha256sum "${X87OPT:-build/tools/x87opt}" build/engine/engine.ll tools/x87/hot.txt \
        "build/$X87_OUT/vita/engine.o" >"build/bench/$X87_OUT/engine.sha256"
done
unset X87_SINCOS
xvfb=${XVFB:-$PWD/build/emulator/isolated/usr/bin/Xvfb}
for scene in CITY BEACH; do
    for side in control paired; do
        id="${label}_$side"
        python3 tools/vita_benchmark/run.py --xvfb "$xvfb" "build/bench/$id/eboot.bin" "$scene" "${scene}_$id" --ring 3 --reuse
    done
done
failed=0
for scene in CITY BEACH; do
    name="${scene}_$label"
    python3 tools/vita_benchmark/report.py compare "build/bench/runs/${name}_control/result.json" \
        "build/bench/runs/${name}_paired/result.json" --json "build/bench/$name.json" --markdown "build/bench/$name.md" || failed=1
done
exit "$failed"
