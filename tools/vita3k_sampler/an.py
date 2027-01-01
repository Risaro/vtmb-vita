import sys,struct,bisect,subprocess,collections,os,pickle
elf,binf=sys.argv[1:3]
cache=elf.replace('/','_')+'.sym'
if not os.path.exists(cache):
    o=subprocess.run([os.path.expanduser('~/vitasdk/bin/arm-vita-eabi-nm'),'-n',elf],capture_output=True,text=True).stdout
    d={}
    for l in o.splitlines():
        p=l.split()
        if len(p)==3 and p[1] in 'tTwW' and not p[2].startswith('$'): d.setdefault(int(p[0],16)&~1,p[2])
    pickle.dump(sorted(d.items()),open(cache,'wb'))
syms=pickle.load(open(cache,'rb')); addrs=[a for a,_ in syms]; names=[n for _,n in syms]
f=open(elf,'rb').read(); off,va,sz=struct.unpack_from('<I',f,struct.unpack_from('<I',f,28)[0]+4)[0],0x81000000,0x2ca8590
import array
T=array.array('I'); T.frombytes(f[off:off+(sz&~3)]); n=len(T)
def fn(a): return bisect.bisect_right(addrs,a)-1
fc={}
def frame(i):  # (bytes of frame, offset of lr from sp) after the prologue, or None
    if i in fc: return fc[i]
    a=addrs[i]; w=(a-va)>>2; size=0; lr=None; r=None
    for k in range(w,min(w+40,n)):
        x=T[k]
        if x&0xffff0000==0xe92d0000: c=bin(x&0xffff).count('1')*4; size+=c; lr=size if x&0x4000 else lr; 
        elif x==0xe52de004: size+=4; lr=size
        elif x&0xffbf0f00==0xed2d0b00: size+=(x&0xff)*4
        elif x&0xfffff000==0xe24dd000:
            rot=(x>>8&15)*2; v=x&255; size+=(v>>rot|v<<(32-rot))&0xffffffff if rot else v
        elif x&0x0e000000==0x0a000000 and lr is None or x&0x0ffffff0==0x012fff10: break
        elif x&0x0e000000==0x0a000000 and not (x>>28<14) : break
    if lr is not None: r=(size,size-4) if True else None
    # lr is the highest word of the first push that holds it
    if lr is not None: 
        r=(size, size-first_lr(a,w))
    fc[i]=r; return r
def first_lr(a,w):
    s=0
    for k in range(w,min(w+40,n)):
        x=T[k]
        if x&0xffff0000==0xe92d0000:
            c=bin(x&0xffff).count('1')*4; s+=c
            if x&0x4000: return s-c+4   # lr is the top register of the list: first pushed word
        elif x==0xe52de004: return s+4
        elif x&0xffbf0f00==0xed2d0b00: s+=(x&0xff)*4
        elif x&0xfffff000==0xe24dd000: pass
    return s
def isret(a):
    if a&3 or not va+4<=a<va+sz: return 0
    x=T[(a-va>>2)-1]
    return x&0x0f000000==0x0b000000 or x&0x0ffffff0==0x012fff30
def target(a):  # of the call before return address a
    x=T[(a-va>>2)-1]
    if x&0x0f000000==0x0b000000:
        o=x&0xffffff; o-=(o>>23)<<24; return (a-4+8+o*4)&0xffffffff
def stack(r,st):
    w=struct.unpack('<3072I',st); out=[]
    lr,pc=r[14],r[15]; sp=0
    if isret(lr):
        t=target(lr)
        # in the callee of the last call, unless the last indirect jump returned there
        if pc==lr or (fn(pc)==fn(lr)): cur=fn(pc); 
        elif t is not None: cur=fn(t)
        else: cur=fn(pc)
    else: cur=fn(pc)
    out.append(cur); pos=0; miss=0
    while len(out)<200:
        fr=frame(cur); nx=None
        if fr and pos+fr[0]<=12288:
            a=w[(pos+fr[1])>>2] if (pos+fr[1])>>2<3072 else 0
            if isret(a): 
                t=target(a)
                if t is None or 1: nx=(a,pos+fr[0])
        if nx is None and fr is None and len(out)==1 and isret(lr) and fn(lr)!=cur: nx=(lr,pos)
        if nx is None:
            miss+=1
            for k in range(pos>>2,min((pos>>2)+600,3072)):
                if isret(w[k]):
                    # accept if the candidate's own frame unwinds too
                    c=fn(w[k]); g=frame(c)
                    if g and (k+1)*4+g[1]<12288:
                        for e in (4,8,12,0): pass
                    nx=(w[k],k*4+4); break
        if nx is None: break
        cur=fn(nx[0]); pos=nx[1]; out.append(cur)
    return out,miss
if __name__=='__main__':
    raw=open(binf,'rb').read(); rec=72+12288; per=collections.defaultdict(list)
    for o in range(4,len(raw)-rec+1,rec):
        i,t=struct.unpack_from('<2I',raw,o); per[i].append((t,struct.unpack_from('<16I',raw,o+8),raw[o+72:o+rec]))
    res={}
    for i,l in per.items():
        S=[(t,)+stack(r,s) for t,r,s in l]; res[i]=[(t,[names[k] for k in s],m) for t,s,m in S]
        top=collections.Counter(x[1][0] for x in res[i])
        print(i,len(l),'miss',sum(x[2] for x in res[i])/len(l),'depth',sum(len(x[1]) for x in res[i])/len(l),top.most_common(6))
    pickle.dump(res,open(binf+'.st','wb'))
