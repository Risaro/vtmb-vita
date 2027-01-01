target datalayout = "e-p:32:32-f64:32:64-n32"
%_cpu = type { i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, [8 x double], i64 }
declare void @x86_rep_movsd(ptr)
declare void @x86_rep_movsb(ptr)
define void @copy16(ptr %cpu) {
  %count = getelementptr %_cpu, ptr %cpu, i32 0, i32 1
  %size = load i32, ptr %count
  %bytes = shl i32 %size, 4
  store i32 %bytes, ptr %cpu
  %dwords = lshr i32 %bytes, 2
  store i32 %dwords, ptr %count
  call void @x86_rep_movsd(ptr %cpu)
  %total = load i32, ptr %cpu
  %rem = and i32 %total, 3
  store i32 %rem, ptr %count
  call void @x86_rep_movsb(ptr %cpu)
  ret void
}
