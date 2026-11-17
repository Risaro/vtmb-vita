#!/bin/sh
# Proof of concept: x86 PE DLL -> SRW/llasm -> LLVM -> 32-bit ARM, run under qemu-arm,
# output compared with the same C source built natively for 32-bit x86.
set -e
HERE="$(cd "$(dirname "$0")/../.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
SUP="$REF/third_party/SR/SR/llasm-support"
POC="$HERE/tests/poc"
B="$HERE/build/poc"
ZIG="${ZIG:-$(ls -d "$HOME"/.local/opt/zig-*/zig | tail -1)}"
QEMU="${QEMU:-$HOME/.local/opt/qemu/usr/bin/qemu-arm-static}"
TRIPLE="armv7a-none-eabihf"
CPU_FLAGS="-mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"
mkdir -p "$B"

cd "$POC"
printf 'LIBRARY host.dll\nEXPORTS\nhost_log\n' > "$B/host.def"
i686-w64-mingw32-dlltool -d "$B/host.def" -l "$B/libhost.a"
i686-w64-mingw32-gcc -O2 -march=i686 -mfpmath=387 -fno-asynchronous-unwind-tables -shared -nostdlib \
    -o "$B/testdll.dll" testdll.c -L"$B" -lhost -lgcc -Wl,-e,_DllMain@12 -Wl,--dynamicbase \
    -Wl,--image-base,0x10000000 -Wl,--kill-at
NO_HASH_CHECK=1 sh "$HERE/tools/recompile_module.sh" "$B/testdll.dll" testdll | grep PROGRESS

cd "$B"
echo 'host!host_log 2 cdecl poc_host_log' > imports.def
python3 -I "$REF/tools/gen_imports.py" imports.def imports.llasm imports_names.h
for m in imports "$REF/runtime/llasm/invoke"; do
    n="$(basename "$m")"
    "$HERE/build/tools/llasm" -O -inline-float -I . -I "$SUP" -I "$REF/runtime/llasm" "$m.llasm" -o "$n.ll" \
        2>&1 | grep -v '^Replacing datasegment' || true
    llc -O2 -mtriple="$TRIPLE" $CPU_FLAGS -relocation-model=static -filetype=obj "$n.ll" -o "$n.o"
done

ZCC="$ZIG cc -target arm-linux-musleabihf -mcpu=cortex_a9 -O2 -static -w -I$SUP"
$ZCC -o poc_arm "$POC/host.c" "$SUP"/llasm_*.c imports.o invoke.o "$HERE/build/testdll/testdll.o" -lm
clang -m32 -O2 -w -I"$POC" -o ref_x86 "$POC/ref_x86.c"

./ref_x86 > ref.txt
"$QEMU" -cpu cortex-a9 ./poc_arm > arm.txt
cat arm.txt
if cmp -s ref.txt arm.txt; then echo "POC PASS: ARM output matches native x86"; else diff ref.txt arm.txt; echo "POC FAIL"; exit 1; fi
