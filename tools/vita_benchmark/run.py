#!/usr/bin/env python3
"""Launch a VTMB00001 eboot under a disposable copy of a configured Vita3K home."""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import time

from report import summarize, markdown
from spawn import fixture
import rain

ROOT = Path(__file__).resolve().parents[2]
BENCH = ROOT / 'build/bench'
BOX = BENCH / 'sandbox'
SCENES = dict(CITY='sm_hub_1', BEACH='sm_pier_1', MENU='', EMPTY_SCENE='sm_pier_1',
              HIGH_OBJECT_DENSITY='sm_hub_1', HIGH_OVERDRAW='sm_pier_1',
              STREAMING_TRANSITION='sm_hub_1')
MODES = {
    **dict.fromkeys(rain.MODES, ''),
    **dict.fromkeys(rain.PACKED, ''),
    'particle_half': '', 'no_gxm_draws': '',
    'call_tree': '', 'profile_scene': '', 'no_draw_commands': '',
    'no_static_props': '+r_drawstaticprops 0', 'no_entities': '+r_drawentities 0',
    'no_precipitation': '+particles_enable_precipitation 0',
    'production': '', 'no_render': '+r_norefresh 1', 'paused': '+setpause',
    'world': '+r_drawentities 0 +r_drawstaticprops 0 +r_DrawDetailProps 0',
    'static': '+r_drawworld 0 +r_drawentities 0 +r_drawstaticprops 1',
    'dynamic': '+r_drawworld 0 +r_drawstaticprops 0 +r_DrawDetailProps 0',
    'unlit': '+mat_fullbright 1', 'no_shadows': '+r_shadows 0 +cl_v_shadows 0',
    'no_water': '+mat_drawwater 0 +r_drawwatersurface 0', 'reduced': ''
}
SIZES = ('960x544','720x408','576x328','480x272')
TITLE = 'VTMB00001'
DATA = 'profile/ux0/data/vtmb'
MOD = 'profile/ux0/vtmb/Unofficial_Patch_RU'


def setup(seed):
    if not BOX.exists():
        if not (seed/MOD/'maps/sm_hub_1.bsp').is_file():
            raise ValueError('seed requires a staged VTMB game and Unofficial_Patch_RU')
        BOX.mkdir(parents=True)
        for folder in ('home', 'profile'):
            sp.run(['cp','-a','--reflink=auto', seed/folder, BOX], check=True)
        cfg = BOX/'home/.config/Vita3K/config.yml'
        cfg.write_text(re.sub(r'^pref-path: .*$', 'pref-path: '+str(BOX/'profile'),
                              cfg.read_text(), flags=re.M))
        (BOX/'.seed').write_text(str(seed))
    if (BOX/'.seed').read_text() != str(seed):
        raise ValueError('wrong sandbox seed')
    cfg = BOX/'home/.config/Vita3K/config.yml'
    if 'pref-path: '+str(BOX/'profile') not in cfg.read_text().splitlines():
        raise ValueError('unexpected pref-path')
    for target in (BOX/DATA, BOX/MOD, BOX/'profile/ux0/app'/TITLE):
        if not target.resolve().is_relative_to(BOX):
            raise ValueError('sandbox link escapes profile')
    return cfg


