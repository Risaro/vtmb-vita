"""Differential ARM replay of CPU46 engine tracks. Only local ARM code is executed."""
from collections import defaultdict
import hashlib
from pathlib import Path
from random import Random
from struct import pack_into, unpack_from
import sys
import unicorn as u
from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_LR, UC_ARM_REG_SP, UC_ARM_REG_PC,
                               UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC)

REFERENCE = 0x8101b6b8
FAST = 0x800000
RET = 0x82c3bec8
CPU = 0x121000
STOP = 0x900000
PART, DEF, KEYS, PAIRS = CPU+0x200, CPU+0x400, CPU+0x500, CPU+0x600


def replay(elf, replacement):
    vm = u.Uc(u.UC_ARCH_ARM, u.UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    vm.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000)
    vm.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
    vm.mem_map(CPU, 0x1000)
    vm.mem_map(0x20000, 0x1000)
    vm.mem_map(REFERENCE & ~4095, 0x2000)
    vm.mem_map(FAST, 0x1000)
    with elf.open('rb') as f:
        assert hashlib.file_digest(f, 'sha256').hexdigest() == 'd366ef93f8b0f1b1114309a7574875f7133660414bc15dde6716f0d92593db44'
        f.seek(REFERENCE-0x81000000+0x1000)
        vm.mem_write(REFERENCE, f.read(0xf90))
    vm.mem_write(FAST, replacement.read_bytes())
    # Basic block sizes count ARM instructions encountered, including predicated-off operations.
    instructions = 0

    def trace(vm, pc, size, data):
        nonlocal instructions
        instructions += size // 4
    vm.hook_add(u.UC_HOOK_BLOCK, trace)

    def call(pc, state):
        nonlocal instructions
        vm.mem_write(CPU, bytes(state))
        vm.reg_write(UC_ARM_REG_R0, CPU)
        vm.reg_write(UC_ARM_REG_SP, 0x21000)
        vm.reg_write(UC_ARM_REG_LR, STOP)
        instructions = 0
        vm.emu_start(pc, STOP, count=50000)
        assert vm.reg_read(UC_ARM_REG_PC) == STOP
        assert vm.reg_read(UC_ARM_REG_SP) == 0x21000
        return vm.mem_read(CPU, len(state)), vm.reg_read(UC_ARM_REG_R0), instructions

    rng = Random(87)
    totals = defaultdict(lambda: [0,0,0])
    for case in range(2800):
        raw = bytearray(rng.randbytes(4096))
        def put(address, fmt, *values):
            pack_into('<'+fmt, raw, address-CPU, *values)

        sp = CPU + 0x180 + 4*(case % 2)
        put(CPU+16, 'I', sp)
        put(CPU+36, 'I', case%8)
        put(sp, 'IIf', RET, PART, .125)
        first = rng.randrange(19)
        end = rng.randrange(19)
        mask = rng.randrange(1 << 18)
        if case%3 == 0:
            first, end, mask = 0, 18, rng.choice([1, 0x20001, 0x3ffff, 0])
        life = rng.choice([0., .5, .875, 1.])
        flags = rng.choice([0,2,0x1000,0x20,0x02|0x1000])
        count = rng.choice([0,0,0,1,2])
        future = rng.choice([False, True])
        put(PART+4, 'I', DEF)
        put(PART+0x10, 'IIHHffI', 2, mask, first, end, life, 1., flags)
        put(PART+0x1a4, 'I', PAIRS)
        put(DEF+0xa4, 'I', KEYS)
        put(DEF+0xb0, 'I', 3 if future else 2)
        put(DEF+0xc4, 'I', count)
        put(KEYS+2*28+8, 'f', 2.)
        def scalar():
            return rng.uniform(-1000,1000)
        def time():
            return rng.choice([life-.1, life, life+.05, life+.125, life+.25])
        for i in range(18):
            put(PART+0x9c+12*i, 'fff', scalar(), scalar(), time())
        for i in range(count):
            for j in range(19):
                put(PAIRS+i*384+4+20*j, '5f', scalar(), scalar(), scalar(), scalar(), time())
        if case >= 2200:
            dt = rng.uniform(-0.2,0.2)
            rate = rng.uniform(0.,2.)
            put(sp+8, 'f', dt)
            put(PART+0x20, 'f', rate)
            put(PART+0x14, 'I', rng.getrandbits(32))
        elif case >= 1200:
            # Exercise subnormal and signed zeros, infinities, and NaN payload
            # selection. VMLA and separate VMUL + VADD differ for two NaNs.
            def special(addr):
                put(addr, 'I', rng.choice([0, 0x80000000, 1, 0x007fffff, 0x7f7fffff,
                                            0x7f800000, 0xff800000, 0x7fc00bad, 0x7fa00bad]))
            for i in range(18):
                addr = PART+0x9c+12*i
                if case%2:
                    special(addr+rng.randrange(3)*4)
                else:
                    put(addr,'II',0x7fc00bad,0x7fc00ccc)
            for i in range(count):
                for j in range(19):
                    addr = PAIRS+i*384+4+20*j
                    if case%2:
                        special(addr+rng.randrange(5)*4)
                    else:
                        put(addr,'4I',0x7fc00bad,0x7fc00ccc,0x7fc00dea,0x7fc00ddd)
        if case < 5:
            if case == 0:
                put(sp, 'I', RET + 4)
            elif case == 1:
                put(PART+0x1c, 'ffI', 1., 1., 4)
            elif case == 2:
                put(PART+0x20, 'f', float('nan'))
            else:
                put(DEF+0xb0, 'I', 3)
                put(KEYS+2*28+8, 'f', life + (0.125 if case==3 else 0.1))
            result, handled, _ = call(FAST, raw)
            assert not handled and result == raw
            continue
        oracle, _, before = call(REFERENCE, raw)
        result, handled, after = call(FAST, raw)
        assert handled == 1
        if result != oracle:
            offsets = [(hex(i), hex(unpack_from('<I',oracle,i)[0]), hex(unpack_from('<I',result,i)[0]))
                       for i in range(0,len(raw),4) if oracle[i:i+4] != result[i:i+4]]
            raise AssertionError((case,life,flags,count,future,first,end,hex(mask),offsets[:8]))
        group = 'emitter' if count else ('tracks' if first < min(end,10 if flags&2 else 18) else 'empty')
        row = totals['random' if case >= 2200 else 'special' if case >= 1200 else group]
        row[0] += 1
        row[1] += before
        row[2] += after
    print(dict(totals))


if __name__ == '__main__':
    replay(*(Path(v) for v in sys.argv[1:]))
