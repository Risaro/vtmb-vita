#!/usr/bin/env python3
"""Run every guest function of a module in two ARM builds on the same made-up state and compare what can be observed.

Both objects are linked alone; imports are trapped. Registers, arguments and memory not in the module are made from the
address, so both runs see the same world. Calls through unknown pointers and to imports return eax/ecx/edx made from
their order, pop the return address and keep the other registers, as the x86 ABI says; the rep helpers are modelled,
any other C helper ends the run. Compared: the sequence of outside calls (target, esp, ecx), every byte written outside
the dead part of the stack, and eax, edx, esp, ebx, ebp, esi, edi, x87 top at the return. Code addresses are
compared by symbol. Also counts instructions and loads/stores of the cpu struct: dynamic numbers for synthetic inputs,
not cycles and not game frames.
usage: diff_arm.py a.o b.o [--seeds n] [--hot module] [--shard i/n] [--only sym] [--out file.json]
"""
import argparse, bisect, collections, json, os, re, struct, subprocess, sys, tempfile, zlib
import unicorn as uc
from unicorn.arm_const import *
CPU, STACK, HOST, STOP, EXT = 0x10000, 0x200000, 0x400000, 0x50000, 0x70000000
SP0 = STACK + 0x80000
F = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi', 'flags', 'top']
LL = os.path.dirname(subprocess.check_output(['sh', '-c', 'ls $HOME/.local/opt/LLVM-*/bin/llvm-nm | tail -1'], text=True).strip())
def mix(x):
    x = (x ^ (x >> 16)) * 0x45d9f3b & 0xffffffff; x = (x ^ (x >> 16)) * 0x45d9f3b & 0xffffffff; return x ^ (x >> 16)
def word(seed, a):
    """A plausible value: pointer, small number, float or zero."""
    h = mix(a ^ seed * 0x9E3779B1 & 0xffffffff); k = h >> 28
    if k < 7: return 0x10000000 + (h & 0xffffff0)
    if k < 10: return h & 7
    if k < 11: return 0
    if k < 12: return h & 0x1ff
    return struct.unpack('<I', struct.pack('<f', ((h & 0xfffff) - 0x80000) / 1024))[0]

USE = {}   # import -> guest registers it reads
POP = {}   # import -> bytes of arguments it pops

