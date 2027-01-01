"""Summarize one Vita log. Values are sampled extrema, never summed across pools.

The kernel reports unreserved memory. The guest heap and GXM pools are
reservations. Texture, buffer and target bytes overlap GXM pool usage. GXM's
second usage counter includes both main and spare contiguous RAM. Missing
counters are None. A false event flag means no matching log, not proof of
safety. Scratch warning lines are capped and overlap the interval counters.
"""
import json
import re
import sys
from pathlib import Path


def summarize(text):
    def records(pattern):
        return [tuple(map(int, match.groups())) for match in re.finditer(pattern, text)]

    def peak(pattern):
        return max((n for n, in records(pattern)), default=None)

    boot = records(r"\[mem\] free user RAM (\d+) MB, CDRAM (\d+) MB, phycont (\d+) MB")
    pools = records(r"\[gxm\] renderer up: (\d+) KiB of CDRAM, (\d+) KiB of RAM")
    kernel = records(r"\[mem\] newlib used (\d+) KiB, kernel free user (\d+) KiB, "
                     r"CDRAM (\d+) KiB, phycont (\d+) KiB")
    frame = records(r"\[gxm\] frame .*?; (\d+) \+ (\d+) KiB used: textures (\d+), "
                    r"buffers (\d+) \(\d+\), targets (\d+), waiting (\d+)")
    scratch = records(r"\[scratch\] (\d+) flushes, (\d+) KiB peak")
    geom = records(r"\[geometry\] (\d+) evicted, (\d+) restored, (\d+) KiB backed")
    paging = records(r"\[paging\] frame (\d+) slots (\d+) saved_steps (\d+)")
    oom = re.search(
        r"\[heap\] full asking|\[gxm\] (?:out of GPU memory|no room for a |.*no memory for)"
        r"|bloodlines runtime: (?:out of (?:guest )?memory|no memory|could not reserve the guest heap"
        r"|cannot (?:reserve GXM CDRAM|create pressure arena|restore \d+ bytes of static geometry))", text)
    pressure = re.search(r"\[mem\] pressure:|\[gxm\] mapped \d+ MiB spare|"
                         r"\[geometry\] (?:paging|cannot back)", text)
    result = {
        "initial_free_user_mib": boot[0][0] if boot else None,
        "initial_free_cdram_mib": boot[0][1] if boot else None,
        "initial_guest_heap_mib": peak(r"\[heap\] \d+ blocks, (\d+) MiB"),
        "guest_cdram_mib": peak(r"\[mem\] guest heap block (\d+) MB from CDRAM"),
        "cdram_pool_reserved_kib": pools[0][0] if pools else None,
        "main_pool_reserved_kib": pools[0][1] if pools else None,
        "spare_phycont_mapped_mib": peak(r"\[gxm\] mapped (\d+) MiB spare"),
        "newlib_peak_kib": max((row[0] for row in kernel), default=None),
        "compiler_peak_kib": peak(r"\[gxm\] shader \w+ \d+ ms, peak (\d+) KiB"),
        "scratch_flushes": sum(row[0] for row in scratch) if scratch else None,
        "scratch_peak_kib": max((row[1] for row in scratch), default=None),
        "scratch_warning_lines": text.count("[gxm] a frame filled its "),
        "pressure_logged": bool(pressure or oom or any(row[0] for row in geom)),
        "oom_logged": bool(oom),
        "gpu_failures_lower_bound": peak(r"\[gxm\] out of GPU memory: .*?\((\d+) times\)"),
    }
    for i, name in enumerate(("user", "cdram", "phycont"), 1):
        result[f"min_free_{name}_kib"] = min((row[i] for row in kernel), default=None)
    for i, name in enumerate(("cdram_pool", "mapped_pool", "textures", "buffers", "targets")):
        result[f"{name}_peak_kib"] = max((row[i] for row in frame), default=None)
    for i, name in enumerate(("evictions", "restores", "backed_peak_kib")):
        result[f"geometry_{name}"] = max((row[i] for row in geom), default=None)
    result["geometry_saved_steps"] = paging[-1][2] if paging else None
    result["geometry_backed_slots"] = paging[-1][1] if paging else None
    return result


if __name__ == "__main__":
    for name in sys.argv[1:]:
        print(json.dumps({name: summarize(Path(name).read_text(errors="replace"))}, indent=2))
