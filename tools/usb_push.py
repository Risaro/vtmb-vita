#!/usr/bin/env python3
"""Copies game folders onto a Vita memory card mounted over VitaShell USB mode, with the
same deep-folder flattening as tools/ftp_push.py / plat_vita.c plat_fix_case (folders past
VITA_MAXD below the game root joined with '#'). Files already there with the same size are
skipped.

  usb_push.py <card mount> <local dir> [<local dir> ...]   -> <card>/vtmb/<dir name>/...
"""
import os
import shutil
import sys
import time

MAXD = int(os.environ.get("VITA_MAXD", "8"))
card = sys.argv[1]
root = os.path.join(card, "vtmb")

jobs = []
for local in sys.argv[2:]:
    local = os.path.abspath(local)
    base = os.path.basename(local)
    for d, _, files in os.walk(local):
        rel = os.path.relpath(d, local)
        parts = [base] + ([] if rel == "." else rel.split(os.sep))
        if len(parts) > MAXD:
            parts = parts[:MAXD - 1] + ["#".join(parts[MAXD - 1:])]
        for n in files:
            jobs.append((os.path.join(d, n), os.path.join(root, *parts, n)))

total = sum(os.path.getsize(s) for s, _ in jobs)
print(f"{len(jobs)} files, {total / 2**30:.2f} GiB", flush=True)
done = copied = last = 0
t0 = time.time()
for src, dst in jobs:
    size = os.path.getsize(src)
    if not (os.path.exists(dst) and os.path.getsize(dst) == size):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copyfile(src, dst)
        copied += size
    done += size
    if done - last >= 256 << 20 or done == total:
        last = done
        print(f"{done / 2**30:.2f}/{total / 2**30:.2f} GiB, {copied / max(time.time() - t0, 1e-3) / 2**20:.1f} MiB/s",
              flush=True)
print("DONE", flush=True)
