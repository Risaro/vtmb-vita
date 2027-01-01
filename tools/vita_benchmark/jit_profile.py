#!/usr/bin/env python3
"""Vita3K time by guest function, from tools/vita_benchmark/jit_sample.c and the emulator's perf map.

  jit_profile.py <samples.txt> <perf map> <vtmb.elf> <nm> [--blocks SYMBOL] [--top N] [--json out]

Self time only, host microseconds of the emulator: a ranking of leads, not times of the Vita.
Names carry their module (from the order of the input objects in the ELF, as the guest addresses repeat)."""
import argparse, bisect, collections, json, re, subprocess

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('samples'); p.add_argument('map'); p.add_argument('elf'); p.add_argument('nm')
p.add_argument('--blocks'); p.add_argument('--top', type=int, default=60); p.add_argument('--json'); p.add_argument('--delta', type=lambda s: int(s, 0), default=None)
a = p.parse_args()

syms = []
mod = ''
for line in subprocess.run([a.nm, '-a', '-p', a.elf], capture_output=True, text=True, check=True).stdout.splitlines():
    f = line.split()
    if len(f) == 2 and f[0] == 'a': mod = re.sub(r'(\.h)?\.ll$|\.c$', '', f[1]); continue
    if len(f) != 3: continue
    if f[1] == 'a': mod = re.sub(r'\.part\d+.*|\.o$|\.c$', '', f[2]); continue
    if f[1] in 'tTwW' and not f[2].startswith('$'):
        syms.append((int(f[0], 16) & ~1, f[2], mod if f[1] in 'tw' else ''))
syms.sort(key=lambda s: s[0])
starts = [s[0] for s in syms]

jit = {}
for line in open(a.map):
    f = line.split()
    if len(f) < 3: continue
    jit[int(f[0], 16)] = (int(f[1], 16), f[2])
keys = sorted(jit)

threads, names = collections.Counter(), {}
rows = collections.defaultdict(collections.Counter)
for line in open(a.samples):
    if line[0] == '#':
        f = line.split(None, 3)
        if f[1].isdigit(): names[int(f[1])] = f[3].strip()
        continue
    t, ip = line.split(); t = int(t); ip = int(ip, 16); threads[t] += 1
    i = bisect.bisect_right(keys, ip) - 1
    at = None
    if i >= 0 and ip < keys[i] + jit[keys[i]][0]: at = jit[keys[i]][1]
    rows[t][at] += 1
print({names.get(t, t): n for t, n in threads.most_common()})

def guest(tag):
    m = re.match(r'a32_[a-z]*([0-9A-F]{8})_', tag or '')
    return int(m.group(1), 16) if m else None

def find(addr):
    i = bisect.bisect_right(starts, addr) - 1
    return syms[i] if i >= 0 and addr - syms[i][0] < 65536 else (addr, '?', '')
delta = a.delta
result = {}
for t, n in threads.most_common():
    if not any(guest(k) for k in rows[t]): continue
    fn = collections.Counter(); blocks = collections.Counter(); other = 0
    for tag, c in rows[t].items():
        g = guest(tag)
        if g is None: other += c; continue
        s = find(g - (delta or 0)); key = (s[2] + ':' + s[1]) if s[2] else s[1]
        fn[key] += c; blocks[(key, g - (delta or 0))] += c
    print(f'\n== {names.get(t, t)}: {n} samples, host code outside blocks {100 * other / n:.1f}%')
    for k, c in fn.most_common(a.top): print(f'{100 * c / n:6.2f}%  {c:6d}  {k}')
    result[names.get(t, t)] = dict(samples=n, outside=other, functions=dict(fn))
    if a.blocks:
        for (k, g), c in sorted(blocks.items(), key=lambda x: x[0][1]):
            if k.endswith(a.blocks): print(f'   {g:08x} {c}')
if a.json: json.dump(result, open(a.json, 'w'))
