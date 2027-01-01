"""Compare two Cortex-A9 objects with Unicorn and a bytewise REPE CMPSB oracle."""
import argparse
from collections import Counter
import json
from pathlib import Path
import struct
import subprocess

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_PC

CODE, RET, CPU, SRC, DST = 0x10000, 0x11000, 0x20000, 0x30000, 0x40000


def binary(obj):
    syms = subprocess.check_output(['arm-vita-eabi-nm', '-S', str(obj)], text=True)
    offsets = next(row.split() for row in syms.splitlines() if row.endswith(' T x86_repe_cmpsb'))
    start, size = (int(value, 16) for value in offsets[:2])
    text = subprocess.check_output(['arm-vita-eabi-objcopy','-O','binary','-j','.text',str(obj),'/dev/stdout'])
    data = text[start:start+size]
    if len(data) != size or size > RET-CODE:
        raise ValueError('invalid function size')
    return data


def run(code):
    vm = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    for page in (CODE,CPU,SRC,DST):
        vm.mem_map(page, 4096)
    vm.mem_write(CODE, code)
    total = Counter()
    cases = Counter()
    counts = {}
    instructions = 0

    def trace(uc, addr, size, data):
        nonlocal instructions
        instructions += 1
    vm.hook_add(UC_HOOK_CODE, trace)

    def test(n, a, b, changed, label):
        nonlocal instructions
        x = bytes((0x91+i*73) & 255 for i in range(min(n,SRC+4096-a,DST+4096-b)))
        y = bytearray(x)
        if changed is not None:
            y[changed] ^= 0x80
        vm.mem_write(a,x)
        vm.mem_write(b,bytes(y))
        state = [1, n, 3, 4, 5, 6, a, b, 0x202] + list(range(9,32))
        vm.mem_write(CPU,struct.pack('<32I',*state))
        vm.reg_write(UC_ARM_REG_R0,CPU)
        vm.reg_write(UC_ARM_REG_SP,CPU+4096)
        vm.reg_write(UC_ARM_REG_LR,RET)
        instructions = 0
        vm.emu_start(CODE,RET,count=10000)
        used = changed+1 if changed is not None else n
        value = x[used-1] | (y[used-1]<<8) if used else 0
        state[1],state[6],state[7] = n-used,a+used,b+used
        if (vm.reg_read(UC_ARM_REG_PC) != RET or vm.reg_read(UC_ARM_REG_R0) != value or
                vm.mem_read(CPU,128) != struct.pack('<32I',*state)):
            raise ValueError((n,a,b,changed))
        total[label] += instructions
        cases[label] += 1
        if label == 'aligned' and n in (4,16,64,256) and changed in (0,n-1,None):
            counts[f'{n}_'+('equal' if changed is None else f'byte{changed}')] = instructions

    for n in (0,1,2,3,4,5,7,8,12,15,16,17,31,32,48,64,128,256):
        for pos in [None,*range(n)]:
            test(n,SRC,DST,pos,'aligned')
            test(n,SRC+1,DST+3,pos,'unaligned')
    for offset in range(1,17):
        for pos in range(offset):
            test(32,SRC+4096-offset,DST+4096-offset,pos,'guard')
    return dict(code_size=len(code),cases=cases,instructions=total,examples=counts)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('objects', nargs=2, type=Path)
    args = parser.parse_args()
    print(json.dumps(dict(zip(('before','after'),[run(binary(p)) for p in args.objects])),indent=2))
