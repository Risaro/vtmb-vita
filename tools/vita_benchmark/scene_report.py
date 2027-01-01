"""Read nested scene timings on the game thread. No inference of GPU duration."""
import argparse
import json
from pathlib import Path
import re
from architecture import windows
from report import summarize
from host import summarize as power

NAMES='view stage static model studio passes mesh material particles effects visibility transform draw server gameframe server_child world_list world_draw brush vis_setup lights translucent bones shadow'.split()
PATTERN=re.compile(r'^\[scene\] (\d+) (\w+) n=(\d+) calls=(\d+) us=(\d+) self=(\d+) static=(\d+) server=(\d+)$',re.M)
CACHE=re.compile(r'^\[scene-cache\] (\d+) map=(\d+) instances=(\d+) found=(\d+) static_draws=(\d+) studio_draws=(\d+) box=(\d+)/(\d+)/(\d+) pose=(\d+)/(\d+)/(\d+) mismatch=(\d+) disabled=(\d+) invalid=(\d+)$',re.M)
COUNTERS='instances found static_draws studio_draws box_hits box_checked box_fallback pose_hits pose_checked pose_fallback mismatches disabled invalid'.split()


def scopes(log, start, end):
    frames=list(range(start+60,end+1,60))
    if not frames or start%60 or end%60:
        raise ValueError('incomplete scene windows')
    buckets={k:[] for k in NAMES}
    for frame,scope,*values in PATTERN.findall(log):
        if start<int(frame)<=end:
            buckets[scope].append((int(frame),*map(int,values)))
    data={}
    for name,rows in buckets.items():
        if [r[0] for r in rows]!=frames or any(r[1]!=4 or r[4]>r[3] or r[5]+r[6]>r[4] for r in rows):
            raise ValueError('invalid scope '+name)
        n=sum(r[1] for r in rows)
        data[name]=dict(calls=sum(r[2] for r in rows)/n,**{key:sum(r[i] for r in rows)/n/1000 for i,key in
                        enumerate(('inclusive_ms','exclusive_ms','in_static_ms','in_server_ms'),3)})
    counters=[list(map(int,r)) for r in CACHE.findall(log) if start<int(r[0])<=end]
    if [r[0] for r in counters]!=frames or len({r[1] for r in counters})!=1:
        raise ValueError('missing window or map changed')
    cache={key:sum(r[i] for r in counters) for i,key in enumerate(COUNTERS,2)}
    init=re.findall(r'^\[scene-init\] mode=(\d+) props=(\d+)$',log,re.M)
    if len(init)!=1:
        raise ValueError('unidentified build mode')
    return dict(sample_frames=n,mode=int(init[0][0]),index_size=int(init[0][1]),cache=cache,scopes=data)


def measure(log,scene,env,start,end):
    text=log.read_text(errors='replace')
    r=summarize(text,env,scene,log.parent.name,start,end)
    r['eligible']=False
    a=windows(text,start,end)
    r.update(architecture=a)
    if env=='hardware':
        if '[gameos] active' not in text or 'BL_VITA_USER_MB=' in text or '[config] BL_GAMEOS=0' in text:
            raise ValueError('GameOS required')
        r['issues'].extend(a['power_issues'])
    else:
        bench=log.parents[2]
        guard=json.loads((bench/(log.parent.name+'.lock.json')).read_text())
        if not guard['valid'] or not guard['complete'] or guard['lock']!='/tmp/vtmb-vita-benchmark.lock':
            r['issues'].append('benchmark lock or build contention')
        source=json.loads((log.parent/'result.json').read_text())
        if not source['valid'] or source['scenario']!=scene or source['cpu_opt']!='true':
            r['issues'].append('invalid emulator run')
        r['eboot']=source['eboot_sha256']
        host=power([bench/(log.parent.name+'.tsv')],start,end,unlabeled=log.parent.name).get(log.parent.name,{})
        r['host']=host
        if not host.get('ac_throughout_samples') or host.get('samples',0)<3 or (host.get('min_mhz') or 0)<2500:
            r['issues'].append('host power or clocks')
    if not r['maps'] or r['maps'][-1]!={'CITY':'sm_hub_1','BEACH':'sm_pier_1'}[scene]:
        r['issues'].append('wrong scene')
    if '[arch-build] scene ' in text:
        detail=scopes(text,start,end)
        r['scene_detail']=detail
        if any(detail['cache'][k] for k in ('mismatches','disabled','invalid')):
            r['issues'].append('scene cache or timing failure')
        if not detail['scopes']['static']['calls'] or not detail['scopes']['studio']['calls']:
            r['issues'].append('scene hooks missing')
        if detail['mode'] and not detail['cache']['found']:
            r['issues'].append('no static prop matches')
    elif '[arch-build] cpu46 ' not in text:
        raise ValueError('unknown control')
    r['valid']=r['valid'] and not r['issues']
    return r


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('log',type=Path)
    p.add_argument('scene',choices=('CITY','BEACH'))
    p.add_argument('--environment',choices=('hardware','vita3k'),required=True)
    p.add_argument('--start',type=int,default=360)
    p.add_argument('--end',type=int,default=600)
    a=p.parse_args()
    result=measure(a.log,a.scene,a.environment,a.start,a.end)
    print(json.dumps(result,indent=2,allow_nan=False))
    raise SystemExit(int(not result['valid']))
