"""Measure sensitivity to the Dynarmic optimization switch in matched diagnostic captures."""
import argparse
import json
from pathlib import Path
import re
from architecture import windows
from report import summarize
from host import summarize as power


def measure(bench,labels,start,end):
    reports=[]
    configs=[]
    rejected=[]
    for label,flag in zip(labels,['true','false']):
        folder=bench/'runs'/label
        source=json.loads((folder/'result.json').read_text())
        incomplete = (not source['complete'] and source['issues']==['incomplete frame window']
                      and source.get('emulator_exit') is None and not source.get('crash') and end < source['end'])
        if (not source['valid'] and not incomplete) or source.get('cpu_opt')!=flag:
            raise ValueError(f'{label} invalid run or wrong setting')
        text=(folder/'log.txt').read_text(errors='replace')
        yml=(folder/'config.yml').read_text()
        if '[input] camera 1' not in text.split(f'[bench] {start} ')[0]:
            raise ValueError('camera not active at start')
        if f'cpu-opt: {flag}' not in yml or not any('CPU Optimisation state: '+flag in line
                for line in (folder/'emulator.log').open(errors='replace')):
            raise ValueError('CPU mode unconfirmed')
        configs.append((re.sub(r'^cpu-opt: .*$', '', yml, flags=re.M),source['config'],source['eboot_sha256']))
        r=summarize(text,'vita3k','BEACH',label,start,end)
        if not r['valid'] or not r['complete'] or 'sm_pier_1' not in r['maps'] or source['scenario']!='BEACH':
            raise ValueError('BEACH gameplay required')
        w=windows(text,start,end)
        samples=power([bench/(label+'.tsv')],start,end,unlabeled=label).get(label)
        if not samples or not samples['ac_throughout_samples'] or samples['samples']<3 or (samples['min_mhz'] or 0)<2500:
            rejected.append(label+' failed host clock or external power check')
        reports.append(dict(cpu_opt=flag,source_window_complete=source['complete'],source_issues=source['issues'],
                            host=samples,phase_ms=w['phase_ms'],model_ms=w['model_ms'],model_calls=w['model_calls'],
                       **{k:r[k] for k in ('frame_ms','fps_avg','fps_1pct_low','p95_ms','p99_ms','draws','triangles')}))
    if configs[0]!=configs[1]:
        raise ValueError('different workload or emulator settings')
    a,b=reports
    issues=[k for k in ('draws','triangles','model_calls') if abs(b[k]/a[k]-1)>0.05]
    rejected.extend('workload mismatch '+key for key in issues)
    return dict(environment='vita3k',backend='Dynarmic A32',eligible=False,workload_flags=issues,
                scene='BEACH',start=start,end=end,eboot=source['eboot_sha256'],runs=reports,
                rejected_for=rejected,accepted_pair=not rejected,
                observed_off_minus_on_ms=None if rejected else b['frame_ms']-a['frame_ms'],
                emulator_overhead_ms=None)


if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--start',type=int,default=360)
    p.add_argument('--end',type=int,default=480)
    p.add_argument('--on',default='hw46_jit_on')
    p.add_argument('--off',default='hw46_jit_off')
    p.add_argument('--out',type=Path,default=Path('perf/backend-pair.json'))
    args=p.parse_args()
    result=measure(Path('build/bench'),[args.on,args.off],args.start,args.end)
    args.out.write_text(json.dumps(result,indent=2,allow_nan=False)+'\n')
    print(result['observed_off_minus_on_ms'],result['rejected_for'])
    raise SystemExit(int(not result['accepted_pair']))
