#!/bin/sh
# Exercise normal and musttail exits after the complete x87 optimizer pipeline.
set -eu
cd "$(dirname "$0")/.."
mkdir -p build/x87-tree
cd build/x87-tree
cat >input.ll <<'IR'
target datalayout = "e-p:32:32-f64:32:64-n32"
%_cpu = type { i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, [8 x double], i64 }
define void @wrapper(%_cpu* %cpu) {
  call fastcc void @outer(%_cpu* %cpu)
  ret void
}
define fastcc void @outer(%_cpu* %cpu) {
  call fastcc void @nested(%_cpu* %cpu)
  %v = load i32, %_cpu* %cpu
  %c = icmp eq i32 %v, 0
  br i1 %c, label %normal, label %tail
normal:
  ret void
tail:
  musttail call fastcc void @sibling(%_cpu* %cpu)
  ret void
}
define fastcc void @nested(%_cpu* %cpu) {
  ret void
}
define fastcc void @sibling(%_cpu* %cpu) {
  ret void
}
define fastcc void @unrelated(ptr %context) {
  ret void
}
IR
cat >check.c <<'C'
#include <assert.h>
#include <stdint.h>
extern void wrapper(void *);
extern void outer(void), nested(void), sibling(void);
static void *expected[] = {outer,nested,nested,outer,outer,nested,nested,outer,sibling,sibling};
static unsigned i;
void bl_tree_guest_enter(void *fn) {
    assert(i < 10 && fn == expected[i] && (i<8 ? i%4 < 2 : i==8));
    i++;
}
void bl_tree_guest_leave(void *fn) {
    assert(i < 10 && fn == expected[i] && (i<8 ? i%4 >= 2 : i==9));
    i++;
}
int main(void) {
    uint32_t cpu[32]={0};
    wrapper(cpu);
    cpu[0]=1;
    wrapper(cpu);
    assert(i==10);
}
C
unset X87_TREE X87_COV X87_PROF
../tools/x87opt input.ll default.bc
X87_TREE=0 ../tools/x87opt input.ll off.bc
cmp default.bc off.bc
X87_TREE=1 ../tools/x87opt input.ll tree.bc
opt -passes=verify -S tree.bc -o tree.ll
test "$(grep -c 'call void @bl_tree_guest_enter' tree.ll)" -eq 3
test "$(grep -c 'call void @bl_tree_guest_leave' tree.ll)" -eq 4
grep -q 'musttail call fastcc void @sibling' tree.ll
clang -Wno-override-module -O2 tree.bc check.c -o check
./check
X87_TREE=1 X87_PROF=1 ../tools/x87opt input.ll combined.bc
opt -passes=verify -disable-output combined.bc
llc -O2 -mtriple=armv7a-none-eabihf -mcpu=cortex-a9 -mattr=+neon,+vfp3,-thumb-mode \
    -float-abi=hard -relocation-model=static -filetype=obj combined.bc -o combined.o
echo 'Guest tree callbacks passed'
