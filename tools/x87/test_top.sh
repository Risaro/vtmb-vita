#!/bin/sh
# Linux stand with LLVM and patched SR helpers from TARGET=linux64 tools/build_runtime.sh.
# Compare the same synthetic programs against SR and count static Cortex-A9 instructions.
set -eu
cd "$(dirname "$0")/../.."
out=build/x87-tests/top
export X87OPT="${X87OPT:-$PWD/build/tools/x87opt}" X87_VERIFY=1
unset X87_NOTOPRANGE
python3 tools/x87/fuzz.py 36 40 "$out"
flags="-O2 -mtriple=armv7a-none-eabihf -mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"
dump="${VITASDK:-$HOME/vitasdk}/bin/arm-vita-eabi-objdump"
for mode in before after; do
    if [ "$mode" = before ]; then
        X87_NOTOPRANGE=1 "$X87OPT" "$out/b.ll" "$out/before.bc"
    else
        cp "$out/b0.bc" "$out/after.bc"
    fi
    opt $flags "$out/$mode.bc" -o "$out/$mode.opt.bc"
    llc $flags -relocation-model=static -filetype=obj "$out/$mode.opt.bc" -o "$out/$mode.o"
    "$dump" -d "$out/$mode.o" > "$out/$mode.dump"
    count=$(grep -Ec '^ +[0-9a-f]+:[[:space:]]+[0-9a-f]+[[:space:]]+[a-z]' "$out/$mode.dump")
    echo "$mode Cortex-A9 instructions $count"
    if [ "$mode" = before ]; then before=$count; fi
done
if [ "$count" -ge "$before" ]; then
    echo "Expected fewer instructions. Check the LLVM version and rebuild tools/x87/build.sh." >&2
    exit 1
fi
