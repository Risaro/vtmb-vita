"""Log available Linux host frequencies and power during benchmark captures."""
import argparse
from collections import defaultdict
import json
from pathlib import Path
import re
from statistics import median
import time


def read(path):
    try:
        return path.read_text(errors='replace').strip()
    except OSError:
        return '-'


def monitor(path, log, until):
    freq = sorted(Path('/sys/devices/system/cpu').glob('cpu[0-9]*/cpufreq/scaling_cur_freq'))
    supplies = Path('/sys/class/power_supply')
    mains = next((p/'online' for p in supplies.glob('*') if read(p/'type')=='Mains'),None)
    battery = next((p/'capacity' for p in supplies.glob('*') if read(p/'type')=='Battery'),None)
    with path.open('x') as out:
        while not until.exists():
            text = read(log)
            labels = re.findall(r'BL_DATA_DIR=ux0:data/vtmb/test_(\w+)',text)
            frames = re.findall(r'\[bench\] (\d+) ',text)
            print(int(time.time()), (labels or ['-'])[-1], (frames or ['0'])[-1],
                  read(mains) if mains else '-', read(battery) if battery else '-',
                  *(read(p) for p in freq), file=out, sep='\t', flush=True)
            time.sleep(2)


def summarize(files, start=360, end=600, unlabeled=None):
    groups = defaultdict(list)
    for path in files:
        for line in path.read_text().splitlines():
            _, name, last, ac, pct, *khz = line.split('\t')
            if name == "-" and unlabeled:
                name = unlabeled
            if name != '-' and start <= int(last) < end:
                groups[name].append((ac,pct,khz))
    summary = {}
    for name,rows in groups.items():
        mhz = [int(value)/1000 for _,_,freq in rows for value in freq if value.isdigit()]
        ac = {v for v,_,_ in rows}
        summary[name] = dict(samples=len(rows), ac_throughout_samples=True if ac=={'1'} else
                             False if '0' in ac else None,
                             min_mhz=round(min(mhz)) if mhz else None,
                             median_mhz=round(median(mhz)) if mhz else None,
                             max_mhz=round(max(mhz)) if mhz else None)
    return summary


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('files', nargs='+', type=Path)
    parser.add_argument('--until', type=Path)
    parser.add_argument('--log', type=Path, default=Path('build/bench/sandbox/profile/ux0/data/vtmb/log.txt'))
    args = parser.parse_args()
    if args.until:
        if len(args.files) != 1:
            parser.error('specify one new host log path')
        monitor(args.files[0],args.log,args.until)
    else:
        print(json.dumps(summarize(args.files),indent=2))
