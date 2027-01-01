"""Resolve archived prof35 markers by linked Vampire section, including native tail transfers."""
from collections import Counter, defaultdict
from pathlib import Path
import json,re
from audit_replacements import profile, require, sha, tool
elf = Path('build/vita-gameos-prof35/vtmb.elf')
obj = Path('build/p35/vita/vampire.o')
symbols = defaultdict(set)
for addr, name in re.findall(r'^([0-9a-f]+) [tT] (\S+)$',tool('nm','-n',elf),re.M):
    symbols[int(addr,16)].add(name)
by_name = {s:a for a,names in symbols.items() for s in names if s.startswith('vampire_fn_')}
sections=defaultdict(list)
for a,section,name in re.findall(r'^([0-9a-f]+) [lg]\s+F (\.text(?:\.hot)?)\s+[0-9a-f]+ (?:\.hidden )?(\S+)$',tool('objdump','-t',obj),re.M):
    sections[section].append((int(a,16),name))
markers={}
for section,items in sections.items():
    anchors=Counter(by_name[s]-off for off,s in items if s in by_name)
    require(len(anchors)==1 and sum(anchors.values())>=10,'unresolved module location')
    base=next(iter(anchors))
    guests=[(base+off,s) for off,s in items if s.startswith('loc_')]
    require(all(s in symbols.get(a,()) for a,s in guests),'mismatched guest symbol')
    markers.update(guests)
markers[next(a for a,names in symbols.items() if 'bl_prof_frame' in names)]='bl_prof_frame'
out={'elf_sha256':sha(elf),'object_sha256':sha(obj),'markers':len(markers)-1,'scenes':{}}
for name in ['cityprof','beachprof']:
    folder=Path('build/bench/runs')/name
    data=json.loads((folder/'hotspots.json').read_text())
    require(data['elf_sha256']==out['elf_sha256'] and data['eboot_sha256']==sha(elf.with_name('eboot.bin')),'binary mismatch')
    rows=profile((folder/'log.txt').read_text(errors='replace'),markers)
    samples=Counter()
    total=0
    for (previous,_,_),(_,n,counts) in zip(rows,rows[1:]):
        if previous>=360:
            samples.update({k:v for k,v in counts.items() if k.startswith('loc_')})
            total+=n
    require(total==data['samples'],'window mismatch')
    out['scenes'][data['scenario']]=dict(samples=total,reported_vampire=sum(samples.values()),top=dict(samples.most_common(20)))
targets = {}
for name in sorted(set().union(*(s['top'] for s in out['scenes'].values()))):
    address, = (a for a,s in markers.items() if s==name)
    insns = tool('objdump','-d','--start-address='+hex(address),'--stop-address='+hex(address+16),elf)
    target = re.search(r'^\s*'+format(address+12,'x')+r':\s+[0-9a-f]+\s+b\s+[0-9a-f]+ <(nat_thunk_vampire_[0-9A-F]+)>',insns,re.M)
    if target and re.search(r'str\s+r1, \[r0, #112\]',insns):
        targets[name]=target[1]
out['direct_native_transfers']=targets
print(json.dumps(out,indent=2))
