#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export PATH="$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
export X87OPT="$PWD/build/bench/x87opt-native" X87_OUT=guestNative46 X87_VERIFY=1 LLC_JOBS=3
if [ "${1:-}" != --link ]; then
    mkdir -p build/bench
    mkdir "build/$X87_OUT"
    X87OPT_OUT="$X87OPT" sh tools/x87/build.sh
    sh tests/x87_native_gate.sh
    X87_NATIVE_GATE=particle X87_COLD_TRAPS=1 sh tools/x87/build_x87.sh vita engine
    X87_NATIVE_GATE=model sh tools/x87/build_x87.sh vita StudioRender
    for obj in build/guest46/vita/*.o; do
        test -e "build/$X87_OUT/vita/${obj##*/}" || ln -s "$PWD/$obj" "build/$X87_OUT/vita/"
    done
fi
grep -q 'native loc_200CE380 through bl_particle_fast' build/$X87_OUT/vita/engine.log
grep -q 'native loc_2C002D90 through bl_model_fast' build/$X87_OUT/vita/StudioRender.log
ENGINE_TRIAL=1 PROFILE_ELF_ONLY=1 JOBS=3 sh tools/vita_benchmark/build.sh "${2:-native46}"
