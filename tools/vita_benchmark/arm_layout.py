"""Offline compiler controls for the same scalar solver fixture as model_host.py."""
import hashlib
import json
from pathlib import Path
import subprocess as sp
from hot_arm import audit

source=Path('build/model-test/guest.bc')
folder=Path('build/model-test/layout')
folder.mkdir(exist_ok=True)
original=sp.check_output(['llvm-dis',source,'-o','-'],text=True)
if original.count(' optsize ')!=1 or '@loc_2C002D90(' not in original:
    raise ValueError('expected one size-optimized solver')
target=['-mtriple=armv7a-none-eabihf','-mcpu=cortex-a9','-mattr=+neon,+vfp3,-thumb-mode','-float-abi=hard']
runs={}
for policy in ('size','speed'):
    ir=original if policy=='size' else original.replace(' optsize ',' ')
    bc=folder/(policy+'.bc')
    sp.run(['opt','-O2',*target,'-o',bc,'-'],input=ir,text=True,check=True)
    for allocator in ('greedy','basic'):
        for placement in (True,False):
            label=f'{policy}-{allocator}-'+('placed' if placement else 'unplaced')
            obj=folder/(label+'.o')
            sp.run(['llc','-O2',*target,'-regalloc='+allocator,
                    '-disable-block-placement='+str(not placement).lower(),'-filetype=obj',
                    '-relocation-model=static',bc,'-o',obj],check=True)
            data=sp.check_output(['arm-vita-eabi-objdump','-d',obj],text=True)
            info=audit(data)
            runs[label]={k:info[k] for k in ('arm_instructions','load_store','stack_relative','direct_calls')}
            runs[label]['text_bytes']=int(sp.check_output(['arm-vita-eabi-size',obj],text=True).splitlines()[1].split()[0])
            runs[label]['sha256']=hashlib.sha256(obj.read_bytes()).hexdigest()
print(json.dumps(dict(fixture='StudioRender 2C002D90 and entry wrapper',kind='static ARM sites',
                      llvm=sp.check_output(['llvm-config','--version'],text=True).strip(),runs=runs),indent=2))
