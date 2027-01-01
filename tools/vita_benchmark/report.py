#!/usr/bin/env python3
"""Measure (start,end] from BL_BENCH=1 logs. Comparisons exit 1 on regression.

Frame times are intervals between GXM presents. Render and present are elapsed
render-thread times. Queue and scratch metrics use complete 60-frame blocks in the window.
Other diagnostics cover the full capture. Bulk I/O stalls are lower bounds.
Incomplete windows have no FPS estimate. Failed runs are excluded from comparisons.
"""
import argparse
import json
import math
import re
from pathlib import Path
from statistics import fmean, median

if __package__:
    from . import memory, phase, shaders
else:
    import memory, phase, shaders

METRICS = ("fps_avg", "fps_median", "fps_1pct_low", "frame_ms", "p95_ms", "p99_ms",
           "worst_ms", "draws", "triangles", "render_ms", "present_ms")
BULK = re.compile(r"\[io\] bulk (\d+) calls (\d+) bytes (\d+) us (\d+) stalls (\d+) stall_us (\d+) max_us")
PLAY = ("CITY", "BEACH", "HIGH_OBJECT_DENSITY", "HIGH_OVERDRAW")


def _measure(rows):
    dt, render, draws, triangles, present = zip(*rows)
    times = sorted(dt)
    n = len(times)
    # Nearest-rank percentiles. 1% low uses the mean duration of the slowest
    # ceil(N/100) frames. FPS median is the median of instantaneous rates.
    return dict(fps_avg=1e6 / fmean(times), fps_median=median(1e6 / t for t in times),
                fps_1pct_low=1e6 / fmean(times[-math.ceil(n / 100):]),
                frame_ms=fmean(times) / 1000, p95_ms=times[math.ceil(.95 * n) - 1] / 1000,
                p99_ms=times[math.ceil(.99 * n) - 1] / 1000, worst_ms=times[-1] / 1000,
                draws=fmean(draws), triangles=fmean(triangles),
                render_ms=fmean(render) / 1000, present_ms=fmean(present) / 1000)


