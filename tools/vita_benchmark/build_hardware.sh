#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
unset TREE_PROFILE ENGINE_TRIAL PROFILE_A PROFILE_C CPU46_RUNTIME BASELINE PROFILE_ELF_ONLY
export X87_OUT=guest46 ARCH_BENCH=1 JOBS=${JOBS:-3}
sha256sum --quiet -c build/bench/cpu46/modules.sha256
sh tools/vita_benchmark/build.sh "${1:-device46}"
