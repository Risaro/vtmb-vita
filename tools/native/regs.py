"""What the x86 code says about registers that the decompiled declarations may leave out
(a byte-matching source can call `int f()` while f takes this in ecx).
regs(pe, roots) -> (live, used, stk, pops, calls, leas): live[va] = mask of eax 1, ecx 2, edx 4 read before being set (callees
included); used = functions whose eax a direct caller reads;
stk[va] = bytes of stack arguments read (tail jumps included); pops[va] = N of its ret N;
calls(va, size) = the addresses it calls or jumps to directly."""
import re, subprocess, sys
sys.setrecursionlimit(20000)
R = {}
for i, n in enumerate(('a', 'c', 'd')):
    for r in (f'e{n}x', f'{n}x', f'{n}l', f'{n}h'):
        R[r] = 1 << i
REG = re.compile(r'\b(' + '|'.join(R) + r')\b')
SAVED = ('ebx', 'esi', 'edi', 'ebp')
WR = ('mov', 'lea', 'movzx', 'movsx', 'pop')


def step(op, args):
    """(read mask, written mask) of one instruction; push of a register is a stack slot, not a read."""
    f = lambda s: sum({R[x] for x in REG.findall(s)})
    if op == 'push' and args in R:
        return 0, 0
    if op.startswith(('rep', 'stos', 'movs', 'scas', 'lods')) and op not in ('movsx',):
        t = op + ' ' + args
        return (2 if op.startswith('rep') else 0) | (1 if 'stos' in t or 'scas' in t else 0), 2 if op.startswith('rep') else 0
    if op in ('cdq', 'cltd'):
        return 1, 4
    if op in ('cwde', 'sahf'):
        return 1, 0
    if op in ('cpuid', 'rdtsc'):
        return 0, 7
    a = [x.strip() for x in args.split(',')] if args else []
    if not a:
        return 0, 0
    if op in ('fnstsw', 'fstsw'):
        return 0, f(a[0])
    if op in ('mul', 'div', 'idiv') or op == 'imul' and len(a) == 1:
        return f(a[0]) | 1 | (4 if 'div' in op else 0), 5
    d = a[0] in R
    if op in ('xor', 'sub', 'sbb') and len(a) == 2 and a[0] == a[1] and d:
        return 0, R[a[0]]
    if op == 'or' and d and a[1] in ('-0x1', '0xffffffff') or op == 'and' and d and a[1] == '0x0':
        return 0, R[a[0]]
    if d and (op in WR or op.startswith('set') or op == 'imul' and len(a) == 3):
        return f(','.join(a[1:])), R[a[0]]
    return f(args), R[a[0]] if d and op not in ('cmp', 'test') else 0


