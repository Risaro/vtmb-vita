#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
cfg=${LLVM_CONFIG:-$(ls "$HOME"/.local/opt/LLVM-*/bin/llvm-config | tail -1)}
export PATH="$("$cfg" --bindir):${VITASDK:-$HOME/vitasdk}/bin:$PATH"
dir=$(mktemp -d build/sincos-engine.XXXXXXXX)
echo "$dir"
export X87_MOD=engine X87_HOT="$PWD/tools/x87/hot.txt" X87_VERIFY=1
for mode in before after; do
    if [ "$mode" = after ]; then export X87_SINCOS=1; else unset X87_SINCOS; fi
    "${X87OPT:-build/tools/x87opt}" build/engine/engine.ll "$dir/$mode.bc" > "$dir/$mode.log"
    llvm-extract --func=loc_200CC960 "$dir/$mode.bc" -o "$dir/$mode.hot.bc"
    flags="-O2 -mtriple=armv7a-none-eabihf -mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode -float-abi=hard"
    opt $flags "$dir/$mode.hot.bc" -o "$dir/$mode.opt.bc"
    llc $flags -relocation-model=static -filetype=obj "$dir/$mode.opt.bc" -o "$dir/$mode.o"
    arm-vita-eabi-objdump -dr "$dir/$mode.o" > "$dir/$mode.asm"
    arm-vita-eabi-nm -S "$dir/$mode.o" | grep ' T loc_200CC960'
    grep -Ec '^ +[0-9a-f]+:[[:space:]]+[0-9a-f]{8}[[:space:]]+[a-z]' "$dir/$mode.asm"
    grep -E 'R_ARM_CALL.*(sin|cos)' "$dir/$mode.asm"
done
