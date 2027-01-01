"""Summarize sampled stacks with their own time scale and coverage."""
from pathlib import Path
import argparse
import hashlib
import json
import re
import statistics
import host
import tree


def sampled_run(bench, build, label):
    run = bench/'runs'/label
    raw = json.loads((run/'result.json').read_text())
    text = (run/'log.txt').read_text(errors='replace')
    hashes = {k:v for v,k in map(str.split,(build/'artifacts.sha256').read_text().splitlines())}
    if not (raw['build']==label and raw['mode']=='call_tree' and not raw['eligible']
            and raw['valid'] and raw['complete'] and raw['eboot_sha256']==hashes['eboot.bin']):
        raise ValueError(f'{label} is not a complete stack sample from this build')
    for file in ('vtmb.elf','eboot.bin'):
        with (build/file).open('rb') as f:
            if hashlib.file_digest(f,'sha256').hexdigest() != hashes[file]:
                raise ValueError(f'mismatched {file}')
    row = tree.summarize(text,build/'vtmb.elf')
    row['elf_sha256'] = hashes['vtmb.elf']
    row['eboot_sha256'] = hashes['eboot.bin']
    row['instrumented_stack_sizes'] = {int(l):int(s) for l,s in re.findall(
        r'\[tree-stack\] lane ([01]) size (\d+)',text)}
    row['host'] = host.summarize([bench/(label+'.tsv')],360,540).get(label)
    blocks = [tuple(map(int,t.split(',')[0:4])) for f,line in re.findall(r'\[bench\] (\d+) (.*)',text)
              if 360 < int(f) <= 540 for t in line.split()]
    if len(blocks) != 180:
        raise ValueError('incomplete matching frame counters')
    row['draws'] = statistics.mean(b[2] for b in blocks)
    row['triangles'] = statistics.mean(b[3] for b in blocks)
    row['production_eligible'] = False
    return row


def markdown(data):
    lines = ['# Sampled function times in Vita3K','',
        'Each estimate uses all ticks on its lane, including uncovered samples. These are elapsed times on the instrumented build. Probe overhead, waits and uninstrumented children affect self time. The two lanes overlap. Inclusive times count a recursive symbol once per sample. A tail transfer ends the caller. Only sampled functions are ranked.','',
        'Guest coverage includes engine, StudioRender, MaterialSystem and shaderapidx9. Native coverage is limited to the runtime files selected in tools/build_runtime.sh. These figures cannot partition the uninstrumented CPU46 frame.','']
    for name,row in data.items():
        lines += [f'## {name}', '', f"Measured {row['ms_per_frame']:.2f} ms per instrumented frame and {row['draws']:.1f} draws over {row['frames']} frames.",'']
        for k,l in row['lanes'].items():
            lines += [f"### {k.title()} thread",'',
                f"Resolved {l['resolved_coverage_pct']:.2f}% of {l['ticks']} ticks. Empty {l['empty']}, unstable {l['unstable']}, overflow {l['deep']+l['full']}, unmatched returns {l['unmatched']}, mismatches {l['mismatch']}.",'']
            for kind in ('guest','native'):
                items = l['top_'+kind]
                if not items:
                    continue
                lines += [f'| {kind.title()} symbol | Self ticks | Self ms/frame | Inclusive ms/frame |',
                    '|---|---:|---:|---:|']
                for r in items:
                    lines.append(f"| `{r['symbol']}` | {r['self']} | {r['exclusive_ms_per_frame']:.3f} | {r['inclusive_ms_per_frame']:.3f} |")
                lines.append('')
    return '\n'.join(lines)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('id')
    p.add_argument('labels',nargs='+')
    p.add_argument('--bench',type=Path,default=Path('build/bench'))
    p.add_argument('--out',type=Path,default=Path('perf/stacks'))
    a = p.parse_args()
    data = {n:sampled_run(a.bench,a.bench/a.id,n) for n in a.labels}
    a.out.with_suffix('.json').write_text(json.dumps(data,indent=2)+'\n')
    a.out.with_suffix('.md').write_text(markdown(data))
