#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
unset TREE_PROFILE ENGINE_TRIAL PROFILE_A PROFILE_C CPU46_RUNTIME BASELINE PROFILE_ELF_ONLY ARCH_ITERATOR
case "$1" in ''|*[!0-9a-zA-Z_-]*) exit 2;; esac
export X87_OUT="scene_$1" SCENE_BENCH=1 ARCH_BENCH=1 JOBS=${JOBS:-2}
sha256sum --quiet -c build/bench/cpu46/modules.sha256
python3 tools/vita_benchmark/scene_bind.py "build/$X87_OUT/vita"
sh tools/vita_benchmark/build.sh "$1"
