#!/usr/bin/env python3
"""hook_object.py <module> <hooks.txt> <in.o> <out.o>: the functions listed for the module become weak, and each gets a
second name, orig_<name>, for the runtime to call. The code itself is not changed.
A line that ends in "see" only makes the function or variable visible."""
import subprocess
import sys

module, hooks, source, target = sys.argv[1:]
names = {l.split()[1]: l.split()[2:] == ['see'] for l in open(hooks) if l.split()[:1] == [module]}
table = {}
for l in subprocess.run(['arm-vita-eabi-readelf', '-sW', source], check=True, capture_output=True, text=True).stdout.splitlines():
    f = l.split()
    if len(f) == 8 and f[6].isdigit():
        table[f[7]] = int(f[1], 16), int(f[6])
sections = {}
for l in subprocess.run(['arm-vita-eabi-readelf', '-SW', source], check=True, capture_output=True, text=True).stdout.splitlines():
    f = l.replace('[ ', '[').split()
    if f and f[0][:1] == '[' and f[0][1:-1].isdigit():
        sections[int(f[0][1:-1])] = f[1]
args = []
for n, see in names.items():
    if n not in table:
        sys.exit(f'{module}: no function {n}')
    if see:
        args.append(f'--globalize-symbol={n}')
        continue
    value, section = table[n]
    args += [f'--globalize-symbol={n}', f'--weaken-symbol={n}', f'--add-symbol=orig_{n}={sections[section]}:{value:#x},function,global']
subprocess.run(['arm-vita-eabi-objcopy', *args, source, target], check=True)