def configure(a, directory):
    scene, mode = a.scene, a.mode
    name = SCENES[scene]
    if name:
        for m in ([name,'sm_pier_1'] if scene == 'STREAMING_TRANSITION' else [name]):
            source = a.seed/MOD/'maps'/(m+'.bsp')
            dst = BOX/MOD/'maps'/source.name
            data = fixture(source.read_bytes(), scene)
            dst.unlink(missing_ok=True)
            dst.write_bytes(data)
            if getattr(a,'scene_path',None) in ('verify','reuse'):
                from scene_cache import build_cache
                (BOX/DATA/(m+'.vsc')).write_bytes(build_cache(data))
            shutil.copystat(source,dst)
            for ext in ('.ain','.loc'):
                graph = source.parent/'graphs'/(m+ext)
                dest = dst.parent/'graphs'/graph.name
                dest.unlink(missing_ok=True)
                if graph.exists():
                    shutil.copy2(graph,dest)
    flags = dict(BL_GAMEOS=0, BL_GXM=1, BL_SKIP_INTRO=1, BL_FRAME_STATS=1, BL_BENCH=1, BL_BENCH_MODE=mode,
                 BL_GAME_MOD='Unofficial_Patch_RU', BL_FONT_CODEPAGE=1251,
                 BL_BULK_WORKERS=1, BL_ASYNC_IMAGES=1, BL_RENDER_STREAMS=0,
                 BL_MESH_WORKERS=0, BL_RENDER_BATCH=16, BL_VITA_USER_MB=251,
                 BL_DATA_DIR='ux0:data/vtmb/test_'+directory.name)
    if getattr(a,'engine_trial',None) is not None:
        flags.update(BL_ENGINE_TRIAL=a.engine_trial)
    if a.preset:
        flags.update(BL_PRESET=a.preset)
    else:
        flags.update(BL_DYNAMIC_LIGHTS=0, BL_SHADOW_LEVEL=1)
    if mode in ('profile_scene','no_draw_commands','no_static_props','no_entities'):
        flags.update(BL_DRAW_PROFILE=1, BL_STUDIO_STATS=2)
    if mode == 'particle_half':
        flags.update(BL_PARTICLE_SCALE='0.5')
    if a.size or mode == 'reduced':
        flags.update(BL_INTERNAL_RES=a.size or '480x272')
    if a.ring:
        flags.update(BL_RING_MB=a.ring)
    if a.reuse:
        flags.update(BL_VS_REUSE=1)
    if a.batch:
        flags.update(BL_BUFFER_BATCH=1)
    if a.cache_slots:
        flags.update(BL_CACHE_SLOTS=a.cache_slots)
    if a.direct_uniforms:
        flags.update(BL_DIRECT_UNIFORMS=1)
    if a.specialize:
        flags.update(BL_GXM_SPECIALIZE=1)
    if a.profile:
        flags.update(BL_PROF=1, BL_PROF_SECS=6, BL_BENCH_MODE='profile')
    if a.stats:
        flags.update(BL_D3D_STATS=1)
    extra = MODES[mode]
    if scene == 'EMPTY_SCENE':
        extra += ' +r_drawworld 0 +r_drawentities 0 +r_drawstaticprops 0 +cl_drawhud 0 +r_DrawDisp 0'
    if scene == 'HIGH_OVERDRAW':
        extra += ' +r_drawtranslucentworld 1 +r_drawtranslucentrenderables 1 +r_drawwatersurface 1'
        flags.update(BL_SHADOW_LEVEL=3, BL_DYNAMIC_LIGHTS=1)
    if scene == 'STREAMING_TRANSITION':
        cfg = BOX/MOD/'cfg/vtmb_bench.cfg'
        cfg.unlink(missing_ok=True)
        cfg.write_text('wait\n'*120 + 'changelevel sm_pier_1\n')
        extra += ' +exec vtmb_bench.cfg'
    cmd = '-game Unofficial_Patch_RU -heapsize 24576'
    if name:
        cmd += ' +map '+name
    if extra:
        cmd += ' +sv_cheats 1 '+extra.strip()
    flags['BL_CMDLINE'] = cmd + f' +fps_max {a.cap}'
    if getattr(a,'architecture',False):
        flags.update(BL_DATA_DIR='ux0:data/vtmb/arch46/data', BL_BENCH_MODE='architecture')
    if getattr(a,'scene_path',None) and a.scene_path != 'control':
        flags.update(BL_SCENE_PATH=a.scene_path,BL_DATA_DIR='ux0:data/vtmb/scene46/data')
    conf = ''.join(f'{k}={v}\n' for k,v in flags.items())
    (directory/'config.txt').write_text(conf)
    dst = BOX/DATA/'config.txt'
    dst.unlink(missing_ok=True)
    dst.write_text(conf)
    return flags


def configuration_errors(flags, text):
    errors = []
    preset = flags.get('BL_PRESET')
    size = flags.get('BL_INTERNAL_RES') or {
        'PERFORMANCE':'480x272', 'BALANCED':'720x408', 'QUALITY':'960x544'
    }.get(preset)
    ring = flags.get('BL_RING_MB') or (3 if preset == 'PERFORMANCE' else None)
    if 'BL_ENGINE_TRIAL' in flags:
        mask = flags['BL_ENGINE_TRIAL']
        match = re.search(r'\[engine-trial\] mask (\d+) particle (\d+)/(\d+) model (\d+)/(\d+)',text)
        if not match or int(match[1]) != mask:
            errors.append('native engine mode unconfirmed')
        else:
            for i,kind in enumerate(('particle','model')):
                hits,total = map(int,(match[2+i*2],match[3+i*2]))
                if hits>total or (not (mask & (1<<i)) and total):
                    errors.append(kind+' invalid native counters')
    if flags.get('BL_BENCH_MODE')=='call_tree' and '[tree-fn]' not in text:
        errors.append('tree sampler unavailable')
    if flags.get('BL_DRAW_PROFILE') and not all(s in text for s in ('[encode]', '[decode]', '[drawprofile]', '[studio-window]')):
        errors.append('frame breakdown unavailable')
    if flags.get("BL_PARTICLE_SCALE") and not re.search(
            r'^boot: game .*command line ".*\+particle_scale 0\.5(?: |")',text,re.M):
        errors.append("particle scale command absent")
    slots = flags.get('BL_CACHE_SLOTS')
    if slots and f' slots {slots} checks ' not in text:
        errors.append('model cache configuration unconfirmed')
    if flags.get('BL_DIRECT_UNIFORMS') and '[uniform] avoided ' not in text:
        errors.append('direct constant upload diagnostics absent')
    if size and 'internal '+size not in text:
        errors.append('resolution unconfirmed')
    if ring and f'[gxm] scratch {6//int(ring)} x {int(ring)*1024} KiB' not in text:
        errors.append('scratch layout unconfirmed')
    return errors