def _subsystems(lines, start, end):
    blocks = range(((start + 59) // 60 + 1) * 60, end + 1, 60)
    gxm = None
    specialization, staging, visits, slow_draws, bypass = [], [], [], [], []
    scratch, queue, sync, uniforms, methods = [], [], [], [], []
    for line in lines:
        if m := re.search(r"\[bypass\] frame (\d+) skipped (\d+)", line):
            if int(m[1]) in blocks:
                bypass.append((int(m[1]), int(m[2])))
        if m := re.search(r"\[gxm\] frame (\d+):", line):
            gxm = int(m[1])
        if m := re.search(r"\[scratch\] (\d+) flushes, (\d+) KiB peak, (\d+) KiB uniforms", line):
            if gxm in blocks:
                scratch.append((gxm, *map(int, m.groups())))
        if m := re.search(r"\[sync\] overflow (\d+) us, segment (\d+) waits (\d+) us", line):
            if gxm in blocks:
                sync.append((gxm, *map(int, m.groups())))
        if m := re.search(r"\[uniform\] reused (\d+) buffers, saved (\d+) KiB", line):
            if gxm in blocks:
                uniforms.append((gxm, *map(int, m.groups())))
        if m := re.search(r"\[uniform\] avoided (\d+) staging bytes", line):
            if gxm in blocks:
                staging.append((gxm, int(m[1])))
        if m := re.search(r"\[shader\] (\d+) specialized, (\d+) eligible", line):
            if gxm in blocks:
                specialization.append((gxm, *map(int, m.groups())))
        if "[d3d] frame=" in line:
            values = {k:int(v) for k,v in re.findall(r"(\w+)=(\d+)", line)}
            if values.pop("window", None) == 60 and values.get("frame") in blocks:
                methods.append(values)
        if m := re.search(r"\[drawmax\] frame (\d+) us (\d+) type (\d+) count (\d+) vs (\d+) ps (\d+)", line):
            if gxm in blocks and gxm - 60 < int(m[1]) <= gxm:
                slow_draws.append((gxm, *map(int, m.groups())))
        if m := re.search(r"\[visits\] frame (\d+) slots (\d+) checks (\d+) hits (\d+)", line):
            if int(m[1]) in blocks:
                visits.append(tuple(map(int, m.groups())))
        if m := re.search(r"\[queue\] (\d+) bytes (\d+) count/us space \d+/(\d+) frame \d+/(\d+) "
                          r"drain \d+/(\d+) image \d+/(\d+) stream \d+/(\d+)", line):
            if int(m[1]) in blocks:
                queue.append(tuple(map(int, m.groups())))
    result = {}
    if bypass and [r[0] for r in bypass] == list(blocks) and all(v for _,v in bypass):
        result["bypassed_draws_per_frame"] = fmean(r[1] for r in bypass)/60
    if scratch and [r[0] for r in scratch] == list(blocks):
        result.update(scratch_flushes=sum(r[1] for r in scratch),
                      scratch_peak_kib=max(r[2] for r in scratch),
                      uniforms_kib_per_frame=fmean(r[3] for r in scratch))
    if slow_draws and [r[0] for r in slow_draws] == list(blocks):
        _, frame, us, primitive, count, vs, ps = max(slow_draws, key=lambda row: row[2])
        result["longest_draw"] = dict(frame=frame, ms=us/1000, primitive=primitive, count=count,
                                      vertex_shader=vs, pixel_shader=ps)
    if visits and [r[0] for r in visits] == list(blocks) and all(
            r[1] == visits[0][1] and r[2] >= r[3] for r in visits):
        result.update(cache_slots=visits[0][1], cache_checks_per_frame=fmean(r[2] for r in visits)/60,
                      cache_locked_checks_per_frame=fmean(r[2]-r[3] for r in visits)/60)
    if queue and [r[0] for r in queue] == list(blocks):
        result["queue_bytes_per_frame"] = fmean(r[1] for r in queue) / 60
        for i, why in enumerate(("space", "frame", "drain", "image", "stream"), 2):
            result["queue_" + why + "_wait_ms"] = fmean(r[i] for r in queue) / 60000
    if sync and [r[0] for r in sync] == list(blocks):
        result.update(overflow_wait_ms=fmean(r[1] for r in sync)/60000,
                      segment_waits=sum(r[2] for r in sync),
                      segment_wait_ms=fmean(r[3] for r in sync)/60000)
    if uniforms and [r[0] for r in uniforms] == list(blocks):
        result.update(reused_vs_buffers_per_frame=fmean(r[1] for r in uniforms)/60,
                      saved_vs_kib_per_frame=fmean(r[2] for r in uniforms)/60)
    if staging and [r[0] for r in staging] == list(blocks):
        result["staging_saved_bytes_per_frame"] = fmean(r[1] for r in staging)/60
    if specialization and [r[0] for r in specialization] == list(blocks):
        result.update(specialized_draws_per_frame=fmean(r[1] for r in specialization)/60,
                      eligible_draws_per_frame=fmean(r[2] for r in specialization)/60)
    if methods and [r["frame"] for r in methods] == list(blocks):
        keys = set.intersection(*(set(r) for r in methods)) - {"frame"}
        result["d3d_calls_per_frame"] = {k: fmean(r[k] for r in methods)/60 for k in sorted(keys)}
    if result:
        result.update(start=blocks[0]-60, end=blocks[-1])
    return result or None


def map_loads(text):
    loads = []
    for m in re.finditer(r"\[load\] (?:reading (\S+)\.bsp|camera active) at (\d+) ms", text):
        name, tick = m[1], int(m[2])
        if name:
            if not loads or loads[-1]["map"]!=name or loads[-1]["camera_ms"] is not None:
                loads.append(dict(map=name, read_ms=tick, camera_ms=None, read_to_camera_ms=None))
        elif loads and loads[-1]["camera_ms"] is None and tick>=loads[-1]["read_ms"]:
            loads[-1].update(camera_ms=tick,read_to_camera_ms=tick-loads[-1]["read_ms"])
    return loads


def summarize(text, environment, scenario, build, start=360, end=600):
    if environment not in ("hardware", "vita3k") or start < 1 or end <= start:
        raise ValueError("use hardware or vita3k and 1 <= start < end (first interval unavailable)")
    lines = text.splitlines()
    problems = set()
    rows = []
    last = 0
    camera = None
    maps = []
    budget = 1e6 / 30
    for line in lines:
        if match := re.search(r"\[load\] reading (\S+)\.bsp at ", line):
            if not maps or maps[-1] != match[1]:
                maps.append(match[1])
            if scenario in PLAY and start <= last < end:
                problems.add("load in measurement window")
        if match := re.search(r"\[input\] camera ([01])", line):
            camera = int(match[1])
        if "[bench]" not in line:
            continue
        fields = line.partition("[bench]")[2].split()
        if len(fields) != 31 or not fields[0].isdigit():
            problems.add("malformed benchmark batch")
            continue
        last = int(fields[0])
        if last <= start or last - 30 >= end:
            continue
        if camera == 0 and scenario in PLAY:
            problems.add("inactive camera during gameplay")
        for frame, token in enumerate(fields[1:], last - 29):
            if not start < frame <= end:
                continue
            if frame != start + 1 + len(rows) or not re.fullmatch(r"\d+(,\d+){4}", token):
                problems.add("noncontiguous or malformed frames")
                continue
            row = tuple(map(int, token.split(",")))
            if row[0] == 0:
                problems.add("zero frame interval")
                continue
            rows.append(row)
    complete = len(rows) == end - start
    if not complete:
        problems.add("incomplete frame window")
    crash = bool(re.search(r"\[crash\]|bloodlines runtime:|\[fatal\]", text))
    if crash:
        problems.add("runtime failure")
    mem = memory.summarize(text)
    shader = shaders.audit(lines)
    if scenario in ("CITY", "BEACH") and maps and camera is None:
        problems.add("missing camera activation")
    if mem["oom_logged"]:
        problems.add("memory allocation failure")
    if shader["failed_keys"] or "[gxm] line " in text:
        problems.add("rendering API failure")
    bulk = [tuple(map(int, m)) for m in BULK.findall(text)]
    result = dict(environment=environment, scenario=scenario, build=build,
                  start=start, end=end, frames=len(rows), complete=complete,
                  crash=crash if complete or crash else None, valid=not problems,
                  issues=sorted(problems), subsystems=_subsystems(lines, start, end),
                  maps=maps, map_loads=map_loads(text), memory=mem, game_phases=phase.summarize(text),
                  over_30fps_budget=sum(row[0] > budget for row in rows) if complete else None,
                  shader_compiles=shader, asset_stalls=sum(b[3] for b in bulk) if bulk else None,
                  asset_stall_ms=sum(b[4] for b in bulk) / 1000 if bulk else None,
                  max_bulk_read_ms=max((b[5] / 1000 for b in bulk), default=None),
                  shader_stall_ms=shader["logged_ms"] if shader["logged_attempts"] or
                  shader["compile_attempts_at_last_frame"] == 0 else None,
                  gpu_ms=None, cpu_ms=None, visible_objects=None, culled_objects=None,
                  active_threads=None, ram_kib=None, vram_kib=None)
    result["worst_frame"] = None
    if complete:
        frame, row = max(enumerate(rows, start+1), key=lambda sample: sample[1][0])
        result["worst_frame"] = dict(frame=frame, frame_ms=row[0]/1000, render_ms=row[1]/1000,
                                     draws=row[2], triangles=row[3], present_ms=row[4]/1000)
    config = dict(re.findall(r"^\[config\] (BL_\w+)=(.*)$", text, re.M))
    mode = config.get("BL_BENCH_MODE", "production")
    expected = {"CITY": "sm_hub_1", "BEACH": "sm_pier_1"}.get(scenario)
    active = expected and maps and maps[-1] == expected and camera == 1
    result.update(mode=mode, eligible=bool(mode == "production" and active),
                  native_cpu_ms=None, guest_cpu_ms=None, emulator_overhead_ms=None)
    if expected and maps and maps[-1] != expected:
        result["issues"].append("unexpected gameplay map")
        result["valid"] = False
    result.update(_measure(rows) if complete else dict.fromkeys(METRICS))
    if mode == "no_draw_commands":
        rows_drop = [(int(f),int(c)) for f,c in re.findall(r"\[drop\] frame=(\d+) calls=(\d+)",text)
                     if start < int(f) <= end]
        if (start < 300 or start % 60 or end % 60 or result["draws"] != 0 or result["triangles"] != 0
                or [f for f,c in rows_drop] != list(range(start+60,end+1,60))
                or not rows_drop or not all(c > 0 for f,c in rows_drop)):
            result["valid"] = False
            result["issues"].append("draw producer isolation unconfirmed")
    elif "[drop]" in text:
        result.update(valid=False,eligible=False)
        result["issues"].append("unexpected draw producer bypass")
    if mode == "no_gxm_draws":
        if (start < 300 or start%60 or end%60 or result["draws"]!=0 or result["triangles"]!=0
                or not (result["subsystems"] or {}).get("bypassed_draws_per_frame")):
            result["valid"] = False
            result["issues"].append("GXM draw isolation unconfirmed")
    elif "[bypass]" in text:
        result.update(valid=False,eligible=False)
        result["issues"].append("unexpected draw bypass")
    return result


def compare(before, after, threshold=5):
    """Gate on average FPS, low FPS and tail latency. Threshold is a percent."""
    if not math.isfinite(threshold) or threshold < 0:
        raise ValueError("threshold must be finite and nonnegative")
    if before.get("mode", "production") != after.get("mode", "production"):
        raise ValueError("mismatched diagnostic mode")
    for key in ("environment", "scenario", "start", "end", "maps"):
        if before[key] != after[key]:
            raise ValueError(f"mismatched {key}")
    if not all(run["valid"] and run["complete"] and run["crash"] is False for run in (before, after)):
        raise ValueError("cannot compare failed or invalid runs")
    delta = {key: (after[key] / before[key] - 1) * 100 if before[key] else None for key in METRICS}
    regressions = [k for k in ("fps_avg", "fps_1pct_low", "p95_ms", "p99_ms")
                   if delta[k] * (-1 if k.startswith("fps") else 1) > threshold + 1e-9]
    return dict(before=before, after=after, change_pct=delta, threshold_pct=threshold,
                regressions=regressions)


def markdown(result):
    runs = [result["before"], result["after"]] if "change_pct" in result else [result]
    first = runs[0]
    table = [f"# {first['scenario']} on {first['environment']}", "",
             f"Frames {first['start']+1} through {first['end']}", ""]
    headers = ["Metric"] + [r["build"] for r in runs]
    if len(runs) == 2:
        headers.append("Change (%)")
    table.extend(["| " + " | ".join(headers) + " |", "| --- " * len(headers) + "|"])
    def add_metric(key, values):
        table.append(f"| {key} | " + " | ".join("n/a" if v is None else f"{v:.3f}" for v in values) + " |")

    for key in METRICS:
        values = [r[key] for r in runs]
        if len(runs) == 2:
            values.append(result["change_pct"][key])
        add_metric(key, values)
    for key in ("scratch_flushes", "scratch_peak_kib", "uniforms_kib_per_frame", "queue_bytes_per_frame",
                "staging_saved_bytes_per_frame", "queue_frame_wait_ms", "cache_slots",
                "cache_checks_per_frame", "cache_locked_checks_per_frame",
                "overflow_wait_ms", "segment_wait_ms", "saved_vs_kib_per_frame", "specialized_draws_per_frame"):
        values = [(r["subsystems"] or {}).get(key) for r in runs]
        if all(v is None for v in values):
            continue
        if len(runs) == 2:
            values.append((values[1] / values[0] - 1) * 100 if values[0] and values[1] is not None else None)
        add_metric(key, values)
    table += ["", "Render and present measure elapsed submission and presentation times. "
              "GPU and CPU execution times are unavailable."]
    for run in runs:
        if not run["valid"]:
            table.append("\nInvalid run — " + ", ".join(run["issues"]))
    if len(runs) == 2:
        problems = ", ".join(result["regressions"]) or "none"
        table.append(f"\nRegressions beyond {result['threshold_pct']}% — {problems}")
    return "\n".join(table) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    summary = commands.add_parser("summarize")
    summary.add_argument("log", type=Path)
    summary.add_argument("--environment", required=True, choices=["vita3k", "hardware"])
    summary.add_argument("--scenario", required=True)
    summary.add_argument("--build", required=True)
    summary.add_argument("--start", type=int, default=360)
    summary.add_argument("--end", type=int, default=600)
    diff = commands.add_parser("compare")
    diff.add_argument("before", type=Path)
    diff.add_argument("after", type=Path)
    diff.add_argument("--threshold", type=float, default=5)
    for command in (summary, diff):
        command.add_argument("--json", type=Path)
        command.add_argument("--markdown", type=Path)
    args = parser.parse_args()
    try:
        if args.action == "summarize":
            result = summarize(args.log.read_text(errors="replace"), args.environment, args.scenario,
                               args.build, args.start, args.end)
            failed = not result["valid"]
        else:
            result = compare(json.loads(args.before.read_text()), json.loads(args.after.read_text()),
                             args.threshold)
            failed = bool(result["regressions"])
        data = json.dumps(result, indent=2, allow_nan=False) + "\n"
        if args.json:
            args.json.write_text(data)
        if args.markdown:
            args.markdown.write_text(markdown(result))
        if not args.json and not args.markdown:
            print(data, end="")
        return int(failed)
    except (ValueError, KeyError, OSError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    raise SystemExit(main())
