"""Summarize producer DrawModel counters for complete 60-present windows.

Counts and elapsed times are per frame except names_per_window. The prop flag
is a model attribute shared by some dynamic entities. Timing is inclusive of
queue waits. Leader contributions are lower bounds across the selected frames
because only three models are logged in each window.
"""
import argparse
import json
import re
from collections import defaultdict
from pathlib import Path

COUNTS = ('calls', 'prop_flag', 'other', 'unknown', 'character', 'reduced',
          'preserved', 'overflow_calls')
TIMES = ('guest', 'prop', 'other', 'unknown')
FIELDS = (*COUNTS[:-1], 'names', 'overflow_calls', 'timed', *(key + '_us' for key in TIMES))
WINDOW = re.compile(r'\[studio-window\] frame ([0-9]{1,10}) ' +
                    ' '.join(key + r' ([0-9]{1,20})' for key in FIELDS) + r'\s*$')
MODEL = re.compile(r'\[studio-model\] frame ([0-9]{1,10}) rank ([1-3]) calls ([0-9]{1,10}) '
                   r'guest_us ([0-9]{1,20}) name (.{1,128})$')


def _valid(row):
    known = row['prop_flag'] + row['other']
    return (row['timed'] in (0, 1)
            and known + row['unknown'] == row['calls']
            and row['character'] <= known
            and row['reduced'] + row['preserved'] <= row['calls']
            and bool(row['names']) == bool(known)
            and row['names'] <= 128 and row['names'] + row['overflow_calls'] <= known
            and (not row['overflow_calls'] or row['names'] == 128)
            and row['prop_us'] + row['other_us'] + row['unknown_us'] == row['guest_us']
            and (row['timed'] or row['guest_us'] == 0)
            and all(row[k] or not row[t + '_us']
                    for k, t in zip(('prop_flag', 'other', 'unknown'), TIMES[1:])))


def _leaders(rows, ranked, frames, timed):
    # Never infer a zero contribution from absent or truncated rankings.
    totals = defaultdict(lambda: [0, 0])
    for frame, row in rows.items():
        group = ranked[frame]
        if [r[0] for r in group] != list(range(1, min(3, row['names']) + 1)):
            return None
        if (sum(r[1] for r in group) > row['calls'] - row['unknown'] - row['overflow_calls']
                or sum(r[2] for r in group) > row['guest_us'] - row['unknown_us']):
            return None
        for _, calls, us, name in group:
            if not calls:
                return None
            totals[name][0] += calls
            totals[name][1] += us
    order = sorted(totals, key=lambda k: (totals[k][1], totals[k][0]), reverse=True)
    return [dict(name=name, calls=round(totals[name][0]/frames, 4),
                 guest_ms=round(totals[name][1]/(1000*frames), 4) if timed else None)
            for name in order[:3]]


def summarize(text, start=360, end=600):
    blocks = range(((start + 59)//60 + 1)*60, end + 1, 60)
    if start < 0 or not blocks:
        return None
    rows = {}
    ranked = defaultdict(list)
    for line in text.splitlines():
        if m := WINDOW.search(line):
            frame = int(m[1])
            if frame not in blocks:
                continue
            row = dict(zip(FIELDS, map(int, m.groups()[1:])))
            if frame in rows or not _valid(row):
                return None
            rows[frame] = row
        elif m := MODEL.search(line):
            frame, rank, calls, us = map(int, m.groups()[:4])
            if frame in blocks:
                ranked[frame].append((rank, calls, us, m[5]))
    if len(rows) != len(blocks) or list(rows) != list(blocks):
        return None
    if len({r['timed'] for r in rows.values()}) != 1:
        return None
    timed = rows[blocks[0]]['timed']
    frames = 60 * len(rows)

    def average(key, divisor):
        return round(sum(r[key] for r in rows.values()) / divisor, 4)

    result = {key: average(key, frames) for key in COUNTS}
    result.update({k + '_ms': average(k + '_us', frames * 1000) if timed else None for k in TIMES})
    result['names_per_window'] = average('names', len(rows))
    result['leaders'] = _leaders(rows, ranked, frames, timed)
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
