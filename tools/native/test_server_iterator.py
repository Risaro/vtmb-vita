"""Differential replay of the actual CPU46 object against the isolated candidate."""
import argparse
from pathlib import Path
import random
import struct
import subprocess
import tempfile

import unicorn as uc
from unicorn import arm_const as arm
from server_iterator import SDK, HELPER, ITERATOR, GETTERS, build, run

BASE, END, RET = 0x100000, 0x1f00000, 0x2000000
CPU, ESP, STACK = 0x3000000, 0x3000800, 0x3002000
LIST, NODES, VTABLE = 0x3003000, 0x3020000, 0x3021000
CURRENT, OTHER = 0x3022000, 0x3023000
TARGETS = ["loc_10006393", "loc_10006D07"]


class Machine:
    def __init__(self, path, tmp):
        nm = SDK / "arm-vita-eabi-nm"
        elf, text = tmp / "test.elf", tmp / "text.bin"
        # Link only to resolve relocations. The sole external path exercised
        # below is the original empty nat_guest_return (bx lr).
        externs = subprocess.check_output([nm, "-u", path], text=True)
        args = ["--defsym=" + row.split()[-1] + "=" + hex(RET) for row in externs.splitlines()]
        subprocess.run(["ld.lld", *args, "-e", "0", "-Ttext=" + hex(BASE), path, "-o", elf], check=True)
        self.sym = {}
        for row in subprocess.check_output([nm, elf], text=True).splitlines():
            addr, _, name = row.split(maxsplit=2)
            self.sym[name] = int(addr, 16)
        run("objcopy", "-O", "binary", "-j", ".text", elf, text)
        self.vm = u = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_ARM)
        u.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_A9)
        u.mem_map(BASE, 0x1000000)
        u.mem_write(BASE, text.read_bytes())
        u.mem_map(RET, 4096)
        u.mem_write(RET, struct.pack("<I", 0xe12fff1e))
        u.mem_map(CPU, 0x24000)
        u.hook_add(uc.UC_HOOK_CODE, self.record)

    def record(self, _, pc, size, data):
        self.trace.append(pc)

    def invoke(self, entry, arg1, arg2, state):
        u = self.vm
        u.mem_write(CPU, state)
        u.mem_write(CPU + 16, struct.pack("<I", ESP))
        u.reg_write(arm.UC_ARM_REG_SP, STACK)
        u.reg_write(arm.UC_ARM_REG_LR, END)
        for i, v in enumerate([CPU, arg1, arg2] + list(range(3, 12))):
            u.reg_write(arm.UC_ARM_REG_R0 + i, v)
        self.trace = []
        u.emu_start(self.sym[entry], END, count=500)
        if u.reg_read(arm.UC_ARM_REG_PC) != END or u.reg_read(arm.UC_ARM_REG_SP) != STACK:
            raise RuntimeError("ABI return failed")
        return (u.reg_read(arm.UC_ARM_REG_R0), u.mem_read(CPU, len(state)),
                tuple(u.reg_read(arm.UC_ARM_REG_R0 + i) for i in range(4, 12)))

    def iterator(self, case, state):
        def put(addr, *words):
            self.vm.mem_write(addr, struct.pack("<" + "I"*len(words), *words))
        put(LIST+4, CURRENT, 1, 0, OTHER, 1, 1)
        put(LIST+0x18004, NODES, 0, 0, 0)
        put(NODES, 0, 0xffff if case == "end" else 0x10001, 0xffff0000)
        put(CURRENT, VTABLE)
        put(OTHER, VTABLE)
        put(CURRENT+0x448, 0xffffffff if case == "invalid" else 8192)
        put(VTABLE+4, self.sym[TARGETS[0]])
        put(VTABLE+16, self.sym[TARGETS[0 if case == "override" else 1]])
        return self.invoke(ITERATOR, LIST, 0 if case == "head" else CURRENT, state)


def check(original, directory):
    obj = directory / "candidate.o"
    build(original, obj)
    old, new = Machine(original, directory), Machine(obj, directory)
    rng = random.Random(46)
    for i, name in enumerate(GETTERS.values()):
        for slot in (i, 1-i):
            for _ in range(256):
                entity, state = rng.getrandbits(32), rng.randbytes(4096)
                a = old.invoke(HELPER, old.sym[TARGETS[slot]], entity, state)
                b = new.invoke(name, new.sym[TARGETS[slot]], entity, state)
                if a != b or (new.sym[HELPER] in new.trace) != (i != slot):
                    raise RuntimeError("getter mismatch")
            print(name, TARGETS[slot], "256 matched, instructions", len(old.trace), len(new.trace))
    for case in ("next", "head", "invalid", "end", "override"):
        state = rng.randbytes(4096)
        a, b = old.iterator(case, state), new.iterator(case, state)
        expected = {"next": OTHER, "head": CURRENT, "invalid": 0, "end": 0, "override": OTHER+0x448}
        if a != b or a[0] != expected[case]:
            raise RuntimeError(f"iterator {case}: {a[0]:x} / {b[0]:x}")
        print(case, "matched, instructions", len(old.trace), len(new.trace))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("original", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        check(args.original, Path(tmp))
