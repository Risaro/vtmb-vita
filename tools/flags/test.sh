#!/bin/sh
# Differential test for full overwrite, one live edge, partial flags,
# unknown observers, and volatile stores. No game assets required.
set -eu
cd "$(dirname "$0")/../.."
mkdir -p build/flags
cd build/flags
cat >original.ll <<'IR'
declare void @observe(ptr)
define void @original(ptr %cpu) {
  %p = getelementptr i8, ptr %cpu, i32 32
  %flags = load i32, ptr %p
  %cf = xor i32 %flags, 1
  store i32 %cf, ptr %p
  %below = icmp ult i32 %flags, 2147483648
  br i1 %below, label %left, label %right
left:
  %zf = xor i32 %cf, 64
  store i32 %zf, ptr %p
  br label %join
right:
  store i32 %flags, ptr %p
  br label %join
join:
  %r = load i32, ptr %p
  store i32 %cf, ptr %p
  %taken = icmp ult i32 %r, 1073741824
  br i1 %taken, label %exit, label %change
exit:
  call void @observe(ptr %cpu)
  ret void
change:
  store i32 %r, ptr %p
  call void @observe(ptr %cpu)
  %part = getelementptr i8, ptr %p, i32 1
  store i8 4, ptr %part
  %out = load i32, ptr %p
  store i32 %out, ptr %cpu
  store volatile i32 %flags, ptr %p
  store i32 %cf, ptr %p
  ret void
}
IR
cat >check.c <<'C'
#include <stdint.h>
#include <stdio.h>
#include <string.h>
void original(uint32_t *), changed(uint32_t *);
void observe(uint32_t *cpu) { cpu[1] = cpu[8]; }
int main(void) {
    for (uint32_t i=0; i<65536; i++) {
        uint32_t a[10] = {0}, b[10] = {0};
        a[8] = b[8] = i * 2654435761u;
        original(a);
        changed(b);
        if (memcmp(a,b,sizeof a)) return 1;
    }
    puts("65536 CPU state comparisons passed");
}
C
sed 's/@original/@changed/' original.ll >input.ll
for opt in '' '--sink'; do
    ../tools/dead_flags input.ll changed.bc $opt >counts
    cat counts
    case "$opt" in
      '') grep -q 'removed 1, sunk 0' counts ;;
      *) grep -q 'removed 1, sunk 1' counts ;;
    esac
    clang -O2 -Wno-override-module original.ll changed.bc check.c -o check
    ./check
done
