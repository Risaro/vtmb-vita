"""Generate a diagnostic report from complete Vita3K captures. All timers are elapsed."""
import argparse
import json
from pathlib import Path
import re
import draws
import host
import models

FIELDS = {
    'phase60': ('last','samples','server_us','client_us','screen_us','rest_us'),
    'encode': ('frame','calls','draw_us'),
    'decode': ('frame','states','state_us','draws','draw_us','textures','image_us','meshes','buffer_us'),
    'drop': ('frame','calls'),
}


def window(text, tag, start=360, end=600):
    keys = FIELDS[tag]
    rows = []
    for line in text.splitlines():
        _, marker, payload = line.partition('[' + tag + ']')
        if not marker:
            continue
        match = re.fullmatch(' '.join(k + r'=(\d{1,20})' for k in keys), payload.strip())
        if not match:
            return None
        row = dict(zip(keys, map(int, match.groups())))
        frame = row.pop(keys[0]) + int(tag == 'phase60')
        if start < frame <= end:
            if frame != start+60*(len(rows)+1) or row.pop('samples',60) != 60:
                return None
            rows.append(row)
    if not rows or len(rows)*60 != end-start:
        return None
    return {k.replace('_us','_ms'):round(sum(row[k] for row in rows) /
            ((end-start)*(1000 if k.endswith('_us') else 1)), 5) for k in rows[0]}


def profile(text, mode):
    result = {key:window(text,key) for key in ('phase60','encode','decode')}
    result.update(gxm=draws.summarize(text), studio=models.summarize(text))
    for k,v in result.items():
        if v is None and k != 'phase60':
            raise ValueError(f'bad {k} window')
    if mode == 'no_draw_commands':
        result['drop'] = window(text,'drop')
        if (not result['drop'] or not result['drop']['calls'] or result['gxm']['draws']
                or result['encode']['calls'] or result['decode']['draws']):
            raise ValueError('draw isolation unconfirmed')
    elif '[drop]' in text:
        raise ValueError('unexpected drop')
    if '[studio-draws]' in text:
        import attribution
        result['studio_draws'] = attribution.summarize(text)
        if (not result['studio_draws'] or mode != 'no_draw_commands' and
                abs(result['studio_draws']['producer']-result['encode']['calls']) > 0.0001):
            raise ValueError('invalid draw attribution')
    return result


def capture(directory, clocks):
    r = json.loads((directory/'result.json').read_text())
    name = directory.name
    if (r['build'] != name or not r['valid'] or not r['complete'] or r['crash'] or
            r['start'] != 360 or r['end'] != 600 or r['environment'] != 'vita3k'):
        raise ValueError('incomplete or invalid run ' + name)
    data = {k:r[k] for k in ('scenario','mode','eboot_sha256','frame_ms','fps_avg','p95_ms',
        'p99_ms','worst_ms','triangles','draws','render_ms','present_ms','memory','subsystems')}
    data['host'] = clocks.get(name)
    data['power_screen'] = bool(data['host'] and data['host']['ac_throughout_samples']
        and data['host']['samples'] >= 3 and (data['host']['min_mhz'] or 0) >= 2500)
    if r['config'].get('BL_DRAW_PROFILE'):
        data.update(profile((directory/'log.txt').read_text(errors='replace'),r['mode']))
        if abs(data['gxm']['draws']-r['draws']) > 0.0001:
            raise ValueError('draw totals disagree')
    return data


def comparison(a,b):
    if a['scenario'] != b['scenario'] or a['eboot_sha256'] != b['eboot_sha256']:
        raise ValueError('different executable or scene')
    delta = a['frame_ms']-b['frame_ms']
    return dict(delta_ms=round(delta,4), percent=round(100*delta/a['frame_ms'],3),
                draw_delta=round(a['draws']-b['draws'],3), production_eligible=False,
                both_power_screened=a['power_screen'] and b['power_screen'])


def report(bench, names):
    files = [bench/(name+'.tsv') for name in names] + [bench/'clocks46.tsv',bench/'world48.tsv']
    clocks = host.summarize([p for p in files if p.exists()])
    runs = {n:capture(bench/'runs'/n,clocks) for n in names}
    comparisons = {}
    for n,r in runs.items():
        if r['mode'] in ('production','profile_scene'):
            continue
        for label,ref in runs.items():
            if (ref['mode'] in ('production','profile_scene') and ref['scenario']==r['scenario']
                    and ref['eboot_sha256']==r['eboot_sha256']):
                comparisons[label+' vs '+n] = comparison(ref,r)
                break
    groups = {}
    for scene in ('BEACH','CITY'):
        modes = {v['mode']:v for v in runs.values() if v['scenario']==scene and 'studio' in v
                 and v['power_screen'] and v['mode'] in ('no_static_props','no_entities')}
        if len(modes)!=2:
            continue
        base = next((v for v in runs.values() if v['scenario']==scene and v['mode']=='profile_scene'
                    and v['power_screen'] and v['eboot_sha256']==modes['no_static_props']['eboot_sha256']),None)
        if not base:
            continue
        def decompose(a,b):
            out = comparison(a,b)
            out['model_delta'] = a['studio']['calls']-b['studio']['calls']
            out['studio_delta_ms'] = round(a['studio']['guest_ms']-b['studio']['guest_ms'],4)
            out['draw_classes'] = {k:round(a['gxm'][k]-b['gxm'][k],3) for k in ('opaque','tested','blended')}
            return out
        groups[scene] = dict(static_toggle=decompose(base,modes['no_static_props']),
             remaining_entity_effects=decompose(modes['no_static_props'],modes['no_entities']))
    return dict(environment='vita3k',production_eligible=False,workload_differences=groups,
                unavailable_ms=['GPU execution','guest x87','guest flags','guest memory',
                                'exclusive BSP traversal','exclusive entity processing'],
                runs=runs, contrasts=comparisons)


