#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out=build/native-gate-test
mkdir -p "$out"
cat > "$out/guest.ll" <<'IR'
target datalayout = "e-p:32:32-f64:32:64-n32"
%_cpu = type { i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, [8 x double], i64 }
define fastcc void @loc_200CE380(ptr %cpu) {
  store i32 42, ptr %cpu
  ret void
}
define void @guest(ptr %cpu) {
  call fastcc void @loc_200CE380(ptr %cpu)
  ret void
}
IR
cat > "$out/main.c" <<'C'
#include <stdint.h>
#include <assert.h>
static unsigned stack[3],regs[32],tries,enabled;
void guest(void *cpu);
void nat_guest_return(void *cpu) { (void)cpu; }
int bl_particle_fast(void *cpu) {
    ++tries;
    if (!enabled) return 0;
    ((unsigned *)cpu)[0]=7;
    ((unsigned *)cpu)[4]+=12;
    return 1;
}
int main(void) {
    regs[4]=(uintptr_t)stack;
    guest(regs);
    assert(regs[0]==42 && !tries);
    stack[0]=(uintptr_t)nat_guest_return;
    guest(regs);
    assert(regs[0]==42 && tries==1);
    enabled=1;
    guest(regs);
    assert(regs[0]==7 && tries==2 && regs[4]==(uintptr_t)stack+12);
}
C
tool=${X87OPT:-build/bench/x87opt-native}
X87_VERIFY=1 X87_NATIVE_GATE=particle "$tool" "$out/guest.ll" "$out/gate.bc"
if X87_NATIVE_GATE=model "$tool" "$out/guest.ll" "$out/bad.bc" 2>"$out/reject.log"; then exit 1; fi
grep -q 'unsupported fast path' "$out/reject.log"
clang -Wno-override-module -O2 -no-pie "$out/main.c" "$out/gate.bc" -o "$out/check"
"$out/check"