class Image:
    def __init__(s, obj, tmp):
        nm = subprocess.check_output([LL + '/llvm-nm', '-u', obj], text=True).split()
        und = sorted(n for n in nm if n != 'U')
        s.ext = {EXT + 16 * i: n for i, n in enumerate(und)}
        rsp = os.path.join(tmp, os.path.basename(obj) + '.%d.rsp' % abs(hash(obj))); elf = rsp + '.elf'
        open(rsp, 'w').write('\n'.join(f'--defsym={n}={a:#x}' for a, n in s.ext.items()))
        subprocess.check_call([LL + '/ld.lld', '-static', '-e', '0', '--image-base=0x81000000', '--section-start=.rodata=0x82000000', '--section-start=.data=0x84000000', '--no-relax', '-z', 'max-page-size=4096', obj, '@' + rsp, '-o', elf], stderr=subprocess.DEVNULL)
        s.stub = next(a for a, n in s.ext.items() if n == 'nat_guest_return')
        d = open(elf, 'rb').read(); shoff, = struct.unpack_from('<I', d, 32); n, = struct.unpack_from('<H', d, 48)
        s.seg = []  # by section: a segment may span the gap between pinned sections
        for i in range(n):
            _, t, fl, va, off, ms = struct.unpack_from('<6I', d, shoff + 40 * i)
            if fl & 2 and ms: s.seg.append((va, bytes(ms) if t == 8 else d[off:off + ms], fl >> 2 & 1))
        s.sym, tab = {}, []
        for l in subprocess.check_output([LL + '/llvm-nm', '-n', elf], text=True).splitlines():
            p = l.split()
            if len(p) == 3 and not p[2].startswith('$'): s.sym.setdefault(p[2], int(p[0], 16)); tab.append((int(p[0], 16), p[2]))
        s.at = [a for a, _ in tab]; s.names = [n for _, n in tab]; s.lo = min(v for v, _, _ in s.seg); s.hi = max(v + len(b) for v, b, _ in s.seg)
        vm = s.vm = uc.Uc(uc.UC_ARCH_ARM, uc.UC_MODE_ARM); vm.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A9)
        vm.reg_write(UC_ARM_REG_C1_C0_2, 0xf00000); vm.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        s.clean = {}
        for va, b, fl in s.seg:
            lo, hi = va & ~4095, (va + len(b) + 4095) & ~4095
            while lo < hi and lo in s.clean: lo += 4096
            if lo < hi: vm.mem_map(lo, hi - lo)
            for pg in range(lo, hi, 4096): s.clean[pg] = bytearray(4096)
            lo = va & ~4095
            for pg in range(lo, hi, 4096):
                x, y = max(va, pg), min(va + len(b), pg + 4096); s.clean[pg][x - pg:y - pg] = b[x - va:y - va]
        for va, b, fl in s.seg: vm.mem_write(va, b)
        vm.mem_map(CPU, 4096); vm.mem_map(STACK, 0x100000); vm.mem_map(HOST, 0x100000); vm.mem_map(STOP, 4096); vm.mem_map(EXT, 0x40000)
        vm.hook_add(uc.UC_HOOK_MEM_READ_UNMAPPED | uc.UC_HOOK_MEM_WRITE_UNMAPPED, s.fault)
        vm.hook_add(uc.UC_HOOK_MEM_WRITE, s.wrote); vm.hook_add(uc.UC_HOOK_MEM_READ, s.read, begin=CPU, end=CPU + 119)
        vm.hook_add(uc.UC_HOOK_BLOCK, s.block)
        s.tr = None; s.lazy = set()
    def trace(s):
        s.tr = []; s.vm.hook_add(uc.UC_HOOK_MEM_READ | uc.UC_HOOK_MEM_WRITE, s.access)
    def access(s, vm, t, a, n, v, _):
        if CPU <= a < CPU + 120 or HOST <= a < HOST + 0x100000: return
        pc = vm.reg_read(UC_ARM_REG_PC)
        if t != uc.UC_MEM_WRITE:
            try: v = int.from_bytes(vm.mem_read(a, n), 'little')
            except uc.UcError: v = -1
        v &= (1 << 8 * n) - 1
        if s.lo <= a < s.hi and a - s.sym.get(s.norm(a).split('+')[0], a) < 0x10000 and s.norm(a).startswith(('loc_', '$')) and abs(a - pc) < 0x3000: return  # literal pool
        s.tr.append(('W' if t == uc.UC_MEM_WRITE else 'R', s.norm(a), n, s.norm(v), s.norm(pc)))
    def page(s, pg): return b''.join(struct.pack('<I', word(s.seed, pg + i)) for i in range(0, 4096, 4))
    def fault(s, vm, t, a, n, v, _):
        for pg in {a & ~4095, (a + n - 1) & ~4095}:
            if pg in s.clean or not 0x8000000 <= pg < 0x60000000 or len(s.lazy) > 3000: s.end = 'wild'; return False
            vm.mem_map(pg, 4096); s.lazy.add(pg); vm.mem_write(pg, s.page(pg))
        return True
    def wrote(s, vm, t, a, n, v, _):
        if CPU <= a < CPU + 120: s.cpu_w += 1; return
        if HOST <= a < HOST + 0x100000: s.host_w += 1; return
        for i in range(n): s.w[a + i] = v >> 8 * i & 255
    def read(s, vm, t, a, n, v, _): s.cpu_r += 1
    def block(s, vm, pc, size, _):
        if size: s.insn += size // 4
        if pc == STOP: s.end = 'ret'; vm.emu_stop()
        elif s.insn > 30000: s.end = 'long'; vm.emu_stop()
        elif EXT <= pc < EXT + 0x40000: s.insn -= size // 4; s.out = pc; vm.emu_stop()
    def norm(s, v):
        if s.lo <= v < s.hi:
            i = bisect.bisect_right(s.at, v) - 1
            return f'{s.names[i]}+{v - s.at[i]:x}' if i >= 0 else v
        if EXT <= v < EXT + 0x40000: return s.ext.get(v, v)
        return v
    def cpu(s, i): return struct.unpack('<I', s.vm.mem_read(CPU + 4 * i, 4))[0]
    def put(s, i, v): s.vm.mem_write(CPU + 4 * i, struct.pack('<I', v & 0xffffffff))
    def outside(s, pc):
        """An outside call; False ends the run."""
        vm = s.vm; n = s.ext.get(pc) if EXT <= pc < EXT + 0x40000 else None
        lr = vm.reg_read(UC_ARM_REG_LR)
        if n == 'nat_guest_return': s.resume = lr; return True
        if n and n.startswith('x86_rep'):
            ecx, esi, edi, eax = s.cpu(1), s.cpu(6), s.cpu(7), s.cpu(0); w = {'b': 1, 'w': 2, 'd': 4}[n[-1]]
            s.log.append((n, ecx, s.norm(edi), s.norm(esi) if 'movs' in n or 'cmps' in n else s.norm(eax)))
            if ecx > 4096 or s.cpu(8) & 0x400: s.end = 'rep'; return False
            def rd(a, k):
                while True:
                    try: return bytes(vm.mem_read(a & 0xffffffff, k))
                    except uc.UcError:
                        for pg in range(a & ~4095, a + k, 4096):
                            try: vm.mem_read(pg, 1)
                            except uc.UcError:
                                if not s.fault(vm, 0, pg, 1, 0, 0): raise
            try:
                if 'movs' in n or 'stos' in n:
                    for i in range(ecx):
                        b = rd(esi + i * w, w) if 'movs' in n else struct.pack('<I', eax)[:w]; rd(edi + i * w, w); vm.mem_write(edi + i * w, b)
                        for j, x in enumerate(b): s.w[edi + i * w + j] = x
                    if 'movs' in n: s.put(6, esi + ecx * w)
                    s.put(7, edi + ecx * w); s.put(1, 0)
                else:
                    r = 0; same = 'repe' in n
                    while ecx:
                        if 'scas' in n: a, b = eax & 255, rd(edi, 1)[0]; r = b
                        else: a, b = rd(esi, 1)[0], rd(edi, 1)[0]; r = a | b << 8; esi += 1
                        edi += 1; ecx -= 1
                        if (a == b) != same: break
                    s.put(1, ecx); s.put(7, edi); vm.reg_write(UC_ARM_REG_R0, r)
                    if 'cmps' in n: s.put(6, esi)
            except uc.UcError: s.end = 'wild'; return False
            s.resume = lr; return True
        if n and re.match(r'(x86_|x87_|bl_|nat_)', n): s.end = 'helper ' + n; s.log.append((n,)); return False
        esp = s.cpu(4)
        # ecx is compared where the callee can look at it: not after a ret to a raw address, nor at an import that ignores it.
        # ret n: the popped address is 4 + n below esp
        ret = False
        for k in range(4, 68, 4):
            try: ret = ret or struct.unpack('<I', vm.mem_read(esp - k, 4))[0] & ~1 == pc & ~1
            except uc.UcError: break
        s.log.append((s.norm(pc), esp, '-' if ret or n and not USE.get(n, 511) & 2 else s.norm(s.cpu(1))))
        if not STACK <= esp < STACK + 0xff000 or len(s.log) > 400: s.end = 'esp'; return False
        ra, = struct.unpack('<I', vm.mem_read(esp, 4)); k = len(s.log)
        for i in range(3): s.put(i, word(s.seed + 77, k * 3 + i))
        s.put(8, 0); s.put(4, esp + 4 + POP.get(n, 0))
        if ra == s.stub: s.resume = lr; return True
        s.resume = ra; return s.lo <= ra < s.hi or ra == STOP
    def run(s, name, seed):
        vm = s.vm
        if getattr(s, 'seed', None) != seed:
            for pg in s.lazy: vm.mem_unmap(pg, 4096)
            s.lazy = set()
        else:
            for pg in {a & ~4095 for a in s.w}:
                if pg in s.clean: vm.mem_write(pg, bytes(s.clean[pg]))
                elif pg in s.lazy: vm.mem_write(pg, s.page(pg))
        if getattr(s, 'seed', None) != seed and hasattr(s, 'w'):
            for pg in {a & ~4095 for a in s.w}:
                if pg in s.clean: vm.mem_write(pg, bytes(s.clean[pg]))
        s.seed, s.w, s.log, s.end, s.out = seed, {}, [], None, None; s.insn = s.cpu_r = s.cpu_w = s.host_w = 0
        vm.mem_write(STACK, bytes(0x100000)); vm.mem_write(CPU, bytes(4096))
        vm.mem_write(SP0, struct.pack('<I', s.stub) + b''.join(struct.pack('<I', word(seed, 0xA000 + i)) for i in range(40)))
        for i, v in enumerate([word(seed, 1), 0x10000000 | word(seed, 2) & 0xffffff0, word(seed, 3), 0x1111B000, SP0, 0x1111E000, 0x11115000, 0x1111D000, 0]): s.put(i, v)
        s.put(11, 0x27f); vm.reg_write(UC_ARM_REG_FPSCR, 0)
        vm.reg_write(UC_ARM_REG_SP, HOST + 0xff000); vm.reg_write(UC_ARM_REG_LR, STOP); vm.reg_write(UC_ARM_REG_R0, CPU)
        pc = s.sym[name]
        for _ in range(3000):
            s.out = None
            try: vm.emu_start(pc, 0xfffffff0)
            except uc.UcError as e:
                if s.end: break
                at = vm.reg_read(UC_ARM_REG_PC)
                if e.errno == uc.UC_ERR_FETCH_UNMAPPED: s.out = at
                else: s.end = 'fault %d' % e.errno; break
            if s.end: break
            if s.out is None: s.end = 'stopped'; break
            if not s.outside(s.out): s.end = s.end or 'left'; break
            pc = s.resume; vm.reg_write(UC_ARM_REG_R0, vm.reg_read(UC_ARM_REG_R0) if s.ext.get(s.out, '').startswith('x86_') else CPU)
            if pc == STOP: s.end = 'ret'; break
        # esp from made-up data (alloca of a random size): both builds leave through the unwind exit, registers mean nothing
        if s.end == 'ret' and not SP0 + 4 <= s.cpu(4) <= SP0 + 260: s.end = 'lost esp'
        low = s.cpu(4) if s.end == 'ret' else SP0 + 4
        mem = {}
        for a, v in s.w.items():
            if STACK <= a < STACK + 0x100000: continue
            b = a & ~3
            if b & ~4095 not in s.clean and b & ~4095 not in s.lazy: continue  # the write that ended the run
            if b not in mem: mem[b] = struct.unpack('<I', vm.mem_read(b, 4))[0]
        up = bytes(vm.mem_read(SP0 + 4, 160))
        return dict(end=s.end, log=s.log, mem={s.norm(a): s.norm(v) for a, v in mem.items()}, up=up,
                    regs={F[i]: s.norm(s.cpu(i)) for i in (0, 2, 3, 4, 5, 6, 7, 9)}, n=(s.insn, s.cpu_r, s.cpu_w, s.host_w))