def regs(pe, roots):
    t = subprocess.run(['llvm-objdump', '-d', '--no-show-raw-insn', '-M', 'intel', pe], capture_output=True, text=True).stdout
    code, order = {}, []
    for l in t.splitlines():
        g = re.match(r'\s*([0-9a-f]+):\s+(\S+)\s*([^<#]*)', l)
        if g:
            a = int(g[1], 16)
            code[a] = (g[2], g[3].strip())
            order.append(a)
    nxt = dict(zip(order, order[1:]))
    live, busy = {}, set()
    stk, pops, sbusy, leas = {}, {}, set(), {}

    def pop_of(a):  # the callee's ret N, over the first path that reaches one
        if a in pops:
            return pops[a]
        pops[a] = None
        seen, todo = set(), [a]
        while todo:
            p = todo.pop()
            while p in code and p not in seen:
                seen.add(p)
                op, ar = code[p]
                if op.startswith('ret'):
                    pops[a] = int(ar, 16) if ar else 0
                    return pops[a]
                if op == 'int3':
                    break
                if op[0] == 'j':
                    if ar.startswith('0x'):
                        todo.append(int(ar, 16))
                    if op == 'jmp':
                        break
                p = nxt.get(p)
        return None

    def stack(a):
        if a in stk:
            return stk[a]
        if a in sbusy:
            return 0
        sbusy.add(a)
        m, seen, todo = pop_of(a) or 0, set(), [(a, 0, None, 0, frozenset(), False)]
        # address, bytes below entry esp, the same for ebp, argument bytes pushed, registers saved or
        # changed, whether an indirect call's pop was guessed (then only good for leas)
        while todo:
            p, d, b, out, regs_, est = todo.pop()
            while p in code and p not in seen and d is not None:
                seen.add(p)
                op, ar = code[p]
                g = re.search(r'\[(esp|ebp)(?: \+ (?:e[a-d]x|e[sd]i|ebp)(?:\*\d)?)?(?: \+ (0x[0-9a-f]+))?\]', ar)
                if g and (g[1] == 'esp' or b is not None):
                    o = int(g[2] or '0', 16) - (d if g[1] == 'esp' else b)
                    if o < 0 and op == 'lea' and '*' not in ar and ar.count('+') <= 1:
                        leas.setdefault(a, set()).add(o)
                    if o >= 4 and not est:
                        m = max(m, (o & ~3) + (4 if 'qword' in ar else 0))
                if op.startswith('ret') or op == 'int3':
                    break
                if op[0] == 'j':
                    if ar.startswith('0x'):
                        t = int(ar, 16)
                        if op == 'jmp' and (t in starts or t not in nxt):
                            if est or d == 0:
                                m = max(m, stack(t))
                        else:
                            todo.append((t, d, b, out, regs_, est))
                    elif op == 'jmp' and '*' not in ar:  # through a vtable, with whatever arguments are there
                        m = 1 << 20
                    if op == 'jmp':
                        break
                elif op == 'call':
                    k = pop_of(int(ar, 16)) if ar.startswith('0x') else None
                    if k is None:
                        q, est = nxt.get(p), True
                        for _ in range(4):  # cdecl: the caller cleans up right after
                            if q not in code or code[q][0] == 'call' or code[q][0][0] == 'j':
                                break
                            if code[q][0] == 'add' and code[q][1].startswith('esp,'):
                                k = 0
                                break
                            q = nxt.get(q)
                        k = out if k is None else k
                    d -= k
                    out = max(0, out - k)
                elif op == 'push':
                    d += 4
                    if ar in SAVED and ar not in regs_:
                        regs_ |= {ar}
                    else:
                        out += 4
                elif op == 'pop':
                    d -= 4
                    out = max(0, out - 4) if ar not in SAVED else out
                elif op in ('sub', 'add') and ar.startswith('esp, '):
                    k = int(ar[5:], 16) if re.fullmatch(r'-?0x[0-9a-f]+', ar[5:]) else None
                    d = None if k is None else d + (k if op == 'sub' else -k)
                    out = max(0, out - k) if k is not None and op == 'add' else out
                elif ar.startswith('esp,') or op == 'leave':
                    d = None
                elif op == 'mov' and ar == 'ebp, esp':
                    b = d
                elif ar.split(',')[0] in SAVED and op not in ('cmp', 'test'):
                    regs_ |= {ar.split(',')[0]}
                p = nxt.get(p)
        sbusy.discard(a)
        stk[a] = m
        return m

    def fn(a):
        if a in live:
            return live[a]
        if a in busy:
            return 0
        busy.add(a)
        m, seen, todo = 0, set(), [(a, 0)]
        while todo and len(seen) < 4000:
            p, w = todo.pop()
            while p in code and (p, w) not in seen and w != 7:
                seen.add((p, w))
                op, ar = code[p]
                if op.startswith('ret') or op == 'int3':
                    break
                if op[0] == 'j' or op == 'call':
                    tg = int(ar, 16) if ar.startswith('0x') else None
                    if tg is None:
                        m |= step('test', ar)[0] & ~w
                        if op == 'jmp':
                            break
                    elif op == 'call':
                        m |= fn(tg) & ~w
                    else:
                        todo.append((tg, w))
                        if op == 'jmp':
                            break
                    if op == 'call':
                        w = 7
                else:
                    r, s = step(op, ar)
                    m |= r & ~w
                    w |= s
                p = nxt.get(p)
        busy.discard(a)
        live[a] = m
        return m
    starts = set(roots) | {int(ar, 16) for op, ar in code.values() if op == 'call' and ar.startswith('0x')}
    for a in roots:
        fn(a)
        stack(a)
    used = set()
    for a in order:
        op, ar = code[a]
        if op != 'call' or not ar.startswith('0x'):
            continue
        p = nxt.get(a)
        for _ in range(12):
            if p not in code or code[p][0][0] == 'j' or code[p][0] in ('call', 'ret', 'int3'):
                break
            r, s = step(*code[p])
            if r & 1 or code[p] == ('push', 'eax'):
                used.add(int(ar, 16))
                break
            if s & 1:
                break
            p = nxt.get(p)

    # An optimiser leaves no dead stores: eax set, read on no path and then ret is a return value.
    for a in roots:
        if a in used:
            continue
        seen, todo, end, read = set(), [(a, 0)], set(), set()
        while todo and len(seen) < 20000:
            p, w = todo.pop()
            while p in code and (p, w) not in seen:
                seen.add((p, w))
                op, ar = code[p]
                if op.startswith('ret'):
                    end.add(w)
                    break
                if op == 'int3':
                    break
                if op == 'call':
                    w = 0
                elif op[0] == 'j':
                    if step('test', ar)[0] & 1:
                        read.add(w)
                    if ar.startswith('0x'):
                        if op == 'jmp' and int(ar, 16) in starts:
                            break
                        todo.append((int(ar, 16), w))
                    if op == 'jmp':
                        break
                else:
                    r, s = step(op, ar)
                    if r & 1 or (op, ar) == ('push', 'eax'):
                        read.add(w)
                    if s & 1:
                        w = p if op != 'pop' else 0
                p = nxt.get(p)
        if end - read - {0}:
            used.add(a)

    def calls(a, size):
        r, p = set(), a
        while p is not None and p < a + size:
            op, ar = code.get(p, ('', ''))
            if (op == 'call' or op == 'jmp') and ar.startswith('0x') and not a <= int(ar, 16) < a + size:
                r.add(int(ar, 16))
            p = nxt.get(p)
        return r

    def nested(a, size):
        """Does f(g(x)) here have the same bytes as f(g(), x)?  True if a call through a pointer runs with
        arguments pushed and its result is pushed for a next call whose own ret N does not settle it."""
        p, out = a, 0
        while p is not None and p < a + size:
            op, ar = code.get(p, ('', ''))
            if op == 'push':
                out += ar not in SAVED or p > a + 24
            elif op == 'pop':
                out = max(0, out - 1)
            elif op == 'add' and ar.startswith('esp,') or op.startswith('ret') or op == 'jmp':
                out = 0
            elif op == 'call' and ar.startswith('0x'):
                out = max(0, out - (pop_of(int(ar, 16)) or 0) // 4)
            elif op == 'call' and out:
                hot, q = {'eax', 'ax', 'al'}, nxt.get(p)
                hit = False
                while q is not None and q < a + size:
                    o, r = code.get(q, ('', ''))
                    if o == 'call' or not o or o[0] == 'j' or o.startswith('ret') or o == 'add' and r.startswith('esp,'):
                        if o == 'call' and hit and not (r.startswith('0x') and pop_of(int(r, 16))):
                            return True
                        break
                    src = set(re.findall(r'[a-z]+', r))
                    if o == 'push' and src & hot or o in ('fstp', 'mov') and re.search(r'ptr \[esp(\]| \+)', r.split(',')[0]) and (o == 'fstp' or src & hot):
                        hit = True
                    d = r.split(',')[0]
                    if ',' in r and '[' not in d and o not in ('cmp', 'test'):
                        w = {d, d[1:] if d[0] == 'e' else d, d[1] + 'l' if d[0] == 'e' else d}
                        hot = hot | w if set(re.findall(r'[a-z]+', r.split(',', 1)[1])) & hot else hot - w
                    q = nxt.get(q)
            p = nxt.get(p)
        return False
    return live, used, stk, pops, calls, leas, nested
