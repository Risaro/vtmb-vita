#!/bin/sh
# Native A9 code-size experiment. No changes to the game or normal build.
set -eu
cd "$(dirname "$0")/../.."
export VITASDK="${VITASDK:-$HOME/vitasdk}" LC_ALL=C
export PATH="$VITASDK/bin:$PATH"
sdk="${GAMEOS_SDK_DIR:-$PWD/reference/PSP2-GameOS/sdk}"
support=reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support
mkdir -p build/bench
out=$(mktemp -d build/bench/codegen.XXXXXXXX)
echo "$out" >&2
cc=arm-vita-eabi-gcc
target="-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard"
files="runtime/bl_cache.c runtime/bl_crt.c runtime/d3d9/d3d9_pack.c"
{
    git rev-parse HEAD
    git status --porcelain -- runtime
    sha256sum $files
    "$cc" --version
    "$cc" -print-file-name=libgcov.a
    "$cc" -print-file-name=liblto_plugin.so
} >"$out/build.info"
printf 'isa\topt\tfile\ttext_bytes\n' >"$out/size.tsv"
for isa in arm thumb; do
    for level in O2 O3; do
        total=0
        for src in $files; do
            name=$(basename "$src" .c)
            obj="$out/$name-$isa-$level"
            "$cc" $target "-m$isa" "-$level" -std=gnu2x -include bl_compat.h \
                -Wall -Wno-unused-function -Wno-unknown-pragmas -fno-strict-aliasing \
                -DBL_VITA=1 -DBL_GAMEOS=1 -I"$sdk/include" -Iruntime \
                -Iruntime/d3d9 -Iruntime/plat -I"$support" -c "$src" -o "$obj.o"
            arm-vita-eabi-objdump -dr "$obj.o" >"$obj.dis"
            arm-vita-eabi-readelf -A "$obj.o" >"$obj.abi"
            grep -q 'Tag_ABI_VFP_args: VFP registers' "$obj.abi"
            arm-vita-eabi-size -A "$obj.o" >"$obj.size"
            bytes=$(awk '$1 ~ /^\.text(\.|$)/ {n+=$2} END {if(n==0) exit 1; print n}' "$obj.size")
            total=$((total + bytes))
            printf '%s\t%s\t%s\t%d\n' "$isa" "$level" "$name" "$bytes" >>"$out/size.tsv"
        done
        printf '%s\t%s\tTOTAL\t%d\n' "$isa" "$level" "$total" >>"$out/size.tsv"
    done
done
cat "$out/size.tsv"

# Probe two translation units without a C runtime. An absent profile runtime
# is useful evidence and must not suppress the successful size results.
printf 'unsigned step(unsigned x) { return x < 42 ? x + 1 : 0; }\n' >"$out/step.c"
printf 'extern unsigned step(unsigned); volatile unsigned x; void entry(void) { x = step(x); }\n' >"$out/main.c"
for flag in lto profile-generate profile-arcs; do
    extra=""
    if [ "$flag" = profile-arcs ]; then extra="-fprofile-info-section"; fi
    if "$cc" $target -marm -O2 "-f$flag" $extra -nostdlib -Wl,-e,entry \
        "$out/main.c" "$out/step.c" -lgcov -lgcc -o "$out/$flag.elf" >"$out/$flag.log" 2>&1; then
        echo "-f$flag $extra standalone link passed"
        arm-vita-eabi-readelf -SW "$out/$flag.elf" >"$out/$flag.sections"
    else
        echo "-f$flag standalone link failed (see $out/$flag.log)"
    fi
done | tee "$out/probes.txt"
