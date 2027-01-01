#!/usr/bin/env python3
"""Compare equal windows of GXM game frames captured with BL_FRAME_STATS=1."""
import argparse
import re
from pathlib import Path
from statistics import mean

FRAME = re.compile(
    r"\[gxm\] frame (\d+): ([\d.]+) ms/frame .*?, (\d+) draws, ([\d.]+) scenes; draw ([\d.]+) ms"
)
SCRATCH = re.compile(r"\[scratch\] (\d+) flushes, (\d+) KiB peak")


def measure(lines, start, end):
    samples = []
    scratch = []
    frame = 0
    for line in lines:
        match = FRAME.search(line)
        if match:
            frame = int(match[1])
            if start < frame <= end:
                samples.append((frame, *map(float, match.groups()[1:])))
            continue
        if start <= frame < end and ("[load] reading " in line or "[transition]" in line):
            raise ValueError("load inside measurement window")
        match = SCRATCH.search(line)
        if match and start < frame <= end:
            scratch.append((frame, int(match[1]), int(match[2])))
    wanted = list(range(start + 60, end + 1, 60))
    if [s[0] for s in samples] != wanted or any(s[1] <= 0 for s in samples):
        raise ValueError("missing, duplicate or uncalibrated 60-frame sample")
    if scratch and [s[0] for s in scratch] != wanted:
        raise ValueError("incomplete scratch counters")
    ms, draws, scenes, draw_ms = map(mean, zip(*(s[1:] for s in samples)))
    return (1000 / ms, ms, draw_ms, draws, scenes,
            sum(s[1] for s in scratch) if scratch else None,
            max((s[2] for s in scratch), default=None))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path)
    parser.add_argument("--start", type=int, default=600, help="first frame excluded")
    parser.add_argument("--end", type=int, default=1140, help="last frame included")
    args = parser.parse_args()
    if args.start < 60 or args.end <= args.start or args.start % 60 or args.end % 60:
        parser.error("use increasing 60-frame boundaries after frame 60")
    print("log\tfps\tframe_ms\tdraw_ms\tdraws\tscenes\tflushes\tpeak_KiB")
    for path in args.logs:
        try:
            values = measure(path.read_text(errors="replace").splitlines(), args.start, args.end)
        except (ValueError, OSError) as exc:
            parser.error(f"{path}: {exc}")
        print(path.name, *("n/a" if v is None else f"{v:.2f}" if isinstance(v, float) else v
                           for v in values), sep="\t")


if __name__ == "__main__":
    main()
