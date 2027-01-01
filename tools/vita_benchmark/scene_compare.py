"""Compare two complete scene diagnostics under the same runtime and camera settings."""
import argparse
import json
from pathlib import Path
import re
from scene_report import measure
from visual import samples, regions, inspect

def compare(scene, folders):
    runs=[]
    settings=[]
    images=[]
    for folder in folders:
        run=measure(folder/'log.txt',scene,'vita3k',360,600)
        if not run['valid']:
            raise ValueError(f"{folder.name} failed validation {run['issues']}")
        log=(folder/'log.txt').read_text(errors='replace')
        if '[input] camera 1' not in log.split('[bench] 360 ')[0]:
            raise ValueError('camera inactive at start')
        cfg=json.loads((folder/'result.json').read_text())['config']
        settings.append(({k:v for k,v in cfg.items() if k not in ('BL_SCENE_PATH','BL_DATA_DIR')},
                         (folder/'config.yml').read_bytes()))
        if 'scene_detail' in run:
            detail=run['scene_detail']
            if detail['mode']!={'observe':0,'verify':1,'reuse':2}[cfg['BL_SCENE_PATH']]:
                raise ValueError('unexpected scene setting')
            if detail['mode']==2 and not detail['cache']['pose_hits']:
                raise ValueError('no reuse coverage')
            if detail['mode']==1 and not detail['cache']['pose_checked']:
                raise ValueError('no verification coverage')
        images.append(regions(samples(folder/'screen.png')))
        runs.append(run)
    if settings[0]!=settings[1]:
        raise ValueError('configuration mismatch')
    a,b=runs
    visual=inspect(images[1],images[0])
    issues=visual['flags']+inspect(images[0])['flags']
    for key in ('draws','triangles'):
        if not a[key] or abs(b[key]/a[key]-1)>0.05:
            issues.append(key)
    if abs(b['architecture']['model_calls']/a['architecture']['model_calls']-1)>0.05:
        issues.append('model calls')
    saved=a['frame_ms']-b['frame_ms']
    return dict(eligible=False,environment='vita3k',scene=scene,visual=visual,issues=issues,
                saved_ms=None if issues else saved, reduction_pct=None if issues else saved*100/a['frame_ms'],
                runs=runs)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('scene',choices=['CITY','BEACH'])
    p.add_argument('labels',nargs=2)
    a=p.parse_args()
    if not all(re.fullmatch(r'[A-Za-z0-9_-]+',name) for name in a.labels):
        p.error('invalid run label')
    data=compare(a.scene,[Path('build/bench/runs')/name for name in a.labels])
    print(json.dumps(data,indent=2,allow_nan=False))
    raise SystemExit(int(bool(data['issues'])))
