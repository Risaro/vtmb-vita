"""Replay CPU46 brush clipping against the experimental ARM binary."""
from collections import Counter
from pathlib import Path
import hashlib
import json
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/vita_benchmark'))
from guest_trace import Trace, WALK, CPU, BRUSH, check


def load(label, fused):
    folder = ROOT/'build/bench'/label
    hashes = {k:v for v,k in map(str.split,(folder/'artifacts.sha256').read_text().splitlines())}
    elf = folder/'vtmb.elf'
    with elf.open('rb') as f:
        check(hashlib.file_digest(f,'sha256').hexdigest() == hashes[elf.name], 'unexpected binary')
    return Trace(elf,fused), hashes[elf.name]


def run(trace, point, mode):
    result = trace.sweep(point,mode)
    vm = trace.vm
    state = (vm.mem_read(trace.g['20348A08'],56),vm.mem_read(BRUSH,24),
             vm.mem_read(CPU+12,24), vm.mem_read(CPU+36,12))
    stats = sum(result['exclusive'].values(), start=Counter())
    return state, dict(instructions=result['inclusive'][WALK]['predicate_passed'],
                       memory=stats['memory_instructions'],
                       registers=stats['register_read_instructions']+stats['register_write_instructions'],
                       flags=stats['eflags_read_instructions']+stats['eflags_write_instructions'])


if __name__ == '__main__':
    a,old = load('cpu46',False)
    b,new = load('edges46',True)
    cases = {}
    for point in (True, False):
        for mode in ('masked','miss','hit','inside'):
            key = ('point' if point else 'box')+'_'+mode
            x,baseline = run(a,point,mode)
            y,trial = run(b,point,mode)
            check(x==y,'observable state changed in '+key)
            cases[key] = {k:[v,trial[k]] for k,v in baseline.items()}
    print(json.dumps(dict(elf_sha256=[old,new],cases=cases),indent=2))