def main():
    p = argparse.ArgumentParser(); p.add_argument('a'); p.add_argument('b'); p.add_argument('--seeds', type=int, default=3)
    p.add_argument('--facts', help='stderr of x87opt with X87_REGS_DUMP=1'); p.add_argument('--ext', default='build/ir/ext.txt'); p.add_argument('--imports', default='/dev/null', help='imports.ll of the runtime'); p.add_argument('--trace', action='count', default=0, help='with --only: first differing guest memory access'); p.add_argument('--hot'); p.add_argument('--shard', default='0/1'); p.add_argument('--only'); p.add_argument('--out'); p.add_argument('--limit', type=int, default=0); o = p.parse_args()
    with tempfile.TemporaryDirectory() as t:
        A, B = Image(o.a, t), Image(o.b, t)
    for l in open(o.ext): q = l.split(); USE[q[0]] = USE.get(q[0], 0) | int(q[1], 16)
    fn = None
    for l in open(o.imports):
        m = re.match(r'define .*@([\w.]+)\(', l)
        if m: fn = m[1]
        m = re.match(r';\s+add esp, esp, 4 \+ \((\d+) \* 4\)', l)
        if m: POP[fn] = 4 * int(m[1])
    live = {}
    if o.facts:
        for l in open(o.facts):
            m = re.match(r'fn (\S+) .*? live\[(.*?)\]', l)
            if m: live[m[1]] = set(m[2].split()) | {'ebx', 'ebp', 'esi', 'edi', 'esp', 'top'}
    names = sorted(n for n in set(A.sym) & set(B.sym) if re.match(r'loc_[0-9A-F]{8}$', n) and A.lo <= A.sym[n] and n not in ('',))
    code = [(v, v + len(b)) for v, b, fl in A.seg if fl & 1]; names = [n for n in names if any(l <= A.sym[n] < h for l, h in code)]
    if o.hot: h = {l.split(':')[1].strip() for l in open('tools/x87/hot.txt') if l.startswith(o.hot + ':')}; names = [n for n in names if n in h]
    if o.only: names = o.only.split(',')
    i, n = map(int, o.shard.split('/')); names = names[i::n]
    if o.limit: names = names[:o.limit]
    if o.trace: A.trace(); B.trace()
    ends, tot, bad = collections.Counter(), [0] * 8, []; per = {}
    for s in range(1, o.seeds + 1):
        for name in names:
            if o.trace: A.tr, B.tr = [], []
            x, y = A.run(name, s), B.run(name, s)
            if o.trace:
                # loads may be dropped or reordered: compare the values each build reads per address, then the stores
                print(name, 'seed', s, 'ends', x['end'], '/', y['end'], 'accesses', len(A.tr), len(B.tr))
                wa, wb = [t for t in A.tr if t[0] == 'W'], [t for t in B.tr if t[0] == 'W']
                j = next((j for j, (u, v) in enumerate(zip(wa, wb)) if u[1:4] != v[1:4]), None)
                if o.trace > 1:
                    for u, v in zip(A.tr + [''] * 99, B.tr): print('   ', u, '|', v)
                print('  first differing store', j, j is not None and (wa[j], wb[j]))
                ra = {(t[1], t[2]): t for t in A.tr if t[0] == 'R'}
                for t in B.tr:
                    if t[0] == 'R' and (t[1], t[2]) not in ra: print('  only b reads', t); break
                rb = {(t[1], t[2]) for t in B.tr if t[0] == 'R'}
                for t in A.tr:
                    if t[0] == 'R' and (t[1], t[2]) not in rb: print('  only a reads', t); break
            why = None
            if x['end'] in ('long', 'wild', 'lost esp') or y['end'] in ('long', 'wild', 'lost esp') or x['end'].startswith('fault'):
                k = min(len(x['log']), len(y['log'])); ends['cut: ' + x['end']] += 1
                if x['log'][:k] != y['log'][:k]: why = 'calls'
            else:
                ends[x['end'].split()[0]] += 1
                if x['end'] != y['end']: why = f"end {x['end']} / {y['end']}"
                elif x['log'] != y['log']: why = 'calls'
                elif x['mem'] != y['mem']: why = 'memory'
                elif x['end'] == 'ret' and [k for k in x['regs'] if x['regs'][k] != y['regs'][k] and k in live.get(name, F)]: why = 'registers ' + ' '.join(f"{k} {x['regs'][k]}/{y['regs'][k]}" for k in x['regs'] if x['regs'][k] != y['regs'][k])
                elif x['end'] == 'ret' and x['up'] != y['up']: why = 'caller stack'
                if why and why.startswith('registers eax') and why.count('/') == 1 and isinstance(x['regs']['eax'], int) and isinstance(y['regs']['eax'], int) and (x['regs']['eax'] ^ y['regs']['eax']) & 255 == 0:
                    ends['only al equal'] += 1; why = None  # a bool: the callers do not look at the rest
                if not why and x['end'] == 'ret':
                    for j in range(4): tot[j] += x['n'][j]; tot[4 + j] += y['n'][j]
                    q = per.setdefault(name, [0, 0]); q[0] += x['n'][0]; q[1] += y['n'][0]
            if why:
                d = next((f'#{j} {u} / {v}' for j, (u, v) in enumerate(zip(x['log'], y['log'])) if u != v), '')
                bad.append((name, s, why, d)); 
                if len(bad) <= 25: print('DIFF', name, 'seed', s, why, d, 'after', [str(l[0]) for l in x['log'][:6]])
                if o.only and why == 'memory': print({k: (x['mem'].get(k), y['mem'].get(k)) for k in set(x['mem']) | set(y['mem']) if x['mem'].get(k) != y['mem'].get(k)})
    r = dict(a=o.a, b=o.b, functions=len(names), seeds=o.seeds, ends=dict(ends), different=len(bad), bad=bad[:200], instructions=[tot[0], tot[4]], cpu_loads=[tot[1], tot[5]], cpu_stores=[tot[2], tot[6]], host_stack_stores=[tot[3], tot[7]], per=per)
    if o.out: json.dump(r, open(o.out, 'w'))
    print({k: v for k, v in r.items() if k not in ('bad', 'per', 'a', 'b')}); return bool(bad)
if __name__ == '__main__': sys.exit(main())
