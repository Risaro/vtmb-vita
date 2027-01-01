"""Attribute producer draw entries to StudioRender in complete 60-present windows.

All counts are per frame. "outside" includes any commands issued outside the
DrawModel wrapper. "prop" uses an MDL flag also seen on dynamic entities.
"overflow" is a subset of prop + other. Leaders are lower bounds because only
the top three names by attributed draws are logged for each block.
"""
import argparse
import json
import re
from collections import defaultdict
from pathlib import Path

FIELDS = ('producer', 'attributed', 'prop', 'other', 'unknown', 'overflow', 'names')
WINDOW = re.compile(r'\[studio-draws\] frame ([0-9]{1,10}) ' +
                    ' '.join(k + r' ([0-9]{1,10})' for k in FIELDS) + r'\s*$')
MODEL = re.compile(r'\[studio-draw-model\] frame ([0-9]{1,10}) rank ([1-3]) calls ([0-9]{1,10}) '
                   r'draws ([0-9]{1,10}) name (.{1,128})$')


def _valid(row, leaders):
    if (max(row.values()) > 0xffffffff or row['producer'] < row['attributed']
            or row['attributed'] != row['prop'] + row['other'] + row['unknown']):
        return False
    named = row['prop'] + row['other'] - row['overflow']
    count = row['names']
    if not 0 <= count <= min(128, named) or bool(count) != bool(named):
        return False
    if len(leaders) != min(3, count):
        return False
    left = named
    previous = named
    for i, (rank, calls, draws, name) in enumerate(leaders, 1):
        if rank != i or not 1 <= calls <= 0xffffffff or not 1 <= draws <= previous:
            return False
        previous = draws
        left -= draws
    # Any unreported names have at least one entry and no more than rank 3.
    unseen = count - len(leaders)
    return unseen <= left <= unseen * previous


def summarize(text, start=360, end=600):
    blocks = range(((start + 59)//60 + 1)*60, end + 1, 60)
    if start < 0 or not blocks:
        return None
    rows = {}
    ranked = defaultdict(list)
    for line in text.splitlines():
        if m := WINDOW.search(line):
            frame = int(m[1])
            if frame in blocks:
                if frame in rows:
                    return None
                rows[frame] = dict(zip(FIELDS, map(int, m.groups()[1:])))
        elif m := MODEL.search(line):
            frame, rank, calls, draws = map(int, m.groups()[:4])
            if frame in blocks:
                ranked[frame].append((rank, calls, draws, m[5]))
    if (len(rows) != len(blocks) or list(rows) != list(blocks)
            or not all(_valid(row, ranked[frame]) for frame, row in rows.items())):
        return None

    frames = 60 * len(rows)
    totals = {k: sum(row[k] for row in rows.values()) for k in FIELDS[:-1]}
    totals['outside'] = totals['producer'] - totals['attributed']
    result = {k: round(v/frames, 4) for k, v in totals.items()}
    models = defaultdict(lambda: [0, 0])
    for leaders in ranked.values():
        for _, calls, draws, name in leaders:
            models[name][0] += draws
            models[name][1] += calls
    order = sorted(models, key=models.get, reverse=True)
    result['leaders'] = [dict(name=name, draws=round(models[name][0]/frames, 4),
                              calls=round(models[name][1]/frames, 4)) for name in order[:3]]
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    parser.add_argument('--start', type=int, default=360)
    parser.add_argument('--end', type=int, default=600)
    args = parser.parse_args()
    reports = {str(p): summarize(p.read_text(errors='replace'), args.start, args.end) for p in args.logs}
    print(json.dumps(reports, indent=2))
    raise SystemExit(int(any(r is None for r in reports.values())))
