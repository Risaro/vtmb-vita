#!/usr/bin/env python3
"""Hooks in the linked Vita ELF, without translating a module again. Run between the link and vita-elf-create.

  hook_elf.py trace <elf> <names out> <module.o> [<module.o> ...] [--skip=<file of symbols>] [--only=<regex>] [--min=<bytes>]
      TRACE=1 builds: every function of the modules goes through runtime/bl_trace.c; <names out> gets "number symbol".
  hook_elf.py hooks <elf> <hooks.txt> <object dir>
      Lines "<module> <symbol> <C function> <original>": the first instruction of <symbol> becomes a branch to
      <C function>; <original> is an 8-byte place in the text (BL_HOOK_ORIG) that gets this instruction and a branch
      to the rest, so calling it runs the old function.
"""
import re, struct, subprocess, sys, os
from collections import Counter, defaultdict

def sections(d):
    off, n, strndx = struct.unpack_from('<I', d, 32)[0], *struct.unpack_from('<HH', d, 48)
    raw = [struct.unpack_from('<10I', d, off + 40 * i) for i in range(n)]
    s = raw[strndx][4]
    return [(d[s + r[0]:d.index(b'\0', s + r[0])].decode(), *r[1:]) for r in raw]

def symbols(d, secs):
    """name, value, size, type, section index"""
    t = next(s for s in secs if s[1] == 2)
    names = secs[t[6]]
    out = []
    for i in range(t[5] // 16):
        nm, v, sz, info, _, sh = struct.unpack_from('<IIIBBH', d, t[4] + 16 * i)
        a = names[4] + nm
        out.append((d[a:d.index(b'\0', a)].decode(), v, sz, info & 15, sh))
    return out

class Elf:
    def __init__(self, path):
        self.path, self.d = path, bytearray(open(path, 'rb').read())
        self.secs = sections(self.d)
        self.text = next(s for s in self.secs if s[0] == '.text')
        self.syms = symbols(self.d, self.secs)
        self.count = Counter(s[0] for s in self.syms)
        self.addr = {s[0]: s[1] for s in self.syms if self.count[s[0]] == 1}
        rel = next(s for s in self.secs if s[0] == '.rel.text')
        self.rel = set(struct.unpack_from('<I', self.d, rel[4] + i)[0] for i in range(0, rel[5], 8))
    def off(self, a):
        assert self.text[3] <= a < self.text[3] + self.text[5], hex(a)
        return a - self.text[3] + self.text[4]
    def word(self, a): return struct.unpack_from('<I', self.d, self.off(a))[0]
    def put(self, a, w): struct.pack_into('<I', self.d, self.off(a), w)
    def b(self, at, to, link=False):
        n = (to - at - 8) // 4
        assert -(1 << 23) <= n < 1 << 23, 'branch too long'
        return (0xeb000000 if link else 0xea000000) | n & 0xffffff
    def movable(self, a):
        """May the instruction at a run somewhere else? Only plain ones without pc or a relocation."""
        w = self.word(a)
        if a in self.rel or w >> 28 != 14: return False
        if w & 0x0fff0000 == 0x092d0000 or w & 0x0fff0000 == 0x0d2d0000: return True    # push, vpush
        if w & 0x0fb00000 == 0x03000000: return w >> 12 & 15 != 15                     # movw, movt
        if w & 0x0e000000 == 0x08000000 and w >> 16 & 15 != 15 and not w & 0x8000: return True
        if w >> 26 & 3 == 1 and w >> 16 & 15 != 15 and w >> 12 & 15 != 15 and not w & 0x02000010 == 0x02000010: return True
        if w >> 25 & 7 == 1 and w >> 16 & 15 != 15 and w >> 12 & 15 != 15: return True  # data processing, immediate
        if w >> 25 & 7 == 0 and not w & 0x90 == 0x90 and w >> 23 & 3 != 2 and 15 not in (w >> 16 & 15, w >> 12 & 15, w & 15): return True
        if w >> 20 & 0xff == 0x1a and not w & 0xff0 and 15 not in (w >> 12 & 15, w & 15): return True  # mov
        return False
    def module(self, path):
        """(symbol, address, size) of a module's functions, found through its names that occur once."""
        d = open(path, 'rb').read(); secs = sections(d)
        syms = [s for s in symbols(d, secs) if s[4] < len(secs) and secs[s[4]][0].startswith('.text')]
        base = defaultdict(Counter)
        for n, v, *_, sh in syms:
            if n in self.addr and n[0] != '$': base[sh][self.addr[n] - v] += 1
        base = {k: v.most_common(1)[0][0] for k, v in base.items()}
        return [(n, v + base[sh], sz) for n, v, sz, t, sh in syms if t == 2 and sh in base]
    def save(self): open(self.path, 'r+b').write(self.d)

def trace(path, out, args):
    e = Elf(path)
    opt = dict(a[2:].split('=', 1) for a in args if a[:2] == '--')
    skip = set(open(opt['skip']).read().split()) if 'skip' in opt else set()
    only = re.compile(opt.get('only', '.'))
    at, end = e.addr['bl_trace_area'], e.addr['bl_trace_common']
    seen, names, bad = set(), [], 0
    for m in (a for a in args if a[:2] != '--'):
        for n, a, size in e.module(m):
            if a in seen or size < int(opt.get('min', 48)) or n in skip or 'thunk' in n or not only.search(n): continue
            seen.add(a)
            if not e.movable(a): bad += 1; continue
            if at + 20 > end or len(names) > 65535: sys.exit('hook_elf: no room for more functions')
            i = len(names)
            first = e.word(a)
            for k, w in enumerate((0xe92d5000, 0xe300c000 | i >> 12 << 16 | i & 0xfff, e.b(at + 8, e.addr['bl_trace_common'], True),
                                   first, e.b(at + 16, a + 4))): e.put(at + 4 * k, w)
            e.put(a, e.b(a, at))
            names.append(n); at += 20
    e.save()
    open(out, 'w').writelines(f'{i} {n}\n' for i, n in enumerate(names))
    print(f'hook_elf: {len(names)} functions watched, {bad} left alone', file=sys.stderr)

def hooks(path, lst, objs):
    e, mods, n = Elf(path), {}, 0
    for line in open(lst):
        line = line.split('#')[0].split()
        if not line: continue
        mod, sym, to, orig = line
        if mod not in mods: mods[mod] = {s[0]: s[1] for s in e.module(os.path.join(objs, mod + '.o'))}
        a, o = mods[mod].get(sym), e.addr[orig]
        if a is None or not e.movable(a): sys.exit(f'hook_elf: cannot hook {mod} {sym}')
        e.put(o, e.word(a)); e.put(o + 4, e.b(o + 4, a + 4))
        e.put(a, e.b(a, e.addr[to])); n += 1
    e.save()
    print(f'hook_elf: {n} hooks', file=sys.stderr)

if __name__ == '__main__':
    if sys.argv[1] == 'trace': trace(sys.argv[2], sys.argv[3], sys.argv[4:])
    else: hooks(*sys.argv[2:5])
