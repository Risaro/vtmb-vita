#!/usr/bin/env python3
"""Peels the Vita's lock screen away over VitaCompanion (no passcode handling).  vita_unlock.py <ip>"""
import socket, sys, time

def cmd(c):  # one line per connection
    with socket.create_connection((sys.argv[1], 1338), timeout=8) as s:
        s.settimeout(8)
        s.sendall((c + "\n").encode())
        time.sleep(0.3)
        return s.recv(4096).decode("utf-8", "replace").strip().replace("\n", " ")

print(cmd("screen on"))
time.sleep(1.5)
print(cmd("press front-touch 0 1770 210; wait 300ms; press front-touch 0 1600 330; wait 100ms; press front-touch 0 1400 450; wait 100ms; press front-touch 0 1200 550; wait 300ms"))
print(cmd("press front-touch 0 900 700; wait 100ms; press front-touch 0 600 850; wait 100ms; press front-touch 0 250 980; wait 200ms; release all"))
