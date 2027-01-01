#!/usr/bin/env python3
"""Read one complete VTMB log per launch and optionally inspect a GXM disk cache.

python3 tools/vita_benchmark/shaders.py run.log --cache path/to/shader_cache_gxm

The duration includes compiler cleanup and cache writes. Without BL_FRAME_STATS,
the runtime omits compilations below 500 ms. A host header check detects truncated
files only. The runtime still checks sceGxmProgramCheck on the Vita.
"""
import argparse
import json
import re
from pathlib import Path

COMPILE = re.compile(r'\[gxm\] shader ([0-9a-f]{16}) (\d+) ms, peak (\d+) KiB')
FAILURE = re.compile(r'\[gxm\] (?:pixel|vertex) shader ([0-9a-f]{16}) did not compile')
FRAME = re.compile(r'\[gxm\] frame (\d+): .*? (\d+) shaders \((\d+) compiled now\)')


def scan_cache(directory):
    if not directory.is_dir():
        raise ValueError(f'No cache directory at {directory}')
    valid, damaged = {}, []
    for entry in sorted(directory.glob('bl1-*.gxp')):
        if not re.fullmatch(r'bl1-[0-9a-f]{16}\.gxp', entry.name):
            continue
        size = entry.stat().st_size
        with entry.open('rb') as stream:
            header = stream.read(12)
        length = int.from_bytes(header[8:12], 'little')
        if (header[:4] != b'GXP\0' or not 128 <= size <= 1 << 20 or
                (length + 3) & ~3 != size):
            damaged.append(entry.name)
        else:
            valid[entry.stem[4:]] = size
    return valid, damaged


def audit(lines):
    events, failed = [], []
    map_name, frame, compiled, programs = None, None, None, None
    for line in lines:
        if match := re.search(r'\[transition\] .*? -> (\S+)\.bsp:', line):
            map_name = match[1]
        elif match := FRAME.search(line):
            # Both counts are cumulative across 60-frame reporting intervals.
            frame, programs, compiled = map(int, match.groups())
        elif match := FAILURE.search(line):
            failed.append(match[1])
        elif match := COMPILE.search(line):
            key, ms, peak = match.groups()
            events.append(dict(key=key, ms=int(ms), compiler_peak_kib=int(peak),
                               map=map_name, after_frame=frame,
                               stage='pixel' if int(key, 16) & 1 else 'vertex'))
    return dict(last_reported_frame=frame, programs_loaded=programs,
                compile_attempts_at_last_frame=compiled, failed_keys=failed,
                logged_attempts=len(events), logged_ms=sum(e['ms'] for e in events),
                max_logged_ms=max((e['ms'] for e in events), default=None),
                events=sorted(events, key=lambda e: -e['ms']))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('logs', type=Path, nargs='+')
    parser.add_argument('--cache', type=Path)
    args = parser.parse_args()
    out = {'logs': {}}
    if args.cache:
        valid, damaged = scan_cache(args.cache)
        out['cache'] = dict(header_ok=len(valid), bytes=sum(valid.values()), damaged=damaged)
    for path in args.logs:
        with path.open(errors='replace') as f:
            report = audit(f)
        if args.cache:
            report['absent_from_snapshot'] = sorted({e['key'] for e in report['events']} - valid.keys())
        out['logs'][str(path)] = report
    print(json.dumps(out, indent=2))
    return int(bool(out.get('cache', {}).get('damaged')) or
               any(report['failed_keys'] for report in out['logs'].values()))


if __name__ == '__main__':
    raise SystemExit(main())
