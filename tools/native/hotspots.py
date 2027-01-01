#!/usr/bin/env python3
"""Rank BL_PROF markers and keep disassembly local to the capture."""
import argparse
from collections import Counter
import json
from pathlib import Path
import re
from audit_replacements import profile, require, sha, tool

NATIVE = ('unmarked', 'draw', 'draw_up', 'present', 'clear', 'image', 'buffer', 'stretch', 'pack')


def aggregate(windows, start):
    counts = Counter()
    samples = 0
    frames = []
    previous = None
    for frame, n, markers in windows:
        if previous is not None and previous >= start:
            frames.append(frame)
            samples += n
            counts.update(markers)
        previous = frame
    require(samples, 'no complete post-warmup profile intervals')
    return dict(samples=samples, last_gxm_frames=frames,
                unreported=samples - sum(counts.values()),
                top=[dict(symbol=NATIVE[int(k)] if k.isdecimal() and int(k) < len(NATIVE) else k,
                          samples=n, percent=round(n * 100 / samples, 3)) for k, n in counts.most_common(20)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('build', type=Path)
    parser.add_argument('--start', type=int, default=360)
    parser.add_argument('--asm', action='store_true')
    args = parser.parse_args()
    elf = args.build / 'vtmb.elf'
    manifest = json.loads((args.capture / 'result.json').read_text())
    require(sha(args.build / 'eboot.bin') == manifest['eboot_sha256'], 'eboot mismatch')
    text = (args.capture / 'log.txt').read_text(errors='replace')
    syms = {int(a, 16): name for a, name in re.findall(
        r'^([0-9a-f]+) [Tt] (\S+)$', tool('nm', '-n', elf), re.M)}
    data = aggregate(profile(text, syms), args.start)
    data.update(elf_sha256=sha(elf), eboot_sha256=manifest['eboot_sha256'], scenario=manifest['scenario'])
    out = args.capture / 'hotspots.json'
    out.write_text(json.dumps(data, indent=2) + '\n')
    print(out, data['samples'], data['top'][:5])
    if args.asm:
        for row in data['top']:
            name = row['symbol']
            if re.fullmatch(r'loc_[0-9A-Fa-f]+', name):
                dis = tool('objdump', '-d', '--disassemble=' + name, elf)
                require('<' + name + '>:' in dis, name)
                (args.capture / (name + '.asm')).write_text(dis)


if __name__ == '__main__':
    main()