def emulator_warnings(directory):
    path = directory / 'emulator.log'
    if not path.exists():
        return None
    with path.open('rb') as stream:
        return sum(b'Unhandled SIGSEGV' in line for line in stream)


def blocked():
    guard=json.loads(Path(os.environ['VTMB_BENCH_GUARD']).read_text())
    return guard['complete'] or guard['errors'] or guard['conflicts']


def launch(a, out):
    exe = shutil.which(a.vita3k)
    if not exe:
        raise ValueError('Vita3K executable missing')
    home = (out if a.cpu_opt else BOX)/'home'
    env = dict(os.environ, HOME=str(home), XDG_CONFIG_HOME=str(home/'.config'),
               XDG_CACHE_HOME=str(home/'.cache'), XDG_DATA_HOME=str(home/'.local/share'),
               SDL_AUDIO_DRIVER='dummy', SDL_AUDIODRIVER='dummy')
    x = None
    log = BOX/DATA/'log.txt'
    log.unlink(missing_ok=True)
    try:
        if a.xvfb:
            env.pop('WAYLAND_DISPLAY',None)
            env.update(DISPLAY=a.display, XAUTHORITY=str(out/'auth'), SDL_VIDEODRIVER='x11',
                       SDL_VIDEO_DRIVER='x11', XDG_SESSION_TYPE='x11')
            (out/'auth').touch(mode=0o600)
            sp.run(['xauth','add',a.display,'.',os.urandom(16).hex()],env=env,check=True)
            x = sp.Popen([a.xvfb,a.display,'-auth',out/'auth','-screen','0','1024x600x24','-nolisten','tcp'],env=env)
            time.sleep(1)
            if x.poll() is not None:
                raise RuntimeError('Xvfb failed')
        with (out/'emulator.log').open('wb') as stream:
            p = sp.Popen([exe,'--frontend','sdl','-r',TITLE,'-l','2' if a.cpu_opt else '3'],env=env,
                         cwd=BOX,stdout=stream,stderr=sp.STDOUT)
            deadline = time.monotonic()+a.timeout
            try:
                while p.poll() is None and time.monotonic() < deadline:
                    time.sleep(.25)
                    if a.scene_path and blocked():
                        print('Stopping scene capture after compiler contention',flush=True)
                        break
                    if log.exists():
                        text = log.read_text(errors='replace')
                        if f'[gxm] frame {a.end}:' in text or '[crash]' in text:
                            if x and shutil.which('magick'):
                                sp.run(['magick','import','-window','root',out/'screen.png'],env=env,timeout=10)
                            break
            finally:
                rc = p.poll()
                if rc is None:
                    p.terminate()
                    try:
                        p.wait(timeout=3)
                    except sp.TimeoutExpired:
                        p.kill()
                        p.wait()
    finally:
        if x:
            x.terminate()
            x.wait()
        for filename in ('log.txt','stderr.txt'):
            if (BOX/DATA/filename).is_file():
                shutil.copyfile(BOX/DATA/filename,out/filename)
    return rc


