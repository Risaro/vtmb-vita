#!/bin/sh
# Build build/tools/x87opt (needs the LLVM development files next to clang).
set -e
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
CFG="${LLVM_CONFIG:-$(ls "$HOME"/.local/opt/LLVM-*/bin/llvm-config 2>/dev/null | tail -1)}"
C="core irreader linker passes bitwriter"
SYS=$("$CFG" --system-libs $C | sed 's#/[^ ]*/lib\([a-z0-9]*\)\.a#-l\1#g')
clang++ -O2 -w $("$CFG" --cxxflags) -fexceptions "$HERE/tools/x87/x87opt.cpp" -o "${X87OPT_OUT:-$HERE/build/tools/x87opt}" \
    $("$CFG" --ldflags --libs $C) $SYS -fuse-ld=lld