def markdown(data):
    lines = ['# Vita3K diagnostics', '',
        'These workload changes and instrumented runs are excluded from production rankings.',
        'Times are elapsed milliseconds per frame over 240 frames. A dash means unavailable.',
        'The AC screen requires at least three mains samples and at least 2500 MHz at every sampled core. Brief throttling can escape detection.',
        '', '| Run | AC screen | Frame | p95 | Draws | Draw callbacks | Present |',
        '|---|---|---:|---:|---:|---:|---:|']
    for name,r in data['runs'].items():
        lines.append(f"| {name} | {r['power_screen']} | {r['frame_ms']:.2f} | {r['p95_ms']:.2f} | {r['draws']:.1f} | {r['render_ms']:.2f} | {r['present_ms']:.2f} |")
    lines += ['', '| Diagnostic contrast | Frame difference (ms) | Difference (%) | Draws removed |',
        '|---|---:|---:|---:|']
    for name,r in data['contrasts'].items():
        lines.append(f"| {name} | {r['delta_ms']:.2f} | {r['percent']:.2f} | {r['draw_delta']:.1f} |")
    lines += ['', '## Elapsed times within each thread', '',
        'Engine phases use frames 360–599 because Present precedes the end of screen processing. Queue and model counters use frames 361–600. DrawModel and command encoding overlap screen time and can overlap one another. The render thread runs concurrently. GXM time measures the API call inside the draw callback. Image and mesh timers cover change handlers. A zero mesh timer does not exclude geometry copies inside draws.',
        '', '| Run | Server | Client | Screen | Rest | DrawModel | Encode | State decode | Draw decode | GXM | Image | Mesh |',
        '|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|']
    for name,r in data['runs'].items():
        if 'studio' not in r:
            continue
        values = [(r['phase60'] or {}).get(k+'_ms') for k in ('server','client','screen','rest')]
        values += [r['studio']['guest_ms'],r['encode']['draw_ms'],r['decode']['state_ms'],
                   r['decode']['draw_ms'],r['gxm']['submit_ms'],r['decode']['image_ms'],r['decode']['buffer_ms']]
        lines.append('| '+name+' | '+' | '.join('-' if v is None else f'{v:.3f}' for v in values)+' |')
    lines += ['', 'The JSON includes nested compatibility counts. Each successive condition narrows the previous set. A matching pair still requires hazard and visibility checks. A model flag or sampler name alone cannot identify a Source pass.', '']
    for scene,parts in data['workload_differences'].items():
        lines += ['## '+scene+' draw differences','','The entity switch also suppresses static props. The second row therefore starts with static props already disabled. These differences include effects and workload interactions. They do not measure exclusive CPU time or runtime gains.', '',
                  '| Change | DrawModel | Draws | Opaque | Alpha test | Blended | Frame (ms) | DrawModel (ms) |',
                  '|---|---:|---:|---:|---:|---:|---:|---:|']
        for label,part in parts.items():
            c = part['draw_classes']
            lines.append(f"| {label} | {part['model_delta']:.1f} | {part['draw_delta']:.2f} | {c['opaque']:.2f} | {c['tested']:.2f} | {c['blended']:.2f} | {part['delta_ms']:.2f} | {part['studio_delta_ms']:.2f} |")
        lines.append('')
    for name,r in data['runs'].items():
        s = r.get('studio_draws')
        if not s:
            continue
        lines += ['## '+name+' producer attribution', '',
                  f"DrawModel issued {s['attributed']:.2f} of {s['producer']:.2f} producer draw entries per frame. The other {s['outside']:.2f} entries came from outside DrawModel. Replaying a captured HUD can add GXM draws without a new producer entry.",
                  '', 'The three most frequently submitted models in each 60-frame window were logged. Counts below are lower bounds.', '',
                  '| Model | Model calls/frame | Producer draws/frame |','|---|---:|---:|']
        for leader in s['leaders']:
            lines.append(f"| `{leader['name']}` | {leader['calls']:.2f} | {leader['draws']:.2f} |")
        lines.append('')
    return '\n'.join(lines)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('labels',nargs='+')
    p.add_argument('--bench',type=Path,default=Path('build/bench'))
    p.add_argument('--out',type=Path,default=Path('perf/breakdown'))
    a = p.parse_args()
    data = report(a.bench,a.labels)
    a.out.with_suffix('.json').write_text(json.dumps(data,indent=2)+'\n')
    a.out.with_suffix('.md').write_text(markdown(data))
