"""Read CPU46 GameOS window counters. Require explicit provenance and complete aligned samples."""
import argparse
import json
from pathlib import Path
import re
from report import summarize, markdown

FIELDS = ('input','server','client','screen','audio','tail')


def windows(text,start,end):
    if start < 60 or start % 60 or end <= start or end % 60:
        raise ValueError('select whole 60-frame windows after warmup')
    frames = list(range(start+60,end+1,60))
    phases = re.findall(r'^\[arch\] last=(\d+) n=(\d+) invalid=(\d+) '+
                        ' '.join(k+r'=(\d+)' for k in FIELDS)+r'$',text,re.M)
    rows = [list(map(int,r)) for r in phases if start <= int(r[0]) < end]
    if [r[0]+1 for r in rows]!=frames or any(r[1:3]!=[60,0] for r in rows):
        raise ValueError('missing or invalid engine clocks')
    ms = {k:sum(r[i+3] for r in rows)/(end-start)/1000 for i,k in enumerate(FIELDS)}
    models = [list(map(int,r)) for r in re.findall(
        r'^\[arch-model\] last=(\d+) frames=(\d+) calls=(\d+) us=(\d+)$',text,re.M)
        if start<int(r[0])<=end]
    if [r[0] for r in models]!=frames or any(r[1]!=4 for r in models):
        raise ValueError('missing sampled model window')
    power = [list(map(int,r)) for r in re.findall(
        r'^\[arch-power\] (\d+) arm=(-?\d+) gpu=(-?\d+) bus=(-?\d+) ac=(-?\d+) battery=(-?\d+)$',text,re.M)
        if start<=int(r[0])<=end]
    threads = {}
    for lane in ('game','render'):
        ts = re.findall(r'^\[arch-thread\] '+lane+r' (\d+) rc=(-?\d+) clocks=(\d+) mask=([0-9a-f]+) cpu=(-?\d+) switches=(\d+)$',text,re.M)
        ts = [r for r in ts if start<=int(r[0])<=end]
        valid = ([int(r[0]) for r in ts]==[start]+frames and all(r[1]=='0' for r in ts) and
                 all(int(a[2])<int(b[2]) for a,b in zip(ts,ts[1:])))
        threads[lane] = dict(raw_clock_delta=int(ts[-1][2])-int(ts[0][2]) if valid else None,
                            masks=sorted({r[3] for r in ts if r[1]=='0'}),cpu_ms=None)
    issues=[]
    if [r[0] for r in power]!=[start]+frames or any(min(r[1:4])<=0 for r in power):
        issues.append('clock samples unavailable')
    if len({tuple(r[1:4]) for r in power})>1:
        issues.append('clock frequencies changed')
    if not power or any(r[4]!=1 for r in power):
        issues.append('external power unconfirmed')
    samples = sum(r[1] for r in models)
    return dict(phase_frames=[start,end-1],phase_ms=ms,phase_sum_ms=sum(ms.values()),
                model_sample_frames=samples,model_ms=sum(r[3] for r in models)/1000/samples,
                model_calls=sum(r[2] for r in models)/samples,threads=threads,
                power=[dict(zip(('frame','arm_mhz','gpu_mhz','bus_mhz','ac','battery_pct'),r)) for r in power],
                power_issues=issues)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('log',type=Path)
    p.add_argument('scene',choices=['CITY','BEACH'])
    p.add_argument('--environment',choices=['hardware','vita3k'],required=True)
    p.add_argument('--start',type=int,default=360)
    p.add_argument('--end',type=int,default=600)
    p.add_argument('--out',required=True,type=Path)
    a=p.parse_args()
    text=a.log.read_text(errors='replace')
    variants=re.findall(r'^\[arch-build\] (cpu46|iterator|scene) ',text,re.M)
    if len(variants)!=1:
        p.error('architecture build not identified')
    if a.environment=='hardware' and ('[gameos] active' not in text or 'BL_VITA_USER_MB=' in text or
                                      '[config] BL_GAMEOS=0' in text):
        p.error('physical GameOS capture required')
    details=windows(text,a.start,a.end)
    details['variant']=variants[0]
    result=summarize(text,a.environment,a.scene,a.out.name,a.start,a.end)
    if not result['maps'] or result['maps'][-1]!={'CITY':'sm_hub_1','BEACH':'sm_pier_1'}[a.scene]:
        result['issues'].append('wrong scene')
    if a.environment=='hardware':
        result['issues'].extend(details['power_issues'])
    result.update(architecture=details,eligible=False,valid=result['valid'] and not result['issues'])
    a.out.parent.mkdir(parents=True,exist_ok=True)
    a.out.with_suffix('.json').write_text(json.dumps(result,indent=2,allow_nan=False)+'\n')
    lines=[markdown(result),'','## Engine phases','', '| Scope | ms/frame |','|---|---:|']
    lines.extend(f'| {k} | {v:.3f} |' for k,v in details['phase_ms'].items())
    lines.extend(['',f"DrawModel averaged {details['model_ms']:.3f} ms on {details['model_sample_frames']} sampled frames within screen time.",
                  'Engine timers cover the preceding frame at Present. Render work overlaps simulation. Thread clock units and GPU execution time are unverified.'])
    a.out.with_suffix('.md').write_text('\n'.join(lines)+'\n')
    print(result['valid'],result['issues'],result['frame_ms'],details['phase_ms'],details['model_ms'])
    return int(not result['valid'])


if __name__=='__main__':
    raise SystemExit(main())
