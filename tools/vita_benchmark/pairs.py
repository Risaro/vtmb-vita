"""Compare complete production captures with matching scene and runtime settings."""
import argparse
import json
from pathlib import Path
import re
import host
from report import compare
from visual import samples, regions, inspect


def matching(before, after):
    for run in (before, after):
        if not run.get("eligible") or run["mode"] != "production":
            raise ValueError("production CITY or BEACH frames required")
    def common(run):
        return {k:v for k,v in run["config"].items() if k not in ("BL_DATA_DIR", "BL_DIRECT_UNIFORMS", "BL_CACHE_SLOTS")}
    if common(before) != common(after):
        raise ValueError("different workload settings")
    diff = compare(before, after)
    workload = [key for key in ("draws", "triangles") if
                abs(diff["change_pct"][key] or 0) > diff["threshold_pct"] + 1e-9]
    return dict(workload_flags=workload, scene=before["scenario"], before=before["build"], after=after["build"],
                regressions=diff["regressions"], change_pct=diff["change_pct"],
                metrics={k:[r.get(k) for r in (before,after)] for k in
                         ("fps_avg", "frame_ms", "fps_1pct_low", "p95_ms", "p99_ms", "draws", "triangles", "render_ms")},
                subsystems={k:[(r.get("subsystems") or {}).get(k) for r in (before,after)] for k in
                            ("queue_bytes_per_frame", "staging_saved_bytes_per_frame", "scratch_flushes",
                             "uniforms_kib_per_frame", "segment_wait_ms", "cache_slots",
                             "cache_checks_per_frame", "cache_locked_checks_per_frame")})


def pair(root, spec):
    labels = spec.split("/")
    if len(labels) != 2 or not all(re.fullmatch(r"[a-zA-Z0-9_-]+", label) for label in labels):
        raise ValueError("expected two capture labels separated by /")
    dirs = [root/label for label in labels]
    runs = [json.loads((d/"result.json").read_text()) for d in dirs]
    if [r["build"] for r in runs] != labels:
        raise ValueError("mismatched run labels")
    if (dirs[0]/"config.yml").read_bytes() != (dirs[1]/"config.yml").read_bytes():
        raise ValueError("different emulator settings")
    out = matching(*runs)
    reference, current = [regions(samples(d/"screen.png")) for d in dirs]
    out["visual"] = inspect(current, reference)
    out["reference_flags"] = inspect(reference)["flags"]
    return out


def power_check(row, power):
    names = (row["before"], row["after"])
    observations = [power.get(name,{}).get("ac_throughout_samples") for name in names]
    if False in observations:
        return "battery observed"
    if None in observations:
        return "unavailable"
    return "AC sampled"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pairs", nargs="+", help="control/candidate")
    parser.add_argument("--root", type=Path, default=Path("build/bench/runs"))
    parser.add_argument("--output", type=Path, default=Path("perf/pairs.json"))
    parser.add_argument("--host", type=Path, nargs="+", help="flag battery samples in paired captures")
    args = parser.parse_args()
    rows = [pair(args.root, spec) for spec in args.pairs]
    if args.host:
        power = host.summarize(args.host)
        for row in rows:
            row["host_power"] = power_check(row,power)
    args.output.write_text(json.dumps(rows, indent=2, allow_nan=False)+"\n")
    for row in rows:
        print(row["before"], row["after"], "%.2f%%" % row["change_pct"]["fps_avg"],
              row["regressions"], row["visual"]["flags"], row.get("host_power",""), row["workload_flags"])
    return int(any(r["regressions"] or r["visual"]["flags"] or r["reference_flags"] or
                   r.get("host_power")=="battery observed" for r in rows))


if __name__ == "__main__":
    raise SystemExit(main())
