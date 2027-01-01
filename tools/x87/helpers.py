#!/usr/bin/env python3
"""Effects of the C helpers on guest registers, from their source: `name use may must` (hex masks, field order of _cpu).

A C function reaches guest registers only through the macros of llasm_cpu.h (eax .. edi, eflags), cpu->_x, or another
function it gives the cpu to. For every function that takes a cpu the body is scanned for those names and followed
into callees with a cpu argument; anything that cannot be resolved is left out, and x87opt treats it as touching
everything. Calls back into guest code follow the x86 ABI (x87opt checks that separately, X87_REGS=check).
usage: helpers.py <out> <source.c>...
"""
import re, sys
REG = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi', 'eflags']
CS = 1 << 3 | 1 << 5 | 1 << 6 | 1 << 7
ABI_MOD = 1 | 2 | 4 | 16 | 256
GUEST = {'bl_call_guest', 'c_bl_guest_invoke'}
PLAIN = {'sizeof', 'if', 'while', 'for', 'switch', 'return', 'REG2PTR', 'bl_g2h', 'defined'}

def strip(s):
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])+\'', lambda m: ' ' if m[0][0] == '/' else '""', s, flags=re.S)

def functions(s):
    for m in re.finditer(r'^(?:[A-Za-z_][\w \t\*]*?[ \*])(\w+)\(([^;{}()]*(?:\([^()]*\)[^;{}()]*)*)\)\s*\{', s, re.M):
        d, i = 1, m.end()
        while i < len(s) and d:
            d += {'{': 1, '}': -1}.get(s[i], 0); i += 1
        yield m[1], m[2], s[m.end():i]

def main():
    out, files = sys.argv[1], sys.argv[2:]
    F, L = {}, {}   # by name; by (file, name) for static twins
    for f in files:
        s = strip(open(f, errors='replace').read())
        local = {m[1]: m[2] for m in re.finditer(r'^[ \t]*#[ \t]*define[ \t]+(\w+)(?:\([^)]*\))?[ \t]+((?:\\\n|[^\n])*)', s, re.M)}
        if 'sr-src' in f:   # built with these renamed (SR_REP in tools/build_runtime.sh)
            s = re.sub(r'\bx86_(rep_movsd|rep_stosd|repe_cmpsb)\b', r'bl_scalar_\1', s).replace('bl_scalar_rep_', 'bl_scalar_').replace('bl_scalar_repe_', 'bl_scalar_')
        for n, a, b in functions(s):
            if (f, n) in L: L[f, n] = None; F[n] = None; continue  # two definitions under #if: unresolved
            L[f, n] = (f, a, b, local)
            F[n] = None if n in F else L[f, n]
    mem = {}
    def regs(body, local, depth=0):
        use = may = 0
        for n, v in local.items():
            if depth < 4 and re.search(r'\b%s\b' % n, body):
                u, m = regs(v, {k: w for k, w in local.items() if k != n}, depth + 1); use |= u; may |= m
        for i, r in enumerate(REG):
            for m in re.finditer(r'\b(?:cpu->_)?%s\b\s*(\+\+|--|[-+*/|&^]=|<<=|>>=|=(?!=))?' % r, body):
                if m[1] and m[1] == '=': may |= 1 << i
                elif m[1]: may |= 1 << i; use |= 1 << i
                else:
                    use |= 1 << i
                    if re.search(r'(\+\+|--|&)\s*$', body[:m.start()]): may |= 1 << i
        return use, may
    def effect(n, stack=(), at=None):
        if n in GUEST: return 2 | 4 | 16, ABI_MOD
        if re.match(r'(c_)?(\w+Orig)$', n): return None      # guest code entered past a prologue
        if (at, n) in L: d = L[at, n]
        else: d = F.get(n)
        if not d: return None
        n = (d[0], n)
        if n in mem: return mem[n]
        if n in stack: return 0, 0
        f, a, b, local = d
        use, may = regs(b, local)
        for m in re.finditer(r'\b(\w+)\s*\(', b):
            if m[1] in PLAIN: continue
            j, depth = m.end(), 1
            while j < len(b) and depth: depth += {'(': 1, ')': -1}.get(b[j], 0); j += 1
            if not re.search(r'\b(cpu|vcpu|CPU)\b', b[m.end():j]): continue
            if m[1] in ('bl_h2g',): continue
            e = effect(m[1], stack + (n,), f)
            if e is None: mem[n] = None; return None
            use |= e[0]; may |= e[1]
        mem[n] = (use, may); return mem[n]
    rows = []; lost = []
    for n, d in sorted(F.items()):
        if not d or not re.search(r'\b_cpu\s*\*|\bvoid\s*\*\s*v?cpu\b|\bCPU\b', d[1]): continue
        e = effect(n)
        if e is None: lost.append(n); continue
        rows.append(f'{n} {e[0] | 16:x} {e[1]:x} 0')
    # Functions without a cpu argument (the imports) reach registers through bl_thread_cpu only.
    plain = {k: d for k, d in F.items() if d and not re.search(r'\b_cpu\s*\*|\bvoid\s*\*\s*v?cpu\b|\bCPU\b', d[1])}
    bad = set()
    for n, d in plain.items():
        if 'bl_thread_cpu' in d[2]:
            e = effect(n)
            if e is None or (e[0] | e[1]) & CS: bad.add(n)
    words = {n: set(re.findall(r'\b(\w+)\s*\(', d[2])) for n, d in plain.items()}
    bad.discard('bl_fatal')
    while True:
        more = {n for n, w in words.items() if n not in bad and w & bad}
        if not more: break
        bad |= more
    rows += [f'{n} 10 {ABI_MOD:x} 0' for n in sorted(plain) if n not in bad and n != 'main']
    print('without a cpu:', len(plain), 'not ABI-clean:', ' '.join(sorted(bad)))
    open(out, 'w').write('\n'.join(rows) + '\n')
    print(f'{len(rows)} helpers, {sum(1 for r in rows if int(r.split()[1], 16) & CS or int(r.split()[2], 16) & CS)} touch saved registers, {len(lost)} unresolved: {" ".join(lost)[:600]}')
main()
