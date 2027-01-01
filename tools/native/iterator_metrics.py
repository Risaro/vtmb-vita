"""Measure instructions and memory events in isolated ARM iterator calls."""
from collections import Counter
import json
from pathlib import Path
import tempfile

import unicorn as uc
from test_server_iterator import Machine, ITERATOR, HELPER, CPU, ESP, STACK, RET, build


class Trace(Machine):
    def __init__(self,obj,tmp):
        super().__init__(obj,tmp)
        self.vm.hook_add(uc.UC_HOOK_MEM_READ|uc.UC_HOOK_MEM_WRITE,self.memory)

    def record(self,vm,pc,size,data):
        super().record(vm,pc,size,data)
        word=int.from_bytes(vm.mem_read(pc,4),'little')
        if pc==self.sym[HELPER]:
            self.events['guest_round_trips']+=1
        if pc==RET:
            self.events['guest_return_trampolines']+=1
        if word&0x0ffffff0==0x012fff30:
            self.events['blx_register']+=1

    def memory(self,vm,access,address,size,value,data):
        if CPU<=address<CPU+120:
            kind='cpu_state'
        elif ESP-128<=address<ESP+64:
            kind='guest_stack'
        elif STACK-512<=address<STACK:
            kind='arm_stack'
        else:
            kind='other'
        op='read' if access==uc.UC_MEM_READ else 'write'
        self.events[kind+'_'+op+'_bytes']+=size

    def measure(self,case):
        self.events=Counter()
        state=self.iterator(case,bytes(4096))
        self.events['instruction_hooks']=len(self.trace)
        return state,self.events


def evaluate():
    original=Path('build/guest46/vita/vampire.o')
    with tempfile.TemporaryDirectory() as d:
        folder=Path(d)
        candidate=folder/'test.o'
        build(original,candidate)
        a,b=Trace(original,folder),Trace(candidate,folder)
        results={}
        for case in ('next','head','invalid','end','override'):
            state,x=a.measure(case)
            other,y=b.measure(case)
            if state!=other:
                raise ValueError('state mismatch '+case)
            results[case]={k:[x[k],y[k]] for k in sorted(x.keys()|y.keys())}
        return dict(columns=['cpu46','iterator46'],cases=results)


if __name__=='__main__':
    print(json.dumps(evaluate(),indent=2))
