"""Functional replay of the actual linked scene entry points. No timing model."""
import hashlib
import json
import random
from pathlib import Path
import struct
import sys
import unicorn as uc
from unicorn.arm_const import (UC_CPU_ARM_CORTEX_A9, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC, UC_ARM_REG_LR,
                               UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_PC,UC_ARM_REG_SP)
from guest_trace import tool

CPU=0x10000
STACK=0x20000
SELF=0x21000
HDR=0x22000
INPUT=0x23000
OUTPUT=0x24000
PLANES=0x25000
STOP=0x50000


def test(elf):
    names='prop prop_id game mode model_header reused checks rejected disabled mismatches nat_guest_return sceClibMemcpy sceClibMemset sceClibMemcmp'.split()
    ids=('20078440','2C004E10')
    names.extend(prefix+addr for addr in ids for prefix in ('loc_','scene_original_'))
    syms={}
    for line in tool('nm','-S',elf).splitlines():
        row=line.split()
        if len(row) in (3,4) and row[-1] in names:
            assert row[-1] not in syms
            syms[row[-1]]=int(row[0],16)
    assert set(syms)==set(names),set(names)-set(syms)
    vm=uc.Uc(uc.UC_ARCH_ARM,uc.UC_MODE_ARM)
    vm.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
    vm.reg_write(UC_ARM_REG_C1_C0_2,0xf00000)
    vm.reg_write(UC_ARM_REG_FPEXC,1<<30)
    vm.mem_map(CPU,STOP-CPU)
    def libc(v,addr,size,user):
        a,b,n=[v.reg_read(reg) for reg in (UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2)]
        assert n<4096
        if addr==syms['sceClibMemset']:
            v.mem_write(a,bytes([b&255])*n)
        elif addr==syms['sceClibMemcpy']:
            v.mem_write(a,bytes(v.mem_read(b,n)))
        else:
            x,y=v.mem_read(a,n),v.mem_read(b,n)
            v.reg_write(UC_ARM_REG_R0,int(x>y)-int(x<y))
        v.reg_write(UC_ARM_REG_PC,v.reg_read(UC_ARM_REG_LR))
    for k in ('sceClibMemcmp','sceClibMemset','sceClibMemcpy'):
        vm.hook_add(uc.UC_HOOK_CODE,libc,begin=syms[k],end=syms[k])
    vm.hook_add(uc.UC_HOOK_MEM_INVALID, lambda v,a,x,n,y,z: print(fn,case,repeat,hex(v.reg_read(UC_ARM_REG_PC)),hex(x)))
    with elf.open('rb') as f:
        header=f.read(52)
        ofs=struct.unpack_from('<I',header,28)[0]
        stride,n=struct.unpack_from('<HH',header,42)
        for i in range(n):
            f.seek(ofs+i*stride)
            typ,start,addr,_,size,memsize=struct.unpack('<6I',f.read(24))
            if typ==1:
                vm.mem_map(addr,(memsize+4095)&~4095)
                f.seek(start)
                vm.mem_write(addr,f.read(size))
    def put(at,fmt,*args):
        vm.mem_write(at,struct.pack('<'+fmt,*args))
    for k,value in dict(prop=SELF,prop_id=7,mode=2,game=CPU,model_header=HDR).items():
        put(syms[k],'I',value)
    put(SELF+0x5c,'II',INPUT,OUTPUT)
    put(HDR,'4s','IDST'.encode())
    put(HDR+0x8c,'I',1024)
    put(HDR+0xf0,'II',1,256)
    rng=random.Random(123)
    results={}
    for index,name in enumerate(ids):
        differences=set()
        for case in range(64):
            if index:
                args=[HDR]
                for addr in (INPUT,HDR+0x158):
                    put(addr,'12f',*(rng.uniform(-20,20) for _ in range(12)))
            else:
                args=[INPUT,INPUT+12,PLANES]
                put(INPUT,'6f',-5,-3,-1,5,3,1)
                for j in range(4):
                    normal=[rng.uniform(-1,1) for _ in range(3)]
                    signs=sum(1<<k for k,x in enumerate(normal) if x<0)
                    put(PLANES+20*j,'4fBBH',*normal,rng.uniform(-10,10),3,signs,0)
            for repeat in range(5):
                put(CPU,'12I',0,SELF,11,7,STACK,8,9,10,0x202,0,0,0x37f)
                vm.mem_write(CPU+48,bytes(80))
                put(STACK,'I'*(1+len(args)),syms['nat_guest_return'],*args)
                vm.mem_write(OUTPUT,b'\xff'*48)
                vm.reg_write(UC_ARM_REG_R0,CPU)
                vm.reg_write(UC_ARM_REG_SP,STOP)
                vm.reg_write(UC_ARM_REG_LR,STOP)
                fn=('loc_' if repeat else 'scene_original_')+name
                vm.emu_start(syms[fn],STOP,count=100000)
                assert vm.reg_read(UC_ARM_REG_PC)==STOP and vm.reg_read(UC_ARM_REG_SP)==STOP
                state=vm.mem_read(CPU,128)
                data=vm.mem_read(OUTPUT,48)
                if not repeat:
                    expected,output=state,data
                assert data==output,(name,case,repeat)
                differences.update(i for i,(a,b) in enumerate(zip(state,expected)) if a!=b)
        results[name]=dict(cases=64,changed_cpu_bytes=sorted(differences))
    for field in ('reused','checks','rejected'):
        results[field]=struct.unpack('<II',vm.mem_read(syms[field],8))
    assert all(not results[key]['changed_cpu_bytes'] for key in ids)
    assert results['reused']==(0,64) and results['checks']==(0,128)
    with elf.open('rb') as f:
        results['elf_sha256']=hashlib.file_digest(f,'sha256').hexdigest()
    results['passed']=True
    print(json.dumps(results,indent=2))


if __name__=='__main__':
    if not __debug__: raise RuntimeError('checks require assertions')
    test(Path(sys.argv[1]))
