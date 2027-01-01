#!/bin/sh
# Build build/tools/dead_flags (needs the LLVM development files next to clang).
set -e
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
CFG="${LLVM_CONFIG:-$(ls "$HOME"/.local/opt/LLVM-*/bin/llvm-config 2>/dev/null | tail -1)}"
C="core irreader linker passes bitwriter"
SYS=$("$CFG" --system-libs $C | sed 's#/[^ ]*/lib\([a-z0-9]*\)\.a#-l\1#g')
mkdir -p "$HERE/build/tools"
clang++ -O1 -w $("$CFG" --cxxflags) -fexceptions "$HERE/tools/flags/dead_flags.cpp" -o "$HERE/build/tools/dead_flags" \
    $("$CFG" --ldflags --libs $C) $SYS -fuse-ld=lld
