#!/bin/sh
# cc.sh <module> <address>...: decompiled blocks -> LLVM bitcode with the MSVC x86 ABI
# (class layout, name mangling); bridge.cpp then retargets it. Errors go to <address>.err.
HERE="$(cd "$(dirname "$0")/../.." && pwd)"; M=$1; shift
D="$HERE/reference/vampire-decomp"; I="$D/include"; [ "$M" = client ] && I="$D/client/include"
cd "$HERE/build/native/$M"
for a; do
    clang --target=i686-pc-windows-msvc -nostdinc -fms-extensions -fms-compatibility \
        -fms-compatibility-version=12.00 -fdelayed-template-parsing -std=c++98 -Wno-everything -ferror-limit=3 \
        -fno-exceptions -fno-threadsafe-statics -mno-sse -O2 -Xclang -disable-llvm-passes -emit-llvm -c \
        -I "$HERE/tools/native/crt" -I "$I" "$a.cpp" -o "$a.bc" 2> "$a.err" && rm -f "$a.err"
done
exit 0
