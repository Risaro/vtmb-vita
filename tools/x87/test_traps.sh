#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
d=$(mktemp -d build/trap.XXXXXXXX)
echo "$d"
export X87_VERIFY=1
for flag in 0 1; do
    X87_COLD_TRAPS=$flag "${X87OPT:-build/tools/x87opt}" tests/cold_traps.ll "$d/$flag.bc"
    opt -passes='default<O2>,verify' "$d/$flag.bc" -S -o "$d/$flag.ll"
    grep -q 'store i32 42' "$d/$flag.ll"
    grep -q 'call void @bl_simd_trap(.*i32 101)' "$d/$flag.ll"
    test "$(grep -c 'call void @bl_simd_trap' "$d/$flag.ll")" -eq "$((2-flag))"
done
sed 's/declare void @bl_simd_trap(ptr, i32) nounwind/define void @bl_simd_trap(ptr %p, i32 %i) { store i32 %i, ptr %p ret void }/' tests/cold_traps.ll > "$d/defined.ll"
X87_COLD_TRAPS=1 "${X87OPT:-build/tools/x87opt}" "$d/defined.ll" "$d/defined.bc"
llvm-dis "$d/defined.bc" -o "$d/defined.out.ll"
test "$(grep -c 'call void @bl_simd_trap' "$d/defined.out.ll")" -eq 2
