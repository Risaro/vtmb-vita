#!/usr/bin/env python3
"""Summarize one complete BL_TREE shadow-stack sample window.

python3 tools/vita_benchmark/tree.py log.txt vtmb.elf output.json

Each lane is normalized by all sampler ticks, including uncovered samples.
Times estimate stack residency, including waits. They do not measure CPU time.
Recursive entries are counted once per tick by bl_tree.c. Inclusive rows
overlap and the two lanes execute concurrently. Self attribution is relative
to the instrumented frames, so an uninstrumented callee inherits its caller.
"""
import argparse
from collections import defaultdict
import json
import os
from pathlib import Path
import re
import subprocess

HEX = r"((?:0[xX])?[a-fA-F0-9]{1,8})"
BASE = re.compile(r"\[tree\] base " + HEX + r" us (\d+) frames (\d+)")
COUNTERS = ("ticks", "empty", "unstable", "deep", "full", "unmatched", "mismatch")
LANE = re.compile(r"\[tree\] lane ([01])" + "".join(" " + k + r" (\d+)" for k in COUNTERS))
FUNCTION = re.compile(r"\[tree-fn\] ([01]) " + HEX + r" (\d+) (\d+)")
END = re.compile(r"\[tree\] end rows (\d+)")
NAMES = ("game", "render")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def parse(text):
    lanes, rows = [], []
    base = None
    ended = False
    for line in text.splitlines():
        # Accept the game's own log and timestamped emulator copies.
        start = re.search(r"\[tree(?:-fn)?\]", line)
        if not start:
            continue
        line = line[start.start():].strip()
        require(not ended, "multiple or trailing tree records")
        if m := BASE.fullmatch(line):
            require(base is None, "duplicate tree header")
            base, us, frames = int(m[1], 16), int(m[2]), int(m[3])
            require(base > 1 and us > 0 and frames == 180, "invalid tree window")
        elif m := LANE.fullmatch(line):
            require(base is not None and int(m[1]) == len(lanes), "missing or out-of-order tree lane")
            lanes.append(dict(zip(COUNTERS, map(int, m.groups()[1:]))))
            rows.append({})
        elif m := FUNCTION.fullmatch(line):
            require(int(m[1]) == len(lanes)-1, "function outside its tree lane")
            raw, inc, own = int(m[2], 16), int(m[3]), int(m[4])
            require(raw > 1 and raw not in rows[-1], "invalid or duplicate function address")
            require(0 <= own <= inc and inc > 0, "invalid inclusive or self count")
            rows[-1][raw] = (inc, own)
        elif m := END.fullmatch(line):
            require(len(lanes) == 2 and int(m[1]) == sum(map(len, rows)), "tree row count mismatch")
            ended = True
        else:
            raise ValueError("malformed tree record: "+line[:160])
    require(ended, "missing or incomplete tree dump")
    require(lanes[0]["ticks"] == lanes[1]["ticks"] > 0, "missing or unequal tree ticks")
    for counters, records in zip(lanes, rows):
        available = counters["ticks"] - sum(counters[k] for k in ("empty", "unstable", "deep"))
        # A table overflow may record some inclusive rows but no leaf.
        require(sum(own for inc, own in records.values()) == available-counters["full"],
                "tree self counts do not account for all sampled ticks")
        require(all(inc <= available for inc, own in records.values()), "invalid inclusive count")
    return base & ~1, us, frames, lanes, rows


def symbols(elf):
    sdk = Path(os.environ.get("VITASDK", Path.home()/"vitasdk"))
    listing = subprocess.check_output([sdk/"bin"/"arm-vita-eabi-nm", "-n", elf],
                                      text=True, errors="replace")
    names = defaultdict(set)
    anchors = set()
    for address, name in re.findall(r"^([0-9a-fA-F]+) [tTwW] (\S+)$", listing, re.M):
        pc = int(address, 16) & ~1  # nm may retain the Thumb bit
        names[pc].add(name)
        if name == "bl_tree_frame":
            anchors.add(pc)
    require(len(anchors) == 1, "expected one bl_tree_frame symbol in the matching ELF")
    return anchors.pop(), names


def summarize(text, elf):
    base, us, frames, lanes, rows = parse(text)
    anchor, names = symbols(elf)
    slide = base - anchor
    ms = us / 1000 / frames
    result = dict(frames=frames, elapsed_us=us, ms_per_frame=ms, aslr_delta=slide,
                  source="sampled instrumented stacks including waits", lanes={}, warnings=[])
    for lane, counters, records in zip(NAMES, lanes, rows):
        ticks = counters["ticks"]
        grouped = {"guest": [], "native": []}
        unresolved = []
        covered = 0
        for raw, (inc, own) in records.items():
            kind = "guest" if raw & 1 else "native"
            pc = ((raw & ~1) - slide) & 0xffffffff
            labels = sorted(names.get(pc, ()))
            row = dict(symbol=labels[0] if labels else "unknown", elf_address=f"0x{pc:08x}",
                       inclusive=inc, self=own, inclusive_ms_per_frame=ms*inc/ticks,
                       exclusive_ms_per_frame=ms*own/ticks)
            if len(labels) > 1:
                row["aliases"] = labels[1:]
            if not labels:
                unresolved.append(dict(kind=kind, **row))
            grouped[kind].append(row)
            covered += own
        unknown = sum(r["self"] for r in unresolved)
        rank = lambda r: (-r["self"], -r["inclusive"], r["elf_address"])
        out = dict(counters, coverage_pct=100*covered/ticks, unresolved_self=unknown,
                   resolved_coverage_pct=100*(covered-unknown)/ticks,
                   uncovered_ms_per_frame=ms*(ticks-covered)/ticks,
                   unresolved=sorted(unresolved, key=rank))
        for kind, group in grouped.items():
            out["top_"+kind] = sorted(group, key=rank)[:20]
            out[kind+"_self"] = sum(r["self"] for r in group)
        result["lanes"][lane] = out
        if unresolved:
            result["warnings"].append(f"{lane} has {len(unresolved)} unresolved addresses. Check the ELF.")
        for field in ("empty", "unstable", "deep", "full", "unmatched", "mismatch"):
            if counters[field]:
                result["warnings"].append(f"{lane} {field} count {counters[field]}")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        require(args.output.resolve() not in {args.log.resolve(), args.elf.resolve()},
                "output must be separate from the log and ELF")
        report = summarize(args.log.read_text(errors="replace"), args.elf)
        args.output.write_text(json.dumps(report, indent=2)+"\n")
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))
