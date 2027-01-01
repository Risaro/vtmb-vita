"""Bundle verified device experiments with separate scenario configs and symbols manifest."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile

BENCH=Path('build/bench')
NAMES={'device46':'CPU46','iterator46':'Iterator'}


def bundle(language,scene=None):
    suffix='_ru' if language=='RU' else ''
    mod='Unofficial_Patch'+suffix.upper()
    if scene and (not scene.isalnum() or not (BENCH/scene/'replay.json').is_file()):
        raise ValueError('verified scene build required')
    kind=scene or 'Architecture'
    output=BENCH/f'VTMB-{kind}-{language}.zip'
    entries={}
    hashes=[]
    builds={'device46':'CPU46',scene:'Scene'} if scene else NAMES
    for build,label in builds.items():
        folder=BENCH/build
        files={k:v for v,k in map(str.split,(folder/'artifacts.sha256').read_text().splitlines())}
        if build==scene:
            check=json.loads((folder/'replay.json').read_text())
            if check.get('passed') is not True or check.get('elf_sha256')!=files['vtmb.elf']:
                raise ValueError('ARM replay results missing for this build')
        name=f'vtmb{suffix}.vpk'
        for item in (name,'vtmb.elf','eboot.bin'):
            with (folder/item).open('rb') as f:
                if hashlib.file_digest(f,'sha256').hexdigest()!=files[item]:
                    raise ValueError(f'{build}/{item} digest mismatch')
        with zipfile.ZipFile(folder/name) as vpk:
            if hashlib.sha256(vpk.read('eboot.bin')).hexdigest()!=files['eboot.bin']:
                raise ValueError('unexpected eboot')
            ident=f'VTMB0046{(1 if build=="device46" else 5 if scene else 3)+int(bool(suffix))}'
            if ident.encode() not in vpk.read('sce_sys/param.sfo'):
                raise ValueError('unexpected benchmark title')
        key=f'{label}-{ident}.vpk'
        entries[key]=folder/name
        hashes.extend([f"{files[name]}  {key}",f"{files['eboot.bin']}  {label}/eboot.bin",
                       f"{files['vtmb.elf']}  {label}/vtmb.elf"])
    defaults=Path('perf/cpu46-gameos.txt').read_text().replace('BL_BENCH_MODE=production','BL_BENCH_MODE=architecture')
    for scenario,level in (('CITY','sm_hub_1'),('BEACH','sm_pier_1')):
        entries[f'{scenario}/config.txt']=defaults.rstrip()+f'\nBL_SKIP_INTRO=1\nBL_CMDLINE=-game {mod} -heapsize 24576 +map {level} +fps_max 240\n'
        if scene:
            config=entries.pop(f'{scenario}/config.txt')
            entries[f'{scenario}/CPU46/config.txt']=config
            for mode in ('observe','verify','reuse'):
                entries[f'{scenario}/{mode}/config.txt']=config+'BL_SCENE_PATH='+mode+'\n'
    if scene:
        entries['scene_cache.py']=Path('tools/vita_benchmark/scene_cache.py')
    entries['symbols.sha256']='\n'.join(hashes)+'\n'
    entries['README.md']=Path('perf/SCENE_DEVICE.md' if scene else 'perf/DEVICE.md')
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
    p=argparse.ArgumentParser()
    p.add_argument('--scene')
    args=p.parse_args()
    for lang in ('RU','EN'):
        bundle(lang,args.scene)
