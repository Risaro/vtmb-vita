#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
temp=$(mktemp -d build/bench/edges-test.XXXXXX)
tool=${X87OPT:-build/bench/x87opt-edges}
cat >"$temp/test.ll" <<'IR'
target datalayout = "e-p:32:32-f64:32:64-n32"
%_cpu = type { i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, [8 x double], i64 }
define fastcc void @loc_200CE380(ptr %cpu) optsize {
  %value = load i32, ptr %cpu
  %next = add i32 %value, 1
  store i32 %next, ptr %cpu
  ret void
}
define fastcc void @loc_200CC960(ptr %cpu) optsize {
  call fastcc void @loc_200CE380(ptr %cpu)
  ret void
}
define fastcc void @loc_cold(ptr %cpu) optsize {
  call fastcc void @loc_200CE380(ptr %cpu)
  ret void
}
define void @guest(ptr %cpu) {
  call fastcc void @loc_200CC960(ptr %cpu)
  call fastcc void @loc_cold(ptr %cpu)
  ret void
}
IR
cat >"$temp/main.c" <<'C'
#include <stdint.h>
void guest(void *);
int main(void) {
    uint32_t cpu[32] = {UINT32_MAX};
    guest(cpu);
    return cpu[0]!=1;
}
C
printf '%s\n' engine:loc_200CC960 engine:loc_200CE380 >"$temp/hot"
export X87_HOT=$temp/hot X87_VERIFY=1 X87_MOD=engine
for mode in 0 1; do
    X87_HOT_EDGES=$mode "$tool" "$temp/test.ll" "$temp/$mode.bc" >"$temp/$mode.log"
    llvm-dis "$temp/$mode.bc" -o "$temp/$mode.ll"
    clang -O2 -Wno-override-module "$temp/main.c" "$temp/$mode.bc" -o "$temp/$mode.run"
    "$temp/$mode.run"
done
test "$(grep -c 'call fastcc void @loc_200CE380' "$temp/0.ll")" = 2
test "$(grep -c 'call fastcc void @loc_200CE380' "$temp/1.ll")" = 1
grep 'fused loc_200CC960/loc_200CE380' "$temp/1.log"
grep -A2 'define fastcc void @loc_cold' "$temp/1.ll" |grep -q 'call fastcc void @loc_200CE380'
if X87_NATIVE_GATE=particle X87_HOT_EDGES=1 "$tool" "$temp/test.ll" "$temp/no.bc" 2>"$temp/no.log"; then exit 1; fi
grep -q 'without probes or native gates' "$temp/no.log"
