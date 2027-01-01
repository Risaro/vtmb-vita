#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
export VITASDK=${VITASDK:-$HOME/vitasdk}
export PATH="$VITASDK/bin:$HOME/.local/opt/LLVM-23.1.7-Linux-X64/bin:$PATH"
unset TREE_PROFILE ENGINE_TRIAL PROFILE_A PROFILE_C CPU46_RUNTIME BASELINE PROFILE_ELF_ONLY
export X87_OUT=guest46 ARCH_BENCH=1 JOBS=${JOBS:-3}
sha256sum --quiet -c build/bench/cpu46/modules.sha256
export ARCH_ITERATOR=0
case "${1:-baseline}" in
    baseline) label=${2:-device46} ;;
    iterator)
        export ARCH_ITERATOR=1 X87_OUT=guestIterator46
        label=${2:-iterator46}
        mkdir "build/$X87_OUT"
        mkdir "build/$X87_OUT/vita"
        for obj in build/guest46/vita/*.o; do
            if [ "${obj##*/}" = vampire.o ]; then
                python3 tools/native/server_iterator.py "$obj" "build/$X87_OUT/vita/vampire.o"
            else
                ln -s "$PWD/$obj" "build/$X87_OUT/vita/"
            fi
        done
        ;;
    *) exit 2 ;;
esac
sh tools/vita_benchmark/build.sh "$label"
