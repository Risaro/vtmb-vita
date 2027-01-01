"""Compare guest state on entry to the first external call or on return."""
from pathlib import Path
from random import Random
from struct import pack_into, unpack_from

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_SP, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2,
                               UC_ARM_REG_FPEXC, UC_CPU_ARM_CORTEX_A9)

ROOT = Path(__file__).resolve().parents[2] / "build" / "flags"


class Trace:
    def __init__(self, mode):
        assert (ROOT / f"{mode}.syms").read_bytes() == (ROOT / "orig.syms").read_bytes()
        elf = (ROOT / f"{mode}.elf").read_bytes()
        self.entry, = unpack_from("<I", elf, 24)
        self.total = 0
        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
        cpu.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
        cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        cpu.mem_map(0x10000, 0x80000)
        cpu.mem_write(0x10000, (ROOT / f"{mode}.bin").read_bytes())
        cpu.hook_add(UC_HOOK_CODE, self.block)

    def block(self, cpu, pc, size, data):
        if 0x30000 <= pc < 0x30100:
            cpu.emu_stop()
        else:
            self.total += size // 4

    def run(self, guest):
        cpu = self.cpu
        cpu.mem_write(0x40000, guest)
        cpu.reg_write(UC_ARM_REG_R0, 0x40000)
        cpu.reg_write(UC_ARM_REG_SP, 0x8ff00)
        cpu.reg_write(UC_ARM_REG_LR, 0x30000)
        cpu.emu_start(self.entry, 0x30000, count=5000)
        pc = cpu.reg_read(UC_ARM_REG_PC)
        assert 0x30000 <= pc < 0x30100
        return pc, cpu.mem_read(0x40000, len(guest))


if __name__ == "__main__":
    rng = Random(87)
    traces = [Trace(mode) for mode in ("orig", "dead", "sink", "sink.late")]
    for case in range(256):
        state = bytearray(0x3000)
        state[:128] = rng.randbytes(128)
        pack_into("<I", state, 4, 0x41000)
        pack_into("<I", state, 16, 0x42800)
        pack_into("<I", state, 36, case & 7)
        pack_into("<II", state, 0x2800, 0x30000, rng.getrandbits(32))
        pack_into("<I", state, 0x1004, 0x41800)
        pack_into("<I", state, 0x1800, 0x41900)
        pack_into("<128I", state, 0x1900, *([0x30080] * 128))
        state[0x11e0] = case & 1
        expected = traces[0].run(bytes(state))
        for trace in traces[1:]:
            assert expected == trace.run(bytes(state)), case
    print("256 loc_2A025180 guest states match. ARM instructions (orig, dead, sink, sink.late)",
          [trace.total for trace in traces])
