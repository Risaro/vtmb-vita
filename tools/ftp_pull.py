#!/usr/bin/env python3
"""Downloads a folder tree from a Vita over FTP (VitaShell's server), the mirror of
ftp_push.py: same connection, same size-based skip so a broken run just resumes.
Folder names flattened with '#' below the root (plat_vita.c plat_fix_case, folders
past VITA_MAXD joined into the 8th) are split back into real folders, so the local
tree looks like the PC one.

  ftp_pull.py <host:port> <remote dir> <local dir>

Remote dirs look like /ux0:/vtmb. The game data then lands as ./game/{Bin,Vampire,...}.
"""
import ftplib
import os
import sys
import time

VITA_MAXD = int(os.environ.get("VITA_MAXD", "8"))


def connect(hostport):
    host, port = hostport.split(":")
    f = ftplib.FTP()
    f.connect(host, int(port), timeout=60)
    f.login()
    f.set_pasv(True)
    return f


def unflatten(relparts):
    """['a','b#c','d'] -> ['a','b','c','d']; '#' joins past VITA_MAXD on the console."""
    out = []
    for p in relparts:
        if "#" in p:
            out.extend(p.split("#"))
        else:
            out.append(p)
    return out


def list_dir(f, d):
    """[(name, size, is_dir)] from one LIST. VitaShell prints the 9-field UNIX LIST."""
    lines = []
    f.retrlines("LIST " + d, lines.append)
    entries = []
    for l in lines:
        p = l.split(None, 8)
        if len(p) != 9 or p[0][0] not in "dl-":
            continue
        name = p[8].strip()
        if name in (".", ".."):
            continue
        entries.append((name, int(p[4]), p[0].startswith("d")))
    return entries


def main():
    hostport, remote, local = sys.argv[1], sys.argv[2].rstrip("/"), sys.argv[3]
    os.makedirs(local, exist_ok=True)
    f = connect(hostport)
    jobs = []          # (remote path, local path, size)
    total = 0

    def reconnect():
        nonlocal f
        try:
            f.close()
        except Exception:
            pass
        f = connect(hostport)

    def list_with_retry(rdir):
        for attempt in range(5):
            try:
                return list_dir(f, rdir)
            except ftplib.all_errors as e:
                print(f"LIST {rdir} (try {attempt + 1}): {e}", flush=True)
                time.sleep(3)
                reconnect()
        print(f"LIST {rdir}: giving up", flush=True)
        return []

    def walk(rdir, ldir):
        nonlocal total
        for name, size, is_dir in list_with_retry(rdir):
            rp = rdir + "/" + name
            lp = os.path.join(ldir, *unflatten([name])) if is_dir else os.path.join(ldir, name)
            if is_dir:
                os.makedirs(lp, exist_ok=True)
                walk(rp, lp)
            else:
                if os.path.exists(lp) and os.path.getsize(lp) == size:
                    continue
                jobs.append((rp, lp, size))
                total += size

    walk(remote, local)
    print(f"{len(jobs)} files to fetch, {total / 2**30:.2f} GiB", flush=True)
    done = got = 0
    last = 0
    t0 = time.time()
    for rp, lp, size in jobs:
        for attempt in range(5):
            try:
                os.makedirs(os.path.dirname(lp), exist_ok=True)
                with open(lp, "wb") as fh:
                    f.retrbinary(f"RETR {rp}", fh.write, blocksize=1 << 20)
                got += size
                break
            except ftplib.all_errors as e:
                print(f"retry {rp}: {e}", flush=True)
                time.sleep(3)
                try:
                    f.close()
                except Exception:
                    pass
                f = connect(hostport)
        else:
            print(f"FAILED {rp}", flush=True)
        done += size
        if done - last >= 50 << 20 or done == total:
            last = done
            el = time.time() - t0
            rate = got / el / 2**20 if el > 0 else 0
            print(f"{done / 2**30:.2f}/{total / 2**30:.2f} GiB, {rate:.1f} MiB/s", flush=True)
    f.quit()
    print("DONE", flush=True)


if __name__ == "__main__":
    main()