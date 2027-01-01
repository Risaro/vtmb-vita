#!/bin/sh
# Recompile one 32-bit x86 PE module to a 32-bit ARMv7 (PS Vita) object.
#   recompile_module.sh <module.dll> <name>
# Pipeline (same as the reference macOS project, retargeted):
#   SRW (x86 -> llasm) -> llasm (32-bit, direct pointers, no ptrofs) -> LLVM IR
#   -> opt/llc armv7 thumb-free ARM, hard float, cortex-a9 + NEON -> ELF object.
# CODEGEN_ONLY=1 reuses <name>.ll and <name>_exports.c and redoes only opt/llc.
# NO_HASH_CHECK=1 accepts modules that are not pinned (tests only).
# Output: build/<name>/<name>.o (contains the game's code: never distribute).
set -e
HERE="$(cd "$(dirname "$0")/.." && pwd)"
REF="$HERE/reference/Bloodlines-MacOS-Metal"
SRC="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
NAME="$2"
OUT="$HERE/build/$NAME"
LLVM="${LLVM:-/usr/bin}"
# non-interactive shells (cron/background) don't source ~/.bashrc: fall back to the
# prebuilt LLVM symlinks in ~/.local/bin when /usr/bin doesn't have them.
[ -x "$LLVM/llvm-objdump" ] || LLVM="$HOME/.local/bin"
VITASDK="${VITASDK:-$HOME/vitasdk}"
export LLVM
# TARGET=vita (default): ARMv7 objects <name>.o; TARGET=linux32: i686 objects <name>.x86.o
# from the same IR, for bring-up and debugging natively on the PC.
TARGET="${TARGET:-vita}"
if [ "$TARGET" = linux32 ]; then
    TRIPLE="i686-pc-linux-gnu"; CPU_FLAGS="-mcpu=pentium4"; SUF=".x86"
elif [ "$TARGET" = linux64 ]; then
    TRIPLE="x86_64-unknown-linux-gnu"; CPU_FLAGS=""; SUF=".x64"
else
    TRIPLE="armv7a-none-eabihf"; CPU_FLAGS="-mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"; SUF=""
fi

if [ -z "$NO_HASH_CHECK" ]; then
    SUM="$(sha256sum "$SRC" | cut -d' ' -f1)"
    if ! grep -q "^$SUM  $NAME\$" "$REF/modules/hashes.txt"; then
        echo "error: $SRC is not a supported $NAME (sha256 $SUM)" >&2
        exit 2
    fi
fi

