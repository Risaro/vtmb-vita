#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
out=$(mktemp -d build/rep-tail.XXXXXXXX)
echo "$out"
export X87_VERIFY=1 PATH="${VITASDK:-$HOME/vitasdk}/bin:$PATH"
optbin=${X87OPT:-build/tools/x87opt}
for flag in 0 1; do
    X87_REP_TAIL=$flag "$optbin" tests/rep_tail.ll "$out/$flag.bc"
    clang -O2 -Wno-override-module tests/rep_tail.c "$out/$flag.bc" -o "$out/$flag"
    test "$("$out/$flag")" -eq "$((65536*(1-flag)))"
    llc -O2 -mtriple=armv7a-none-eabihf -mcpu=cortex-a9 -float-abi=hard -filetype=obj "$out/$flag.bc" -o "$out/$flag.o"
    arm-vita-eabi-nm -S "$out/$flag.o" | grep copy16
done
arm-vita-eabi-nm -u "$out/1.o" | grep x86_rep_movsd
if arm-vita-eabi-nm -u "$out/1.o" | grep x86_rep_movsb; then exit 1; fi
for expr in 's/%size, 4/%size, 1/' 's/%total, 3/%total, 7/' 's/%rem, ptr %count/%rem, ptr %cpu/' 's/%total = load/store i32 1, ptr %cpu\n  %total = load/' 's/%total = load/store i32 5, ptr %count\n  %total = load/'; do
    sed "$expr" tests/rep_tail.ll > "$out/unsafe.ll"
    X87_REP_TAIL=1 "$optbin" "$out/unsafe.ll" "$out/unsafe.bc" | grep -q 'zero REP tails 0,'
    llvm-dis "$out/unsafe.bc" -o - | grep -q 'call void @x86_rep_movsb'
done
