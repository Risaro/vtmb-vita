#!/usr/bin/env python3
"""Tables for bridge.cpp: tables.py <module> <original 1.2 dll> <out>.
Denies the functions our DLL has changed (Unofficial Patch, tools/patch_pe.py) and the ones
the runtime already hooks, so none of those edits is lost."""
import glob, os, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from regs import regs
H = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
m, orig, out = sys.argv[1:4]
cfg = f'{H}/reference/vampire-decomp/' + ('client/' if m == 'client' else '') + 'config'


def pe(p):
    d = open(p, 'rb').read()
    q = struct.unpack_from('<I', d, 0x3c)[0]
    b = struct.unpack_from('<I', d, q + 52)[0]
    o = q + 24 + struct.unpack_from('<H', d, q + 20)[0]
    r = []
    for i in range(struct.unpack_from('<H', d, q + 6)[0]):
        n, vs, rva, rs, ro = struct.unpack_from('<8sIIII', d, o + 40 * i)
        r.append((n.rstrip(b'\0').decode(), b + rva, vs, d[ro:ro + rs]))
    return r


A, B = pe(f'{H}/build/{m}/{m}.pe'), pe(orig)
text = A[0]
diff = {x[1] + i for x, y in zip(A, B) for i in range(min(len(x[3]), len(y[3]))) if x[3][i] != y[3][i]}
hooks = set()
for f in glob.glob(f'{H}/modules/{m}/*.sci') + glob.glob(f'{H}/reference/Bloodlines-MacOS-Metal/modules/{m}/*.sci'):
    if 'ignored' not in f:
        hooks |= {int(x, 16) for x in re.findall(r'^loc_([0-9A-Fa-f]+)', open(f).read(), re.M)}


def imports(p):
    """IAT cell -> the symbol the recompiled code calls (gen_extern.py's spelling)."""
    d = open(p, 'rb').read()
    q = struct.unpack_from('<I', d, 0x3c)[0]
    b = struct.unpack_from('<I', d, q + 52)[0]
    o = q + 24 + struct.unpack_from('<H', d, q + 20)[0]
    S = [struct.unpack_from('<8sIIII', d, o + 40 * i) for i in range(struct.unpack_from('<H', d, q + 6)[0])]
    at = lambda r: next(r - s[2] + s[4] for s in S if s[2] <= r < s[2] + max(s[1], s[3]))
    z = lambda x: d[x:d.index(b'\0', x)].decode()
    x = at(struct.unpack_from('<I', d, q + 24 + 96 + 8)[0])
    while (a := struct.unpack_from('<5I', d, x))[3]:
        x += 20
        dll, t, k = z(at(a[3])).rsplit('.', 1)[0], at(a[0] or a[4]), 0
        while (v := struct.unpack_from('<I', d, t + 4 * k)[0]):
            if not v >> 31:
                n = z(at(v) + 2)
                e = ''.join({'_': '__', '?': '_q', '@': '_a', '$': '_d'}.get(c, c) for c in n)
                yield b + a[4] + 4 * k, [f'{dll}_{e}', f'{dll.lower()}_{e}', f'imp_{n}', f'imp_{e}']
            k += 1


LAB = re.compile(r'@loc_([0-9A-F]+) = .*alias i8, i8\* (?:getelementptr \(i8, i8\* )?bitcast \(%\w+\* @_(\w+) to i8\*\)(?:, i32 (\d+)\))?')
blk = []
for l in open(f'{cfg}/blocks.txt'):
    p = l.split()
    if len(p) == 5 and p[2] == 'b':
        blk.append((int(p[0], 16), int(p[1], 16), p[3]))
with open(out, 'w') as w:
    decl, size, base = set(), {}, {}
    for l in open(f'{H}/build/{m}/{m}.ll', errors='replace'):
        if l.startswith('@_') and (g := re.match(r'@_(\w+) = private', l)):
            s = next((x for x in A if x[0].lstrip('.') == g[1]), None)
            if s:
                size[g[1]] = s[1] + s[2]
            elif (g := re.match(r'@(\w+) = external', l)):
                decl.add(g[1])
        elif l.startswith('@loc_') and (g := LAB.match(l)):
            base.setdefault(g[2], set()).add(int(g[1], 16) - int(g[3] or 0))
        elif l.startswith('@') and (g := re.match(r'@(\w+) = external', l)):
            decl.add(g[1])
        elif l.startswith('declare ') and (g := re.search(r'@(\w+)\(%_cpu', l)):
            decl.add(g[1])
        elif l.startswith('define ') and (g := re.search(r'@loc_([0-9A-F]+)\(', l)):
            w.write(f'proc {g[1]}\n')
    for n, b in base.items():  # .rdata comes out without its import table
        assert len(b) == 1, (n, b)
        w.write(f'sec {n} {min(b):x} {size[n] - min(b):x}\n')
    miss = 0
    argc = {g[1]: 4 * int(g[2]) for g in re.finditer(r'^\w+!(\w+)\s+(\d+)\s+stdcall', open(f'{H}/runtime/imports.def').read(), re.M)}
    for a, ns in imports(f'{H}/build/{m}/{m}.pe'):
        n = next((n for n in ns if n in decl), None)
        miss += n is None
        w.write(f'imp {a:x} {n or "-"} {argc.get((n or "").removeprefix("imp_"), -1)}\n')
    roots = {b[0] for b in blk}
    for l in open(f'{cfg}/addresses.txt'):
        if not l.startswith('#'):
            a, n = l.split()
            if text[1] <= int(a, 16) < text[1] + len(text[3]):
                roots.add(int(a, 16))
            w.write(f'sym {n} {a}\n')
    for a, s, t in blk:
        w.write(f'blk {a:x} {t}\n')
        code = text[3][a - text[1]:a - text[1] + s]
        ref = any(struct.unpack_from('<I', code, i)[0] & ~3 in diff or struct.unpack_from('<I', code, i)[0] in diff
                  for i in range(max(0, len(code) - 3)))
        if ref or any(a <= x < a + s for x in diff) or any(a <= x < a + s for x in hooks):
            w.write(f'deny {a:x}\n')
    for i in range(len(text[3]) - 5):
        if text[3][i] == 0xE9:
            t = (text[1] + i + 5 + struct.unpack_from('<i', text[3], i + 1)[0]) & 0xffffffff
            if m == 'vampire' and i < 17600 * 5 + 16 and text[1] <= t < text[1] + len(text[3]):
                w.write(f'stub {text[1] + i:x} {t:x}\n')
    live, used, stk, pops, calls, leas, nested = regs(f'{H}/build/{m}/{m}.pe', roots)
    for a, k in live.items():
        if k:
            w.write(f'live {a:x} {k}\n')
    for a, n, t in blk:
        if nested(a, n):
            w.write(f'amb {a:x}\n')
        if c := calls(a, n):
            w.write(f'cal {a:x} ' + ' '.join(f'{x:x}' for x in sorted(c)) + '\n')
    for a, k in leas.items():
        w.write(f'lea {a:x} ' + ' '.join(str(-x) for x in sorted(k)) + '\n')
    for a, k in stk.items():
        if k:
            w.write(f'stk {a:x} {k}\n')
    for a in roots:
        if pops.get(a) is not None:
            w.write(f'pop {a:x} {pops[a]}\n')
    for a in used:
        w.write(f'used {a:x}\n')
    print(f'{m}: imports without a symbol {miss}, implicit registers {sum(1 for k in live.values() if k)}, result used {len(used)}')
