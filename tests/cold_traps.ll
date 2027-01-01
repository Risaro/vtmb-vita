target datalayout = "e-p:32:32-f64:32:64-n32"
%_cpu = type { i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, [8 x double], i64 }
declare void @bl_simd_trap(ptr, i32) nounwind
define void @dispatch(ptr %cpu) {
  %value = load i32, ptr %cpu
  %ok = icmp eq i32 %value, 0
  br i1 %ok, label %normal, label %trap
trap:
  call void @bl_simd_trap(ptr %cpu, i32 101)
  call void @bl_simd_trap(ptr %cpu, i32 102)
  br label %normal
normal:
  store i32 42, ptr %cpu
  ret void
}
