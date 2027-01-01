"""Bundle verified device experiments with separate scenario configs and symbols manifest."""
import hashlib
from pathlib import Path
import zipfile

BENCH=Path('build/bench')
NAMES={'device46':'CPU46','iterator46':'Iterator'}


def bundle(language):
    suffix='_ru' if language=='RU' else ''
    mod='Unofficial_Patch'+suffix.upper()
    output=BENCH/f'VTMB-Architecture-{language}.zip'
    entries={}
    hashes=[]
    for build,label in NAMES.items():
        folder=BENCH/build
        files={k:v for v,k in map(str.split,(folder/'artifacts.sha256').read_text().splitlines())}
        name=f'vtmb{suffix}.vpk'
        for item in (name,'vtmb.elf','eboot.bin'):
            with (folder/item).open('rb') as f:
                if hashlib.file_digest(f,'sha256').hexdigest()!=files[item]:
                    raise ValueError(f'{build}/{item} digest mismatch')
        with zipfile.ZipFile(folder/name) as vpk:
            if hashlib.sha256(vpk.read('eboot.bin')).hexdigest()!=files['eboot.bin']:
                raise ValueError('unexpected eboot')
            ident=f'VTMB0046{(1 if build=="device46" else 3)+int(bool(suffix))}'
            if ident.encode() not in vpk.read('sce_sys/param.sfo'):
                raise ValueError('unexpected benchmark title')
        key=f'{label}-{ident}.vpk'
        entries[key]=folder/name
        hashes.extend([f"{files[name]}  {key}",f"{files['eboot.bin']}  {label}/eboot.bin",
                       f"{files['vtmb.elf']}  {label}/vtmb.elf"])
    defaults=Path('perf/cpu46-gameos.txt').read_text().replace('BL_BENCH_MODE=production','BL_BENCH_MODE=architecture')
    for scenario,level in (('CITY','sm_hub_1'),('BEACH','sm_pier_1')):
        entries[f'{scenario}/config.txt']=defaults.rstrip()+f'\nBL_SKIP_INTRO=1\nBL_CMDLINE=-game {mod} -heapsize 24576 +map {level} +fps_max 240\n'
    entries['symbols.sha256']='\n'.join(hashes)+'\n'
    entries['README.md']=Path('perf/DEVICE.md')
    with zipfile.ZipFile(output,'x') as out:
        for key,value in entries.items():
            if isinstance(value,Path):
                out.write(value,key)
            else:
                out.writestr(key,value)
    with zipfile.ZipFile(output) as out:
        if out.testzip() is not None:
            raise ValueError('damaged ZIP')
    print(output)


if __name__=='__main__':
    for lang in ('RU','EN'):
        bundle(lang)
