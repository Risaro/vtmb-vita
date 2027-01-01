"""Compare native engine trials with production CPU46 at the same fixed spawn."""
import argparse
import json
from pathlib import Path
import re
import host
import pairs
import visual


def measure(bench,scene,label,candidate,baseline,clocks):
    folders = [bench/'runs'/name for name in (baseline,label)]
    a,b = [json.loads((d/'result.json').read_text()) for d in folders]
    if (a['build'] != baseline or b['build'] != label or
            any(r['scenario'] != scene or r['environment'] != 'vita3k' or
                r['start'] != 360 or r['end'] != 600 or not r['valid'] or not r['complete']
                or r['crash'] for r in (a,b))):
        raise ValueError('capture mismatch')
    for run,build in [(a,'cpu46'),(b,candidate)]:
        hashes={k:v for v,k in map(str.split,(bench/build/'artifacts.sha256').read_text().splitlines())}
        if run['eboot_sha256'] != hashes['eboot.bin']:
            raise ValueError('executable mismatch')
    if (folders[0]/'config.yml').read_bytes() != (folders[1]/'config.yml').read_bytes():
        raise ValueError('emulator setup mismatch')
    masks = [r['config'].pop('BL_ENGINE_TRIAL',None) for r in (a,b)]
    module_only = candidate in ('server46','edges46')
    if masks[0] is not None or (masks[1] is not None if module_only else masks[1] not in (1,2,3)):
        raise ValueError('invalid native modes')
    for key in ('BL_CACHE_SLOTS','BL_DIRECT_UNIFORMS','BL_RING_MB','BL_VS_REUSE'):
        if a['config'].get(key) != b['config'].get(key):
            raise ValueError('render settings changed')
    row = pairs.matching(a,b)
    if module_only:
        row['warmup_271_300'] = None
    else:
        text = (folders[1]/'log.txt').read_text(errors='replace')
        trials = re.findall(r'\[engine-trial\] mask (\d+) particle (\d+)/(\d+) model (\d+)/(\d+)',text)
        if len(trials)!=1 or int(trials[0][0])!=masks[1]:
            raise ValueError('missing or duplicate warmup counts')
        _,p,n,m,k = map(int,trials[0])
        if not (p<=n and m<=k):
            raise ValueError('invalid native counts')
        row['warmup_271_300'] = {'mask':masks[1],'particle':[p,n],'model':[m,k]}
        expected = p if scene=='BEACH' else m
    frames = [visual.regions(visual.samples(d/'screen.png')) for d in folders]
    row['visual'] = visual.inspect(frames[1],frames[0])
    row['host'] = [clocks.get(name) for name in (baseline,label)]
    row['memory'] = [{k:r['memory'].get(k) for k in ('newlib_peak_kib','cdram_pool_peak_kib',
                     'mapped_pool_peak_kib','scratch_peak_kib','oom_logged')} for r in (a,b)]
    reasons = list(row['workload_flags']) + row['visual']['flags'] + visual.inspect(frames[0])['flags']
    if not module_only and not expected:
        reasons.append('target path unused during warmup')
    if any(v['oom_logged'] for v in row['memory']):
        reasons.append('out of memory')
    if any(not v or not v['ac_throughout_samples'] or v['samples'] < 3 or
           (v['min_mhz'] or 0) < 2500 for v in row['host']):
        reasons.append('clock or power')
    row['rejected_for'] = reasons
    row['observed_ms_saved'] = a['frame_ms']-b['frame_ms']
    row['observed_time_reduction_pct'] = 100*row['observed_ms_saved']/a['frame_ms']
    row['meets_ten_percent_screen'] = not reasons and not row['regressions'] and row['observed_time_reduction_pct']>=10
    return row


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--bench',type=Path,default=Path('build/bench'))
    p.add_argument('--build',default='native46')
    p.add_argument('--out',type=Path)
    p.add_argument('--scenes',nargs='+',choices=['CITY','BEACH'],default=['BEACH','CITY'])
    args = p.parse_args()
    if args.out is None:
        args.out = Path('perf')/({'native46':'native-engine','edges46':'edges-engine',
                                  'server46':'server-engine'}[args.build]+'.json')
    log = [args.bench/'clocks46.tsv']+[args.bench/f'{args.build}_{s}_production.tsv' for s in args.scenes]
    clocks = host.summarize(log)
    results = [measure(args.bench,s,f'{args.build}_{s}_production',args.build,'traps46_'+s,clocks)
               for s in args.scenes]
    args.out.write_text(json.dumps(results,indent=2,allow_nan=False)+'\n')
    for r in results:
        print(r['scene'],r['warmup_271_300'],round(r['observed_ms_saved'],2),r['rejected_for'],r['regressions'])
    raise SystemExit(int(any(not r['meets_ten_percent_screen'] for r in results)))
