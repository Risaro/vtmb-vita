"""Differential Cortex-A9 trace of the translated float4 shadow uploader.

Use matching shaderapidx9 objects. Model the D3D9 COM entry and REP operations.
Counts exclude the instructions inside those external functions.
"""
from pathlib import Path
import re
import struct
import subprocess
import sys
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_SP, UC_ARM_REG_LR,
                               UC_ARM_REG_PC, UC_ARM_REG_R0)

BASE, END, DEVICE = 0x10000, 0x11000, 0x12000
CPU, STACK, API, COM, VTABLE = 0x20000, 0x21000, 0x22000, 0x24000, 0x25000
DATA, SHADOW = 0x30001, 0x40003


def words(*args):
    return struct.pack('<%dI' % len(args), *args)


def trace(obj, start, n, force, equal, zf):
    uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    uc.mem_map(BASE, 0x50000)
    code, hooks = obj
    uc.mem_write(BASE, code)
    uc.mem_write(CPU, words(1234, API, 4567, 42, STACK, 17, 18, 19, 0x202 | zf))
    uc.mem_write(STACK, words(0, start, DATA, n, force))
    uc.mem_write(API+28, words(COM))
    uc.mem_write(API+0x156c, words(SHADOW))
    uc.mem_write(COM, words(VTABLE))
    uc.mem_write(VTABLE+94*4, words(DEVICE))
    raw = bytes((i+1) % 251 for i in range(16*n))
    uc.mem_write(DATA, raw)
    uc.mem_write(SHADOW-3, b'\xcc'*4102)
    if equal:
        uc.mem_write(SHADOW+start*16, raw)
    uc.reg_write(UC_ARM_REG_R0, CPU)
    uc.reg_write(UC_ARM_REG_SP, 0x5ff00)
    uc.reg_write(UC_ARM_REG_LR, END)
    uploads, count, tails = [], 0, 0

    def callback(vm, addr, size, _):
        nonlocal count, tails
        if addr == DEVICE:
            sp, = struct.unpack('<I', vm.mem_read(CPU+16,4))
            uploads.append(bytes(vm.mem_read(sp+4,16)))
            vm.mem_write(CPU+16,words(sp+20))
            vm.reg_write(UC_ARM_REG_PC,vm.reg_read(UC_ARM_REG_LR))
            return
        count += 1
        if addr not in hooks:
            return
        op = hooks[addr]
        length, = struct.unpack('<I', vm.mem_read(CPU+4,4))
        src, dst = struct.unpack('<II', vm.mem_read(CPU+24,8))
        if op == 'x86_repe_cmpsb':
            a, b = vm.mem_read(src,length), vm.mem_read(dst,length)
            k = next((i for i in range(length) if a[i] != b[i]), length-1)
            vm.reg_write(UC_ARM_REG_R0, a[k] | b[k]<<8)
            step, length = k+1, length-k-1
        elif op == 'x86_rep_movsd':
            step, length = 4*length, 0
            vm.mem_write(dst, bytes(vm.mem_read(src,step)))
        elif op == 'x86_rep_movsb':
            assert not length
            tails += 1
            step = 0
        else:
            raise ValueError(op)
        vm.mem_write(CPU+4,words(length))
        vm.mem_write(CPU+24,words(src+step, dst+step))
        vm.reg_write(UC_ARM_REG_PC,addr+4)

    uc.hook_add(UC_HOOK_CODE,callback)
    uc.emu_start(BASE,END,count=1000)
    assert uc.reg_read(UC_ARM_REG_PC) == END
    expected = force or (not equal if n else not zf)
    assert uploads == ([words(COM,start,DATA,n)] if expected else [])
    assert uc.mem_read(SHADOW+start*16,n*16) == raw
    return (uc.mem_read(CPU,128), uc.mem_read(SHADOW-3,4102), uploads), count, tails


def extract(path):
    asm = subprocess.check_output(['arm-vita-eabi-objdump','-dr','--disassemble=loc_2A01D100',path],text=True)
    ops = re.findall(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s', asm, re.M)
    first = int(ops[0][0],16)
    assert all(int(addr,16) == first+4*i for i,(addr,_) in enumerate(ops))
    hooks = {BASE+int(addr,16)-first:name for addr,name in
             re.findall(r'^\s*([0-9a-f]+): R_ARM_CALL\s+(\w+)',asm,re.M)}
    return words(*(int(value,16) for _,value in ops)), hooks


if __name__ == '__main__':
    before, after = map(extract, map(Path,sys.argv[1:]))
    cases = copies = 0
    for start,n in ((0,0),(0,1),(255,1),(3,4),(32,64),(0,256)):
        for force in (0,1):
            for equal in (False,True):
                for zf in (0,64):
                    a,pre,t = trace(before,start,n,force,equal,zf)
                    b,post,u = trace(after,start,n,force,equal,zf)
                    assert a == b and not u and t == len(a[2])
                    if t:
                        assert pre-post == 5
                    elif pre != post:
                        raise AssertionError('skip changed')
                    cases += 1
                    copies += t
    print(cases,'matching traces,',copies,'redundant calls removed')
