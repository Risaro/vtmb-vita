#!/bin/sh
# Build SRW (llasm output, with the reference project's patches) and llasm on Linux into build/tools.
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
SR="$REF/third_party/SR"
LDC2="${LDC2:-$(ls -d "$HOME"/.local/opt/ldc2-*/bin/ldc2 2>/dev/null | tail -1)}"
OUT="$HERE/build/tools"
mkdir -p "$OUT"
cd "$OUT"

rm -rf srw-src srw-obj
cp -R "$SR/SRW" srw-src
cp -R "$REF/tools/compat" srw-src/compat
sed -i 's/^#define OUTPUT_TYPE  OUT_X86$/#define OUTPUT_TYPE  OUT_LLASM/' srw-src/SR_defs.h
grep -q '^#define OUTPUT_TYPE  OUT_LLASM$' srw-src/SR_defs.h
for p in srw-macos srw-layout srw-x87-store; do
    patch -s -d srw-src -p2 < "$REF/tools/$p.patch"
done
mkdir -p srw-obj
cd srw-src
INC="-DHAVE_STRING_H=1 -Iudis86-1.7.2 -Icompat"
for f in *.c udis86-1.7.2/libudis86/*.c; do
    clang -O2 -w $INC -c "$f" -o "../srw-obj/$(echo "$f" | tr / _).o"
done
clang++ -O2 -std=c++20 -w $INC -c container_helpers.cpp -o ../srw-obj/container_helpers.o
cd ..
clang++ -o SRW srw-obj/*.o

"$LDC2" -O2 "$SR/llasm/llasm.d" --of=llasm --od=llasm-obj
echo "built: $OUT/SRW $OUT/llasm"
