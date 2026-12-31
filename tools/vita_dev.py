#!/usr/bin/env python3
"""The Vita over VitaCompanion (FTP on 1337, commands on 1338).

  vita_dev.py find [seconds]         wait for a Vita on this /24 network, print its address
  vita_dev.py <ip> ls <dir>          e.g. ux0:/app/VTMB00001
  vita_dev.py <ip> get <remote> <local>
  vita_dev.py <ip> put <local> <remote>     sent as <remote>.new, checked by size, then renamed
  vita_dev.py <ip> cmd <command...>  launch VTMB00001 | quit VTMB00001 | screen on | nosleep | press | help
"""
import concurrent.futures as cf
import ftplib
import os
import socket
import subprocess
import sys
import time


def up(ip, port=1337, t=0.6):
    try:
        with socket.create_connection((ip, port), t):
            return ip
    except OSError:
        return None


def find(seconds):
    out = subprocess.run(["ip", "-4", "route", "get", "192.168.1.1"], capture_output=True, text=True).stdout
    me = out.split(" src ")[1].split()[0]
    net = me.rsplit(".", 1)[0]
    end = time.time() + seconds
    while True:
        with cf.ThreadPoolExecutor(64) as ex:
            hits = [h for h in ex.map(up, [f"{net}.{i}" for i in range(1, 255) if f"{net}.{i}" != me]) if h]
        if hits:
            print(*hits)
            return 0
        if time.time() > end:
            print("no Vita")
            return 1
        time.sleep(3)


def ftp(ip):
    f = ftplib.FTP()
    f.connect(ip, 1337, timeout=30)
    f.login()
    f.voidcmd("TYPE I")
    return f


def path(p):
    return p if p.startswith("/") else "/" + p


def main(a):
    if a[0] == "find":
        return find(int(a[1]) if len(a) > 1 else 0)
    ip, op = a[0], a[1]
    if op == "cmd":
        with socket.create_connection((ip, 1338), 10) as s:
            s.sendall((" ".join(a[2:]) + "\n").encode())
            s.settimeout(5)
            try:
                print(s.recv(4096).decode("utf-8", "replace").strip())
            except socket.timeout:
                pass
        return 0
    f = ftp(ip)
    if op == "ls":
        f.retrlines("LIST " + path(a[2]))
    elif op == "get":
        with open(a[3], "wb") as o:
            f.retrbinary("RETR " + path(a[2]), o.write, 1 << 16)
        print(os.path.getsize(a[3]), "bytes")
    elif op == "put":
        dst, n, t = path(a[3]), os.path.getsize(a[2]), time.time()
        with open(a[2], "rb") as i:
            f.storbinary(f"STOR {dst}.new", i, 1 << 16)
        got = f.size(dst + ".new")
        if got != n:
            print(f"sent {n} bytes, the Vita has {got}: {dst} not replaced")
            return 1
        try:
            f.delete(dst)
        except ftplib.error_perm:
            pass
        f.rename(dst + ".new", dst)
        print(f"{n} bytes in {time.time() - t:.0f} s")
    f.close()
    return 0


sys.exit(main(sys.argv[1:]))
