"""Save CPU46 ARM disassembly for functions selected by sampled stacks."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess as sp


def extract(elf, profiles, out):
    bin_dir = Path(os.environ.get('VITASDK',Path.home()/'vitasdk'))/'bin'
    names = set()
    for path in profiles:
        lanes = json.loads(path.read_text())['lanes']
        for lane in lanes.values():
            names.update(r['symbol'] for r in lane['top_guest'] if r['self'] > 0)
            names.update(k for k,v in lane.get('scopes',{}).items() if v['sample'])
    listing = sp.check_output([bin_dir/'arm-vita-eabi-nm','-n','-S',elf],text=True)
    symbols = {}
    for a,n,s in re.findall(r'^([0-9a-f]+) ([0-9a-f]+) [tT] (\S+)$', listing, re.M):
        if s in names and re.fullmatch(r'[A-Za-z0-9_.]+',s):
            symbols.setdefault(s,[]).append((int(a,16),int(n,16)))
    out.mkdir(parents=True,exist_ok=False)
    index = {}
    for name in sorted(names):
        entries = symbols.get(name,[])
        if len(entries) != 1:
            index[name] = None
            continue
        a,size = entries[0]
        cmd = [bin_dir/'arm-vita-eabi-objdump','-d',f'--start-address={a}',f'--stop-address={a+size}',elf]
        text = sp.check_output(cmd,text=True)
        (out/(name+'.asm')).write_text(text)
        insns = re.findall(r'^\s*[0-9a-f]+:\s+[0-9a-f]{8}\s+([a-z][.a-z0-9]*)',text,re.M)
        index[name] = dict(address=hex(a),bytes=size,arm_instructions=len(insns),
                           vfp_neon=sum(i.startswith('v') for i in insns),
                           load_store=sum(i.startswith(('ldr','str','ldm','stm','vld','vst')) for i in insns))
    (out/'index.json').write_text(json.dumps(index,indent=2)+'\n')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('elf',type=Path)
    p.add_argument('out',type=Path)
    p.add_argument('profiles',type=Path,nargs='+')
    a = p.parse_args()
    extract(a.elf,a.profiles,a.out)