mkdir -p "$OUT"
cd "$OUT"
if [ -z "$CODEGEN_ONLY" ]; then
rm -f ./*.sci seg*.llinc extern.llinc "$NAME.llasm" "$NAME.ll" ./*.o "${NAME}_exports".*
cp "$SRC" "$NAME.pe"
# Console memory patches (tools/patch_pe.py), before any analysis.
python3 -I "$HERE/tools/patch_pe.py" "$NAME" "$NAME.pe" "$NAME.pe"
python3 -I "$REF/tools/widen_sections.py" "$NAME.pe"
for d in "$REF/modules/$NAME" "$HERE/modules/$NAME"; do
    if [ -d "$d" ]; then
        for f in "$d"/*.sci; do [ -e "$f" ] && cp "$f" .; done
    fi
done

python3 -I -c 'import struct,sys
d=open(sys.argv[1],"rb").read(); pe=struct.unpack_from("<I",d,0x3C)[0]
rva,base=struct.unpack_from("<I",d,pe+40)[0],struct.unpack_from("<I",d,pe+52)[0]
rva and print(f"loc_{base+rva:X},{sys.argv[2]}_DllEntry")' "$NAME.pe" "$NAME" >> global_aliases.manual.sci

echo "PROGRESS 5 CRT signatures $NAME"
# Keep the reference checkout untouched. Scan once using both signature lists.
cat "$REF/crt/signatures.txt" "$HERE/tools/crt_signatures.txt" > crt_signatures.txt
python3 -I -c '
import sys
sys.path.insert(0, sys.argv[1])
import crt_sigs
crt_sigs.SIGFILE = "crt_signatures.txt"
crt_sigs.cmd_scan(sys.argv[2], ".")
' "$REF/tools" "$NAME.pe"

echo "PROGRESS 10 SRW $NAME"
pass=1
while :; do
    status=0
    python3 -I "$REF/tools/fix_region_flags.py" "$HERE/build/tools/SRW" "$NAME.pe" "$NAME.llasm" . > srw-fix.log 2> srw.err || status=$?
    tail -1 srw-fix.log
    if [ "$status" -ne 0 ]; then grep -m3 'Error' srw.err; exit "$status"; fi
    python3 -I "$REF/tools/seed_code_pointers.py" "$NAME.pe" . || status=$?
    [ "$status" -eq 0 ] && break
    [ "$status" -ne 10 ] && exit "$status"
    pass=$((pass + 1))
    [ "$pass" -gt 16 ] && { echo "code pointer seeding did not converge"; exit 1; }
done

python3 -I "$REF/tools/append_section_tail.py" "$NAME.pe" .

echo "PROGRESS 40 imports $NAME"
python3 -I "$REF/tools/gen_extern.py" . "$NAME.llasm" "$NAME" "$NAME.pe"

fi
# FROM_LLASM=1 (with CODEGEN_ONLY=1): redo llasm -> IR from the existing .llasm, then opt+llc.
if [ -z "$CODEGEN_ONLY" ] || [ -n "$FROM_LLASM" ]; then
echo "PROGRESS 50 llasm $NAME"
# No -inline-float: its inline x87 code clears C0-C3 on fst/fld/arith (the bug
# sr-x87-flags.patch fixes in the helpers), so every MSVC fcom;fst;fnstsw reads
# "greater" (all-white lightmaps, black models). The patched helpers are used instead.
# INLINE_FLOAT=1: inline x87 with tools/llasm-inline-x87-flags.diff applied (build/tools/llasm-ix),
# which keeps C0-C3 across non-compare instructions like the hardware does.
LLASM="$HERE/build/tools/llasm"; LLASM_FLAGS=""
if [ -n "$INLINE_FLOAT" ]; then LLASM="$HERE/build/tools/llasm-ix"; LLASM_FLAGS="-inline-float"; fi
"$LLASM" -O $LLASM_FLAGS -I . -I "$REF/third_party/SR/SR/llasm-support" \
    -I "$HERE/runtime/llasm" -I "$REF/runtime/llasm" "$NAME.llasm" -o "$NAME.ll" 2>&1 | grep -v '^Replacing datasegment' || true
test -s "$NAME.ll"

python3 -I "$REF/tools/table_init_pointers.py" "$NAME.ll"
sed 's/^define private fastcc void @loc_/define internal fastcc void @loc_/' "$NAME.ll" > "$NAME.ll.tmp" &&
    mv "$NAME.ll.tmp" "$NAME.ll"
fi

echo "PROGRESS 70 opt+llc $NAME ($TARGET)"
# Big modules (vampire, engine, client: .ll over 120 MB) need ~1.8 GB per llc on a part;
# more, smaller parts and fewer at once keep an 11 GB machine out of swap.
JOBS=${LLC_JOBS:-$(getconf _NPROCESSORS_ONLN)}
PARTS=${PARTS:-$JOBS}
if [ "$(stat -c %s "$NAME.ll")" -gt 125829120 ]; then JOBS=${LLC_JOBS:-2}; PARTS=${PARTS_BIG:-12}; fi
rm -f "$NAME".part*
"$LLVM/llvm-split" -j "$PARTS" -o "$NAME.part" "$NAME.ll"
# The console: smaller code is faster on the A9's 32 KB I-cache and leaves RAM.
# LLVM 23 dropped `opt -Os`; the documented equivalent is -O2 with the optsize
# attribute on every function (measured -14% text on zlib1).
OPT_LEVEL=${OPT_LEVEL:--O2}
if [ "$TARGET" = vita ]; then
    OPT_LEVEL=${OPT_LEVEL_VITA:--O2}
    if ! grep -q 'optsize {$' "$NAME.ll"; then
        sed '/^define /s/[ ]*{[ ]*$/ optsize {/' "$NAME.ll" > "$NAME.ll.tmp" &&
            mv "$NAME.ll.tmp" "$NAME.ll"
    fi
fi
export LLVM TRIPLE CPU_FLAGS OPT_LEVEL
ls "$NAME".part* | xargs -P "$JOBS" -I{} sh -c '
    "$LLVM/opt" $OPT_LEVEL -mtriple="$TRIPLE" "$1" -o "$1.bc" &&
    "$LLVM/llc" -O2 -mtriple="$TRIPLE" $CPU_FLAGS -relocation-model=static -filetype=obj "$1.bc" -o "$1.o"' sh {}
"$LLVM/ld.lld" -r -o "$NAME$SUF.o" "$NAME".part*.o
# llvm-split made the module's own procs and data global; every module has loc_<VA>,
# _data and the like. Only its exports stay global.
# Named procs (global_aliases*.sci: what other modules and the runtime call) stay too.
{ echo "${NAME}_*"; echo "c_${NAME}_*"
  cat global_aliases*.sci 2>/dev/null | grep -v ',recmp_' | sed -n 's/^loc_[0-9A-Fa-f]*,\([A-Za-z_][A-Za-z0-9_]*\).*/\1\nc_\1/p'; } > keep-global.txt
"$LLVM/llvm-objcopy" --wildcard --keep-global-symbols=keep-global.txt "$NAME$SUF.o"
rm -f "$NAME".part*
case "$TARGET" in
    linux32) CC_EXP="clang -m32 -std=gnu2x" ;;
    linux64) CC_EXP="clang -std=gnu2x" ;;
    *)       CC_EXP="$VITASDK/bin/arm-vita-eabi-gcc -std=gnu2x -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -marm" ;;
esac
$CC_EXP -O2 -Wall -I"$HERE/runtime" -I"$REF/third_party/SR/SR/llasm-support" \
    -c "${NAME}_exports.c" -o "${NAME}_exports$SUF.o"
echo "PROGRESS 100 $OUT/$NAME$SUF.o"
