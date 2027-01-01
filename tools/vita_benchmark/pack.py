"""Differential ARM trace of unaligned Morton pack inputs and outputs."""
from pathlib import Path
from struct import pack
import sys
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_BLOCK
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC,
                               UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0)


def run(binary, width, height, fmt):
    cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
    cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    cpu.mem_map(0x10000, 0x100000)
    cpu.mem_write(0x10000, binary.read_bytes())
    size = width * height * (8 if fmt == 3 else 16)
    cpu.mem_write(0x20000, pack('<7I', 0x80003, 0x30001, width, height, 0, 0, fmt))
    cpu.mem_write(0x30001, bytes(i % 251 for i in range(size)))
    cpu.mem_write(0x80000, b'\x99' * (size + 6))
    cpu.reg_write(UC_ARM_REG_SP, 0xf0000)
    cpu.reg_write(UC_ARM_REG_LR, 0x12000)
    cpu.reg_write(UC_ARM_REG_R0, 0x20000)
    count = 0

    def trace(uc, addr, size, data):
        nonlocal count
        count += size // 4

    cpu.hook_add(UC_HOOK_BLOCK, trace)
    cpu.emu_start(0x10000, 0x12000, count=2000000)
    data = cpu.mem_read(0x80000, size + 6)
    if data[:3] + data[-3:] != b'\x99' * 6 or data[3] != 0:
        raise RuntimeError("destination or guard failure")
    return data, count


if __name__ == "__main__":
    directory = Path(sys.argv[1])
    for w, h in [(1, 8), (4, 1), (32, 64), (128, 128)]:
        for fmt in (3, 4):
            pre, a = run(directory / "pre.bin", w, h, fmt)
            post, b = run(directory / "post.bin", w, h, fmt)
            if pre != post:
                raise RuntimeError((w, h, fmt))
            print(w, h, fmt, a, b)