def main():
    global BOX, DATA
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('eboot',type=Path)
    parser.add_argument('scene',choices=SCENES)
    parser.add_argument('label')
    parser.add_argument('--seed',type=Path,default=ROOT/'build/emulator/isolated')
    parser.add_argument('--mode',choices=MODES,default='production')
    parser.add_argument('--cpu-opt',choices=['true','false'])
    parser.add_argument('--architecture', action='store_true')
    parser.add_argument('--scene-path',choices=['control','observe','verify','reuse'])
    parser.add_argument('--preset',choices=['PERFORMANCE','BALANCED','QUALITY'])
    parser.add_argument('--size',choices=SIZES)
    parser.add_argument('--cache-slots',type=int,choices=[64,512])
    parser.add_argument('--ring',choices=[2,3],type=int)
    parser.add_argument('--engine-trial',type=int,choices=range(4))
    for option in ('reuse','batch','stats','specialize','profile','direct-uniforms'):
        parser.add_argument('--'+option,action='store_true')
    parser.add_argument('--cap',type=int,default=240)
    parser.add_argument('--vita3k',default='vita3k')
    parser.add_argument('--xvfb',default=shutil.which('Xvfb'))
    parser.add_argument('--display',default=':96')
    parser.add_argument('--start',type=int,default=360)
    parser.add_argument('--end',type=int,default=600)
    parser.add_argument('--timeout',type=int,default=360)
    a = parser.parse_args()
    if a.mode in ('no_gxm_draws','no_draw_commands') and (a.profile or a.start < 300 or a.start%60 or a.scene not in ('CITY','BEACH')):
        parser.error('Draw isolation requires CITY or BEACH and full 60-frame windows after frame 300')
    if a.mode == 'call_tree' and (a.profile or a.start != 360 or a.end != 600 or a.scene not in ('CITY','BEACH')):
        parser.error('Call tree requires CITY or BEACH with default frame window')
    if not re.fullmatch('[a-zA-Z0-9_-]{1,48}',a.label) or not 1<=a.start<a.end or a.end%60:
        parser.error('use a short alphanumeric label and end on a 60-frame boundary')
    if a.mode in rain.PACKED:
        if a.scene!='BEACH' or a.profile:
            parser.error('packed rain diagnostics require BEACH without profiling')
        BOX=BENCH/('sandbox-'+a.mode)
        if BOX.is_symlink():
            parser.error('unexpected diagnostic sandbox link')
    if a.scene_path:
        if not a.architecture or a.mode != 'production' or a.scene not in ('CITY','BEACH'):
            parser.error('scene tests require architecture CITY or BEACH')
        if not os.getenv('VTMB_BENCH_GUARD') or blocked():
            parser.error('run via scene_run.sh under the shared lock')
        BOX=BENCH/'sandbox-scene46'
        if BOX.is_symlink():
            parser.error('unexpected scene sandbox link')
    if a.architecture:
        DATA += '/scene46' if a.scene_path and a.scene_path!='control' else '/arch46'
    a.seed=a.seed.resolve()
    out=BENCH/'runs'/a.label
    out.mkdir(parents=True)
    with (BENCH/'.lock').open('w') as lock:
        fcntl.flock(lock,fcntl.LOCK_EX)
        fresh=not BOX.exists()
        cfg=setup(a.seed)
        if a.architecture:
            root=BOX/DATA
            if root.exists():
                raise ValueError('archive the previous architecture sandbox first')
            root.mkdir()

        if a.mode in rain.PACKED:
            rain.packed_fixture(a.seed,BOX,MOD,out,a.mode,fresh)
        if a.cpu_opt:
            shutil.copytree(BOX/'home',out/'home')
            cfg=out/'home/.config/Vita3K/config.yml'
            config,n=re.subn(r'^cpu-opt: (true|false)$','cpu-opt: '+a.cpu_opt,cfg.read_text(),flags=re.M)
            if n!=1:
                raise ValueError('CPU optimization key missing or duplicated')
            cfg.write_text(config)
        shutil.copyfile(cfg,out/'config.yml')
        target=BOX/'profile/ux0/app'/TITLE/'eboot.bin'
        target.unlink(missing_ok=True)
        shutil.copyfile(a.eboot,target)
        digest=hashlib.sha256(target.read_bytes()).hexdigest()
        flags=configure(a,out)
        with rain.fixture(BOX, MOD, out, a.mode):
            rc=launch(a,out)
        if a.architecture:
            (BOX/DATA).rename(out/'arch46')
    text=(out/'log.txt').read_text(errors='replace') if (out/'log.txt').exists() else ''
    result=summarize(text,'vita3k',a.scene,a.label,a.start,a.end)
    result.update(mode=flags["BL_BENCH_MODE"],config=flags,eboot_sha256=digest,emulator_exit=rc,
                  eligible=result['eligible'] and not a.profile and a.mode=='production')
    if rc is not None:
        result.update(valid=False,crash=rc!=0)
        result['issues'].append('Vita3K exited before stop')
    if SCENES[a.scene] and SCENES[a.scene] not in result['maps']:
        result['issues'].append('requested map absent')
    if a.scene=='STREAMING_TRANSITION' and 'sm_pier_1' not in result['maps']:
        result['issues'].append('transition absent')
    result['issues'].extend(configuration_errors(flags, text))
    if a.architecture:
        result['eligible']=False
        if '[arch-build]' not in text or '[arch] last=' not in text:
            result['issues'].append('missing architecture samples')
    if a.cpu_opt:
        result['eligible']=False
        result['cpu_opt']=a.cpu_opt
        if not any('CPU Optimisation state: '+a.cpu_opt in line for line in
                   (out/'emulator.log').open(errors='replace')):
            result['issues'].append('Dynarmic setting unconfirmed')
    result['emulator_sigsegv_lines'] = emulator_warnings(out)
    if result['issues']:
        result['valid']=False
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    (out/'result.md').write_text(markdown(result))
    print(out, result['fps_avg'],result['issues'],flush=True)
    return int(not result['valid'])


if __name__=='__main__':
    raise SystemExit(main())
