"""Save CPU46 ARM disassembly for functions selected by sampled stacks."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess as sp


def audit(text):
    rows = re.findall(r'^\s*[0-9a-f]+:\s+[0-9a-f]{8}\s+([a-z][.a-z0-9]*)\s*([^\n]*)', text, re.M)
    memory = [(op,args) for op,args in rows if op.startswith(('ldr','str','ldm','stm','vld','vst'))]
    call = re.compile(r'^blx?(?:eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)?$')
    calls = [args for op,args in rows if call.fullmatch(op)]
    direct = [m[1] for args in calls if (m:=re.search(r'<([^>]+)>',args))]
    aliases = [args[0:args.index(',')] for op,args in rows[:20]
               if op=='mov' and re.fullmatch(r'(?:r[4-9]|sl|fp), r0',args)]
    bases = [a for a in dict.fromkeys(aliases) if a]
    by_base = {}
    for base in bases:
        operands = [m[1] or '0' for _,args in memory
                    if (m:=re.search(r'\['+base+r'(?:, #(\d+))?\]', args)) and int(m[1] or 0) <= 112]
        if operands:
            by_base[base]=dict(candidate_refs=len(operands),esp=operands.count('16'),eflags=operands.count('32'))
    return dict(arm_instructions=len(rows), vfp_neon=sum(op.startswith('v') for op,_ in rows),
                load_store=len(memory), stack_relative=sum('[sp' in args for _,args in memory),
                save_restore=sum(op.startswith(('push','pop','vpush','vpop')) for op,_ in rows),
                guest_state_candidates=by_base,direct_calls=len(direct),indirect_calls=len(calls)-len(direct),
                tls_calls=sum('emutls' in sym or 'pthread_getspecific' in sym for sym in direct),
                helpers={sym:direct.count(sym) for sym in sorted(set(direct)) if not sym.startswith('loc_')})


def extract(elf, profiles, out):
    bin_dir = Path(os.environ.get('VITASDK',Path.home()/'vitasdk'))/'bin'
    names = {'loc_1003BDD0','loc_1000C3AB','nat_vampire_1011ABC0','nat_vampire_100F7060',
             'nat_client_100CBE50','nat_client_100CBE70','nat_client_100CC570'}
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
        index[name] = dict(address=hex(a),bytes=size,**audit(text))
    (out/'index.json').write_text(json.dumps(index,indent=2)+'\n')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('elf',type=Path)
    p.add_argument('out',type=Path)
    p.add_argument('profiles',type=Path,nargs='+')
    a = p.parse_args()
    extract(a.elf,a.profiles,a.out)
