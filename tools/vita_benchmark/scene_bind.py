"""Expose selected engine callbacks to the native scene layer at link time.

Only symbol binding on disposable copies changes. Verify every loadable section
against CPU46 before linking. Never touch the original modules or generators.
"""
import hashlib
from pathlib import Path
import re
import subprocess as sp
import sys
import tempfile

CALLBACKS = {
    'engine': '200E7C30 200A6640 20078440 200CEB40 200CECB0 200CF760 2010E660 2001C150 200F7E40 200F62B0 200F9990 2010EE50 2010EEA0 2010E8C0 2010F080 2010EF60 200A8230 200A7DA0 2010EFB0 200E78F0 200A6990',
    'StudioRender': '2C004E10 2C01A600 2C01D9F0',
    'MaterialSystem': '10029C40',
}

def bind(source,dest,targets):
    symbols=sp.check_output(['arm-vita-eabi-objdump','-t',source],text=True)
    public=[]
    weak=[]
    for addr in targets.split():
        name='loc_'+addr
        rows=re.findall(r'^([0-9a-f]+) l\s+F (\.text[.\w]*)\s+[0-9a-f]+ \.hidden '+name+'$',symbols,re.M)
        if len(rows)!=1:
            raise ValueError('missing or ambiguous engine callback '+name)
        offset,section=rows[0]
        public+=['--globalize-symbol='+name,'--add-symbol=scene_original_'+addr+'='+section+':0x'+offset+',function,global']
        weak+=['--weaken-symbol='+name]
    with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
        tmp=Path(tmp)
        sp.run(['arm-vita-eabi-objcopy',*public,source,tmp/'alias.o'],check=True)
        sp.run(['arm-vita-eabi-objcopy',*weak,tmp/'alias.o',dest],check=True)
        def contents(obj):
            return sp.check_output(['arm-vita-eabi-objdump','-s',obj]).split(b'Contents of section ',1)[1]
        if contents(source)!=contents(dest):
            raise ValueError('section mismatch '+source.name)

def stage(folder):
    expected={Path(k):v for v,k in map(str.split,Path('build/bench/cpu46/modules.sha256').read_text().splitlines())}
    folder.mkdir(parents=True)
    for source in sorted(Path('build/guest46/vita').glob('*.o')):
        if source not in expected:
            continue
        if hashlib.sha256(source.read_bytes()).hexdigest()!=expected[source]:
            raise ValueError('CPU46 digest mismatch '+source.name)
        dest=folder/source.name
        if source.stem in CALLBACKS:
            bind(source,dest,CALLBACKS[source.stem])
        else:
            dest.symlink_to(source.resolve())
    if not all((folder/(name+'.o')).is_file() for name in CALLBACKS):
        raise ValueError('missing module')

if __name__=='__main__':
    stage(Path(sys.argv[1]))
