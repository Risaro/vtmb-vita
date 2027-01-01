import struct,sys
class PE:
    def __init__(s,f):
        s.d=d=open(f,'rb').read(); e=struct.unpack_from('<I',d,0x3c)[0]; n=struct.unpack_from('<H',d,e+6)[0]; o=struct.unpack_from('<H',d,e+20)[0]
        s.base=struct.unpack_from('<I',d,e+52)[0]; s.sec=[struct.unpack_from('<8sIIII',d,e+24+o+40*i) for i in range(n)]
    def off(s,a):
        r=a-s.base
        for n,vs,va,rs,ro in s.sec:
            if va<=r<va+rs: return ro+r-va
    def u(s,a): 
        o=s.off(a); return None if o is None else struct.unpack_from('<I',s.d,o)[0]
    def find(s,v):
        p=struct.pack('<I',v); i=-1; out=[]
        while (i:=s.d.find(p,i+1))>=0:
            for n,vs,va,rs,ro in s.sec:
                if ro<=i<ro+rs: out.append((n.strip(b'\0').decode(),hex(s.base+va+i-ro)))
        return out
