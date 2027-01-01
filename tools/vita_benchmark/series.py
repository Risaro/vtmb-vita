#!/usr/bin/env python3
"""Refresh captured reports and compare each candidate to its scene's first listed build."""
import argparse
import json
from pathlib import Path

import dashboard
import host
import report
from run import configuration_errors, emulator_warnings


def refresh(directory):
    path = directory / "result.json"
    old = json.loads(path.read_text())
    text = (directory / "log.txt").read_text(errors="replace")
    metrics = report.summarize(text, old["environment"], old["scenario"], old["build"],
                               old["start"], old["end"])
    metrics["issues"] = sorted(set(old["issues"] + metrics["issues"] +
                                   configuration_errors(old["config"], text)))
    metrics["emulator_sigsegv_lines"] = emulator_warnings(directory)
    if metrics["issues"]:
        metrics["valid"] = False
    metrics["valid"] &= old["valid"]
    metrics["eligible"] &= old["eligible"]
    if old["crash"]:
        metrics["crash"] = True
    metrics["mode"] = old["mode"]
    old.update(metrics)
    path.write_text(json.dumps(old, indent=2, allow_nan=False) + "\n")
    (directory / "result.md").write_text(report.markdown(old))
    return path, old


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("labels", nargs="+")
    parser.add_argument("--root", type=Path, default=Path("build/bench/runs"))
    parser.add_argument("--output", type=Path, default=Path("perf"))
    parser.add_argument("--host", type=Path, nargs="+", help="Linux host telemetry for the listed runs")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    summary = args.output / "summary.json"
    data = json.loads(summary.read_text()) if summary.exists() else {}
    power = data.get("host_power", {})
    if args.host:
        power.update(host.summarize(args.host))
        data["host_power"] = power
    first, comparisons, files = {}, [], []
    rows = ["# Vita3K captures", "",
            "Fixed spawn, idle camera, frames 361–600. Entries link to local captures. "
            "The 5% regression check compares each row with the first eligible run of the same scene. "
            "Settings and workloads can differ. The fastest average alone does not qualify a build for release.", "",
            "| Map | Run | FPS | 1% low | Mean ms | p95 ms | p99 ms | Worst ms | Draw ms | Flushes | Uniform KiB/frame | Queue KiB/frame | Staging saved KiB/frame | Regressions |",
            "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|"]
    visits, paging = [], []
    for label in dict.fromkeys(args.labels):
        path, r = refresh(args.root / label)
        files.append(path)
        if not (r["valid"] and r["eligible"] and r["mode"] == "production"):
            continue
        if (r["environment"], r["start"], r["end"]) != ("vita3k", 360, 600):
            parser.error("series table expects 361–600 Vita3K captures")
        scene = r["scenario"]
        baseline = first.setdefault(scene, r)
        if baseline is r:
            problems = "baseline"
        else:
            c = report.compare(baseline, r)
            comparisons.append({**c, "before": baseline["build"], "after": r["build"]})
            problems = ", ".join(c["regressions"]) or "none"
        metrics = [r[k] for k in ("fps_avg", "fps_1pct_low", "frame_ms", "p95_ms", "p99_ms",
                                   "worst_ms", "render_ms")]
        sub = r["subsystems"] or {}
        if sub.get("cache_slots") is not None:
            mem = r["memory"]
            if mem.get("geometry_evictions") is not None:
                load = next((v["read_to_camera_ms"] for v in r["map_loads"]
                             if v["read_to_camera_ms"] is not None), "–")
                skipped = mem.get("geometry_saved_steps")
                paging.append(f"| {label} | {load} | {mem['geometry_evictions']} | {mem['geometry_restores']} | "
                              f"{mem['geometry_backed_peak_kib']} | {skipped if skipped is not None else '–'} |")
            slow = sub.get("longest_draw") or {}
            worst = r["worst_frame"]
            peak = f"{slow['ms']:.3f}" if slow else "–"
            shaders = f"{slow['vertex_shader']}/{slow['pixel_shader']}" if slow else "–"
            visits.append(f"| {label} | {sub['cache_slots']} | {sub['cache_checks_per_frame']:.1f} | "
                          f"{sub['cache_locked_checks_per_frame']:.1f} | {worst['frame']} | "
                          f"{worst['render_ms']:.3f} | {slow.get('frame', '–')} | {peak} | {shaders} |")
        metrics.extend(sub.get(k) for k in ("scratch_flushes", "uniforms_kib_per_frame"))
        for k in ("queue_bytes_per_frame", "staging_saved_bytes_per_frame"):
            metrics.append(sub[k]/1024 if sub.get(k) is not None else None)
        values = ["–" if v is None else f"{v:.2f}" for v in metrics]
        link = f"[{label}](../{path.parent}/screen.png)" if (path.parent / "screen.png").exists() else label
        rows.append("| " + " | ".join([scene, link, *values, problems]) + " |")
    monitored = [name for name in dict.fromkeys(args.labels) if name in power]
    if monitored:
        rows.extend(["", "## Linux host during capture", "",
                     "Snapshots use the last logged frame batch. Changes in power or clock speed "
                     "can invalidate a timing comparison. Missing entries have no samples.", "",
                     "| Run | AC throughout samples | Samples | Min MHz | Median MHz | Max MHz |",
                     "|---|---|---:|---:|---:|---:|"])
        for name in monitored:
            sample = power[name]
            ac = {True:"yes",False:"no",None:"unknown"}[sample["ac_throughout_samples"]]
            mhz = [str(sample[k]) if sample[k] is not None else "–"
                   for k in ("min_mhz","median_mhz","max_mhz")]
            rows.append(" | ".join(["",name,ac,str(sample["samples"]),*mhz,""]).strip())
    if paging:
        rows.extend(["", "## Geometry paging", "",
                     "Elapsed time starts at the first logged map read and ends at camera activation. "
                     "It includes other work during loading. Search counts include the loading phase.", "",
                     "| Run | Read to camera (ms) | Evictions | Restores | Backed KiB | List visits avoided |",
                     "|---|---:|---:|---:|---:|---:|", *paging])
    if visits:
        rows.extend(["", "## Model cache and draw timing", "",
                     "Checks and locks are per frame on the game thread. The longest draw can occur "
                     "outside the worst frame. Shader IDs are local to each capture. "
                     "Submission durations include waits. GPU execution time is unavailable.", "",
                     "| Run | Slots | Checks | Locks | Worst frame | Draw total there (ms) | Longest draw frame | Draw ms | VS/PS |",
                     "|---|---:|---:|---:|---:|---:|---:|---:|---|", *visits])
    dashboard.update(data, files)
    data["vita3k_series"] = comparisons
    summary.write_text(json.dumps(data, indent=2, allow_nan=False) + "\n")
    (args.output / "RESULTS.md").write_text("\n".join(rows) + "\n")


if __name__ == "__main__":
    main()
