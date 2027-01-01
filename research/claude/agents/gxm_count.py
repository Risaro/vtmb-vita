#!/usr/bin/env python3
"""Static facts about a frame from BL_GXM_DUMP: gxm_count.py <user directory> [frame]

Instructions and vertex outputs come from the headers of the compiled programs (offsets found in this project's own files),
vertex runs from a simulated FIFO of 16, 24 and 32 entries. None of it is a time; the chip's own cache is not documented.
"""
import re
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path


def program(path):
    b = path.read_bytes()
    u = lambda o: struct.unpack_from('<I', b, o)[0]
    at = 0x2c + u(0x2c)
    return dict(pixel=u(0x14) & 1, discard=u(0x14) >> 3 & 1, code=u(0x3c), once=u(0x44), out=u(at + 16) >> 24)


def misses(ix, size):
    cache, at, n = [None] * size, 0, 0
    held = set()
    for i in ix:
        if i in held:
            continue
        held.discard(cache[at])
        cache[at] = i
        held.add(i)
        at = (at + 1) % size
        n += 1
    return n


def main():
    root = Path(sys.argv[1])
    data = (root / 'gxm_dump.bin').read_bytes()
    programs = {}

    def get(h):
        if h not in programs:
            f = root / 'shader_cache_gxm' / f'bl1-{h}.gxp'
            programs[h] = program(f) if f.exists() else dict(pixel=0, discard=0, code=0, once=0, out=0)
        return programs[h]
    frames = defaultdict(list)
    for line in (root / 'gxm_dump.txt').read_text().splitlines():
        n, rest = line.split(' ', 1)
        frames[int(n)].append(rest)
    only = int(sys.argv[2]) if len(sys.argv) > 2 else None
    for n, lines in frames.items():
        if only and n != only:
            continue
        c = Counter()
        where, by_program, pix = Counter(), Counter(), Counter()
        for l in lines:
            if not l.startswith('draw'):
                c[l.split()[0]] += 1
                if only:
                    print('   ', l)
                continue
            m = re.match(r'draw mode (\w+) verts (\d+) at (\d+) wide (\d) vs (\w+) ps (\w+) blend (\d+) test (\d+) fog (\d+) z (\d)(\d)(\d) mask (\d+) '
                         r'bones (-?\d+) verts-in(.*) strides(.*)', l)
            mode, verts, at, wide = int(m[1], 16), int(m[2]), int(m[3]), int(m[4])
            ix = struct.unpack_from(f'<{verts}{"I" if wide else "H"}', data, at)
            tris = verts // 3 if mode == 0 else max(verts - 2, 0)
            vs, ps = get(m[5]), get(m[6])
            f16, f24, f32, unique = misses(ix, 16), misses(ix, 24), misses(ix, 32), len(set(ix))
            c['draws'] += 1
            c['triangles'] += tris
            c['unique'] += unique
            c['fifo16'] += f16
            c['fifo24'] += f24
            c['fifo32'] += f32
            c['vertex instructions'] += f16 * vs['code']
            c['output bytes'] += f16 * vs['out'] * 4
            kind = 'blended' if int(m[7]) else 'cutout' if m[8] != '8' else 'opaque'
            c[kind] += 1
            c[kind + ' with discard'] += ps['discard']
            c['bones'] += int(m[14]) > 0
            c['bones fifo16'] += f16 * (int(m[14]) > 0)
            where[m[15].split()[0].split(':')[0]] += f16
            by_program[m[5], vs['code'], vs['out'], tuple(m[16].split())] += f16
            pix[m[6], ps['code'], ps['discard'], kind, 'fog ' + m[9]] += 1
            c['mode %x' % mode] += 1
        t = max(c['triangles'], 1)
        print(f"frame {n}: " + ', '.join(f'{k} {v}' for k, v in c.items()))
        print(f"  vertices run per triangle: {c['fifo16'] / t:.2f} (16), {c['fifo24'] / t:.2f} (24), {c['fifo32'] / t:.2f} (32), at best {c['unique'] / t:.2f};"
              f" outputs {c['output bytes'] / 1048576:.1f} MiB, {c['vertex instructions'] / 1e6:.1f} M vertex instructions; first stream " +
              ', '.join(f'{k} {v}' for k, v in where.items()))
        if only:
            for k, v in by_program.most_common(25):
                print('   vs %s code %d out %d strides %s: %d runs' % (*k[:3], ' '.join(k[3]), v))
            for k, v in pix.most_common(40):
                print('   ps %s code %d discard %d %s %s: %d draws' % (*k, v))


main()
