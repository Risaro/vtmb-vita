target datalayout = "e-p:32:32-f64:32:64-n32"
%_cpu = type { i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, [8 x double], i64 }
declare void @x87_fld_float(ptr, i32)
declare void @bl_x87_fsincos(ptr)
declare i32 @x87_fstp_float(ptr)
define void @pair(ptr %cpu) {
  %x = load i32, ptr %cpu
  call void @x87_fld_float(ptr %cpu, i32 %x)
  call void @bl_x87_fsincos(ptr %cpu)
  %cos = call i32 @x87_fstp_float(ptr %cpu)
  %sin = call i32 @x87_fstp_float(ptr %cpu)
  store i32 %cos, ptr %cpu
  %second = getelementptr i32, ptr %cpu, i32 1
  store i32 %sin, ptr %second
  ret void
}
define void @live(ptr %cpu) {
  call void @bl_x87_fsincos(ptr %cpu)
  ret void
}
