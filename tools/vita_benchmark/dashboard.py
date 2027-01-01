#!/usr/bin/env python3
"""Merge flat benchmark JSON files into perf/summary.json.

Run from the repo root. Re-importing the same path for a given build,
environment and scenario replaces the old sample. Use unique paths for
replicates. --reset discards current runs but keeps historical evidence.
"""
import argparse
import json
import math
from pathlib import Path

DEFAULT = Path(__file__).resolve().parents[2] / "perf/summary.json"
ENVIRONMENTS = ("hardware", "vita3k")


def update(data, files, reset=False):
    runs = {} if reset else data.get("runs", {})
    for path in files:
        result = json.loads(path.read_text())
        env = result["environment"]
        if env not in ENVIRONMENTS:
            raise ValueError(f"{path}: unsupported environment {env}")
        key = f'{env}/{result["scenario"]}/{result["build"]}/{path}'
        runs[key] = result
    # Retain anomalous and failed runs for diagnosis. Ranking is descriptive,
    # independent of the visual, memory and pacing checks required for release.
    best = {env: {} for env in ENVIRONMENTS}
    for key, run in sorted(runs.items()):
        fps = run.get("fps_avg")
        if (run.get("scenario") not in ("CITY", "BEACH") or run.get("eligible") is not True
                or run.get("mode", "production") != "production"
                or run.get("crash") is not False or not run.get("frames")
                or not isinstance(fps, (int, float)) or not math.isfinite(fps)
                or fps <= 0 or run.get("valid") is not True
                or run.get("complete") is not True):
            continue
        board = best[run["environment"]]
        scene = run["scenario"]
        if scene not in board or fps > runs[board[scene]]["fps_avg"]:
            board[scene] = key
    data.update(runs=runs, fastest_observed_run=best)
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="*", type=Path)
    parser.add_argument("--reset", action="store_true")
    parser.add_argument("--output", type=Path, default=DEFAULT)
    args = parser.parse_args()
    path = args.output
    try:
        data = json.loads(path.read_text()) if path.exists() else {}
        update(data, args.files, args.reset)
        encoded = json.dumps(data, indent=2, allow_nan=False) + "\n"
        tmp = path.with_suffix(".json.tmp")
        tmp.write_text(encoded)
        tmp.replace(path)
    except (OSError, KeyError, ValueError, TypeError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
