#!/usr/bin/env python3
"""Screen for blank scenes and large visual changes at a fixed camera.

python3 tools/vita_benchmark/visual.py --reference before.png after.png

Use 960x544 hardware PNGs or the benchmark's centered 1024x600 Xvfb captures.
Requires ImageMagick 7. Exit 1 requests visual review, 2 means invalid input.
Small texture errors, HUD changes and transient flicker still need inspection.
"""
import argparse
import json
import math
import struct
import subprocess
from pathlib import Path
from statistics import median

WIDTH, HEIGHT, TILE = 96, 54, 6
MAX_BYTES = 8 << 20


def samples(path):
    if not path.is_file():
        raise ValueError(f'not a file: {path}')
    with path.open('rb') as f:
        data = f.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES or len(data) < 33 or not data.startswith(
            b'\x89PNG\r\n\x1a\n\0\0\0\rIHDR'):
        raise ValueError(f'{path}: expected a PNG up to 8 MiB')
    size = struct.unpack_from('>II', data, 16)
    if size not in ((960, 544), (1024, 600)):
        raise ValueError(f'{path}: unsupported capture size {size}')
    # Restrict the decoder to one frame and discard the Xvfb border. Sampling
    # averages 10x10 pixel neighborhoods before comparing larger regions.
    cmd = ['magick', '-limit', 'thread', '1', '-limit', 'memory', '32MiB',
           '-limit', 'map', '0', '-limit', 'disk', '0', 'png:-[0]', '+repage']
    if size == (1024, 600):
        cmd.extend(['-crop', '960x544+32+28', '+repage'])
    cmd.extend(['-background', 'black', '-alpha', 'remove', '-alpha', 'off',
                '-colorspace', 'sRGB', '-filter', 'Box', '-resize', f'{WIDTH}x{HEIGHT}!',
                '-depth', '8', 'rgb:-'])
    p = subprocess.run(cmd, input=data, stdout=subprocess.PIPE, timeout=5)
    if p.returncode or len(p.stdout) != WIDTH * HEIGHT * 3:
        raise ValueError(f'{path}: failed to decode PNG')
    return p.stdout


def regions(rgb):
    """Mean sRGB and local luminance spread, omitting the outer HUD tiles."""
    if len(rgb) != WIDTH * HEIGHT * 3:
        raise ValueError('incomplete RGB samples')
    result = []
    n = TILE * TILE
    for y in range(TILE, HEIGHT - TILE, TILE):
        for x in range(TILE, WIDTH - TILE, TILE):
            sums = [0, 0, 0]
            sq = total = 0
            for j in range(y, y + TILE):
                for i in range(x, x + TILE):
                    pos = 3 * (j * WIDTH + i)
                    r, g, b = rgb[pos:pos+3]
                    sums[0] += r
                    sums[1] += g
                    sums[2] += b
                    luma = (r + 2*g + b) / 4
                    total += luma
                    sq += luma * luma
            result.append((*[s/n for s in sums], math.sqrt(max(0, sq/n - (total/n)**2))))
    return result


def inspect(tiles, reference=None):
    """Conservative review thresholds in 8-bit channel units, not FPS gates."""
    n = len(tiles)
    dark = sum(max(t[:3]) <= 5 for t in tiles)
    flat = sum(t[3] < 2 for t in tiles)
    flags = []
    if dark >= 0.9*n:
        flags.append('black_scene')
    elif flat >= 0.9*n:
        # A cursor or small notification can remain over a failed clear.
        center = tuple(median(c) for c in list(zip(*tiles))[:3])
        if sum(max(abs(a-b) for a, b in zip(t, center)) < 5 for t in tiles) >= 0.9*n:
            flags.append('blank_scene')
    result = dict(tiles=n, dark_tiles=dark, flat_tiles=flat, flags=flags)
    if reference is not None:
        if len(reference) != n:
            raise ValueError('incompatible capture grids')
        # A moving character or transient popup should not dominate the test.
        # Compare tile averages and local contrast, tolerating a few outliers.
        deltas = [max(abs(a-b) for a, b in zip(t[:3], r[:3])) for t, r in zip(tiles, reference)]
        changed = sum(d > 30 for d in deltas)
        blackened = sum(max(t[:3]) <= 5 and max(r[:3]) > 12 for t, r in zip(tiles, reference))
        if blackened >= 0.12*n and not flags:
            flags.append('new_black_regions')
        contrast = sum(abs(t[3]-r[3]) for t, r in zip(tiles, reference)) / n
        if changed >= 0.18*n or sum(deltas)/n > 15:
            flags.append('scene_change')
        if contrast > 9:
            flags.append('contrast_change')
        result.update(changed_tiles=changed, blackened_tiles=blackened,
                      mean_max_channel_delta=round(sum(deltas)/n, 2),
                      mean_contrast_delta=round(contrast, 2))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('captures', nargs='+', type=Path)
    parser.add_argument('--reference', type=Path)
    args = parser.parse_args()
    try:
        ref = regions(samples(args.reference)) if args.reference else None
        if ref and inspect(ref)['flags']:
            parser.error('reference frame is blank or black')
        reports = {str(p): inspect(regions(samples(p)), ref) for p in args.captures}
    except (OSError, ValueError, subprocess.TimeoutExpired) as exc:
        parser.error(str(exc))
    print(json.dumps(dict(reference=str(args.reference) if ref else None, captures=reports), indent=2))
    return int(any(r['flags'] for r in reports.values()))


if __name__ == '__main__':
    raise SystemExit(main())
