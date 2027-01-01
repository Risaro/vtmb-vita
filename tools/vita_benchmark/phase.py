"""Parse _Host_RunFrame wall-clock windows from d3d9_render_mt.c.

Each complete line represents 300 observations. The game records screen and
later phases one frame behind. Screen includes present waits and can overlap
render-thread work. These are elapsed times, unsuitable as CPU or GPU times.
The first window may include loading. The latest window is reported separately
because older logs have no exact frame tags for these samples.
"""
import json
import math
import sys
from pathlib import Path
from statistics import fmean

PHASES = ("wait+input", "server", "client", "screen", "sound1", "sound", "sound2", "tail")


def summarize(text):
    rows = []
    rejected = 0
    for line in text.splitlines():
        _, marker, payload = line.partition("[phase] ms:")
        if not marker:
            continue
        tokens = payload.split()
        if len(tokens) != 2 * len(PHASES) or tuple(tokens[::2]) != PHASES:
            rejected += 1
            continue
        try:
            values = tuple(map(float, tokens[1::2]))
        except ValueError:
            rejected += 1
            continue
        if any(v < 0 or not math.isfinite(v) for v in values):
            rejected += 1
            continue
        rows.append(values)
    result = {"windows": len(rows), "invalid_windows": rejected}
    for i, phase in enumerate(PHASES):
        key = phase.replace("+", "_") + "_ms"
        result[key] = round(fmean(row[i] for row in rows), 3) if rows else None
        result["latest_" + key] = rows[-1][i] if rows else None
    return result


if __name__ == "__main__":
    for name in sys.argv[1:]:
        print(json.dumps({name: summarize(Path(name).read_text(errors="replace"))}, indent=2))
