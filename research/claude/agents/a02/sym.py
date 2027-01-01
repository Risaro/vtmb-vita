# sym.py <profile dir> <elf> [n] [text base in the emulator]: self time by guest function, per thread
import sys,bisect,re,subprocess,collections
d,elf=sys.argv[1:3]; top=int(sys.argv[3]) if len(sys.argv)>3 else 45
pid=open(d+'/pid').read().strip()
m=[]
for l in open(f'{d}/perf-{pid}.map',errors='replace'):
    a=l.split(None,2)
    try: m.append((int(a[0],16),int(a[1],16),a[2].strip()))
    except Exception: pass
last={}  # a block may be emitted twice at an address after an invalidation: the last wins
for a,n,s in m: last[a]=(n,s)
ad=sorted(last)
sy=[]
for l in subprocess.run(['/home/liksa/vitasdk/bin/arm-vita-eabi-nm','-n',elf],capture_output=True,text=True).stdout.splitlines():
    p=l.split()
    if len(p)==3 and p[1] in 'tT': sy.append((int(p[0],16)&~1,p[2]))
sa=[x[0] for x in sy]
thr=dict(l.split(None,1) for l in open(d+'/threads') if len(l.split())>1)
maps=[]
for l in open(d+'/maps'):
    a=l.split(); r=a[0].split('-'); maps.append((int(r[0],16),int(r[1],16),a[5] if len(a)>5 else 'anon'))
ms=[x[0] for x in maps]
base=int(sys.argv[4],16) if len(sys.argv)>4 else None
cnt=collections.defaultdict(collections.Counter); names=collections.Counter()
for l in open(d+'/s.txt'):
    t,ip=l.split(); ip=int(ip,16); i=bisect.bisect_right(ad,ip)-1; k=None
    if i>=0 and ip<ad[i]+last[ad[i]][0]:
        s=last[ad[i]][1]; g=re.search(r'(?:a32|t32|arm|thumb)\w*?_([0-9A-Fa-f]{8})',s) or re.search(r'([0-9A-Fa-f]{8})',s)
        if g:
            pc=int(g[1],16); names['jit']+=1
            if base is not None: pc=pc-base+sa[0] if False else pc-base
            j=bisect.bisect_right(sa,pc)-1; k=sy[j][1] if j>=0 and pc<sa[-1]+4096 else 'pc %08x'%pc
        else: k='['+s+']'
    if k is None:
        i=bisect.bisect_right(ms,ip)-1; k='{'+(maps[i][2].split('/')[-1] if i>=0 and ip<maps[i][1] else '?')+'}'
    cnt[t][k]+=1
if len(sys.argv)>5: import pickle; pickle.dump(dict(cnt),open(sys.argv[5],'wb'))
for t,c in sorted(cnt.items(),key=lambda x:-sum(x[1].values()))[:3]:
    n=sum(c.values()); print(f'== thread {t} {thr.get(t,"?").strip()} {n} samples')
    for k,v in c.most_common(top): print(f'{100*v/n:6.2f}% {v:6d} {k}')
