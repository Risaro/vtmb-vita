#!/usr/bin/env python3
"""Uploads files/folders to a Vita over VitaShell's FTP, skipping files already there
with the same size (so a broken run just resumes).

  ftp_push.py <host:port> <local path> <remote dir> [<local path> <remote dir> ...]

Remote dirs look like /ux0:/data/vtmb/game. Progress goes to stdout every 50 MB.
"""
import ftplib
import os
import sys
import time


def connect(hostport):
    host, port = hostport.split(":")
    f = ftplib.FTP()
    f.connect(host, int(port), timeout=60)
    f.login()
    f.set_pasv(True)
    return f


def ensure_dir(f, path, made):
    parts = [p for p in path.split("/") if p]
    cur = ""
    for p in parts:
        cur += "/" + p
        if cur in made:
            continue
        try:
            f.mkd(cur)
        except ftplib.error_perm:
            pass
        made.add(cur)


def remote_sizes(f, d):
    sizes = {}
    try:
        lines = []
        f.retrlines("LIST " + d, lines.append)
        for l in lines:
            p = l.split(None, 8)
            if len(p) == 9 and not l.startswith("d"):
                sizes[p[8]] = int(p[4])
    except ftplib.all_errors:
        pass
    return sizes


VITA_ROOT = os.environ.get("VITA_ROOT", "")
VITA_MAXD = int(os.environ.get("VITA_MAXD", "8"))


def vita_dir(rdir):
    """plat_vita.c plat_fix_case: below VITA_ROOT, folders past VITA_MAXD are joined with '#'."""
    if not VITA_ROOT or not rdir.startswith(VITA_ROOT + "/"):
        return rdir
    parts = rdir[len(VITA_ROOT) + 1:].split("/")
    if len(parts) > VITA_MAXD:
        parts = parts[:VITA_MAXD - 1] + ["#".join(parts[VITA_MAXD - 1:])]
    return VITA_ROOT + "/" + "/".join(parts)


def main():
    hostport = sys.argv[1]
    pairs = list(zip(sys.argv[2::2], sys.argv[3::2]))
    jobs = []
    for local, remote in pairs:
        local = os.path.abspath(local)
        if os.path.isfile(local):
            jobs.append((local, remote.rstrip("/"), os.path.basename(local)))
            continue
        base = os.path.basename(local)
        for root, _, files in os.walk(local):
            rel = os.path.relpath(root, local)
            rdir = remote.rstrip("/") + "/" + base + ("" if rel == "." else "/" + rel.replace(os.sep, "/"))
            for n in sorted(files):
                jobs.append((os.path.join(root, n), vita_dir(rdir), n))
    total = sum(os.path.getsize(j[0]) for j in jobs)
    print(f"{len(jobs)} files, {total / 2**30:.2f} GiB", flush=True)
    f = connect(hostport)
    made, cache = set(), {}
    done = sent = 0
    last = 0
    t0 = time.time()
    for path, rdir, name in jobs:
        size = os.path.getsize(path)
        for attempt in range(5):
            try:
                if rdir not in cache:
                    ensure_dir(f, rdir, made)
                    cache[rdir] = remote_sizes(f, rdir)
                if cache[rdir].get(name) == size:
                    break
                with open(path, "rb") as fh:
                    f.storbinary(f"STOR {rdir}/{name}", fh, blocksize=1 << 20)
                sent += size
                break
            except ftplib.all_errors as e:
                print(f"retry {name}: {e}", flush=True)
                time.sleep(3)
                try:
                    f.close()
                except Exception:
                    pass
                f = connect(hostport)
        else:
            print(f"FAILED {path}", flush=True)
        done += size
        if done - last >= 50 << 20 or done == total:
            last = done
            el = time.time() - t0
            rate = sent / el / 2**20 if el > 0 else 0
            print(f"{done / 2**30:.2f}/{total / 2**30:.2f} GiB, {rate:.1f} MiB/s", flush=True)
    f.quit()
    print("DONE", flush=True)


if __name__ == "__main__":
    main()
