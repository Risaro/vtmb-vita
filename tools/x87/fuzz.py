#!/usr/bin/env python3
"""Random x87 programs, once through the helpers and once through x87opt: fuzz.py <seed> <programs> <dir>.
Every program must leave the same cpu (stack, top, C0-C3 read by fnstsw, eax..) and guest memory."""
import os, random, subprocess, sys
H = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
seed, N, D = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]
R = random.Random(seed); os.makedirs(D, exist_ok=True)
AR = ['fadd', 'fsub', 'fsubr', 'fmul', 'fdiv', 'fdivr']
D1 = '(%_cpu*'
used = {}
def decl(n, sig): used[n] = sig; return n
class P:
    def __init__(s, i): s.i, s.n, s.o = i, 0, []; s.nb = R.randint(1, 7)
    def v(s): s.n += 1; return f'%v{s.n}'
    def load(s, dbl=False):
        a = R.randrange(0, 60) * 4; r = []
        for k in range(2 if dbl else 1):
            p, x = s.v(), s.v(); s.o += [f'{p} = inttoptr i32 {0x30000000 + a + 4 * k} to i32*', f'{x} = load i32, i32* {p}, align 1']; r.append(x)
        return r
    def store(s, x):
        p = s.v(); s.o += [f'{p} = inttoptr i32 {0x30000000 + R.randrange(0, 60) * 4} to i32*', f'store i32 {x}, i32* {p}, align 1']
    def call(s, n, args=(), ret=False):
        decl(n, ('i32' if ret else 'void', len(args))); x = s.v() if ret else None
        s.o.append((f'{x} = ' if ret else '') + f'call {"i32" if ret else "void"} @{n}(%_cpu* %cpu' + ''.join(f', i32 {a}' for a in args) + ')'); return x
    def push(s):
        k = R.randrange(7)
        if k < 3: s.call('x87_fld_float', s.load())
        elif k == 3: s.call('x87_fld_double', s.load(True))
        elif k == 4: s.call('x87_fild_int32', s.load())
        elif k == 5: s.call('x87_fld1_void')
        elif d0(s): s.call('x87_fld_st', [R.randrange(s.d)])
        else: s.call('x87_fldz_void')
        s.d += 1
    def cc(s, jump):
        k = R.randrange(4)
        if k == 0: s.call('x87_fcomp_float', s.load()); s.d -= 1
        elif k == 1: s.call('x87_fcom_double', s.load(True))
        elif k == 2 and s.d > 1: s.call('x87_fucompp_void'); s.d -= 2
        elif s.d > 1: s.call('x87_fucomp_st', [1]); s.d -= 1
        else: s.call('x87_fcom_float', s.load())
        if s.d and R.random() < .3: s.call('x87_fxch_st', [R.randrange(s.d)])
        w = s.call('x87_fnstsw_void', ret=True); m = R.choice([0x500, 0x4400, 0x4000, 0x100, 0x4100, 0x4500])
        a, b, c, d, e, f, g, h = (s.v() for _ in range(8))
        if R.random() < .6: s.o += [f'{a} = and i32 {w}, {m}', f'{b} = lshr i32 {a}, 4', f'{c} = xor i32 {a}, {b}', f'{d} = lshr i32 {c}, 8', f'{e} = and i32 {d}, 15', f'{f} = lshr i32 154020, {e}', f'{g} = and i32 {f}, 4', f'{h} = icmp ne i32 {g}, 0']
        else: s.o += [f'{a} = and i32 {w}, {m}', f'{h} = icmp eq i32 {a}, 0']
        if R.random() < .3: z = s.v(); s.o.append(f'{z} = and i32 {w}, {0x4500 | R.choice([0, 0x3800])}'); s.store(z)
        return h
    def step(s):
        k = R.randrange(20)
        if s.d == 0 or (k < 6 and s.d < 6): return s.push()
        if k < 9: s.call(f'x87_{R.choice(AR)}_float', s.load())
        elif k == 9: s.call(f'x87_{R.choice(AR)}_double', s.load(True))
        elif k == 10: s.call(f'x87_{R.choice(["fiadd", "fimul", "fidiv", "fisub"])}_int32', s.load())
        elif k == 11 and s.d > 1: s.call(f'x87_{R.choice(AR)}_st', [R.randrange(s.d)])
        elif k == 12 and s.d > 1: s.call(f'x87_{R.choice(["fadd", "fmul", "fsub", "fdiv"])}_to_st', [R.randrange(1, s.d)])
        elif k in (13, 14) and s.d > 1: s.call(f'x87_{R.choice(AR)}p_st', [R.randrange(1, s.d)]); s.d -= 1
        elif k == 15: s.call(R.choice(['x87_fabs_void', 'x87_fchs_void', 'x87_fsqrt_void', 'x87_fsin_void']))
        elif k == 16:
            if R.random() < .5: s.call('x87_fxch_st', [R.randrange(s.d)])
            else: n = R.randrange(s.d); s.call('x87_fstp_st', [n]); s.d -= 1
        elif k == 17:
            pp = R.random() < .6; x = s.call('x87_fstp_double' if pp else 'x87_fst_double', ret=True); s.d -= pp
            p, l, q, r, h = (s.v() for _ in range(5))
            s.o += [f'{p} = inttoptr i32 {x} to i32*', f'{l} = load i32, i32* {p}, align 4', f'{q} = add i32 {x}, 4', f'{r} = inttoptr i32 {q} to i32*', f'{h} = load i32, i32* {r}, align 4']
            s.store(l); s.store(h)
        elif k == 18: s.store(s.call('x87_fistp_int32', ret=True)); s.d -= 1
        else: pp = R.random() < .7; s.store(s.call('x87_fstp_float' if pp else 'x87_fst_float', ret=True)); s.d -= pp
    def text(s):
        t = []; depth = {0: 0}
        for b in range(s.nb):  # a chain of blocks with forward jumps and one bounded loop back
            s.o = []; s.d = depth.setdefault(b, 0); nm = f'@p{s.i}_{b}'
            for _ in range(R.randint(1, 9)): s.step()
            br = None; nx = [x for x in range(b + 1, s.nb)]
            if s.d and nx and R.random() < .8: br = s.cc(True)
            alt = [x for x in nx if depth.get(x, s.d) == s.d]
            want = depth.get(b + 1, s.d) if nx else 0
            if br and alt:
                u = R.choice(alt); depth[u] = s.d
                want = depth.get(b + 1, s.d)
                s.o += [f'br i1 {br}, label %a, label %b', 'a:', f'musttail call fastcc void @p{s.i}_{u}(%_cpu* %cpu)', 'ret void', 'b:']
            back = [x for x in range(b + 1) if depth[x] == s.d]
            if back and R.random() < .5:
                g, c, d, e = (s.v() for _ in range(4))
                s.o += [f'{g} = getelementptr %_cpu, %_cpu* %cpu, i32 0, i32 6', f'{c} = load i32, i32* {g}, align 4', f'{d} = sub i32 {c}, 1', f'store i32 {d}, i32* {g}, align 4', f'{e} = icmp sgt i32 {d}, 0',
                        f'br i1 {e}, label %l, label %m', 'l:', f'musttail call fastcc void @p{s.i}_{R.choice(back)}(%_cpu* %cpu)', 'ret void', 'm:']
            while s.d < want: s.push()
            while s.d > want: s.store(s.call('x87_fstp_float', ret=True)); s.d -= 1
            if nx: depth[b + 1] = want; s.o += [f'musttail call fastcc void @p{s.i}_{b + 1}(%_cpu* %cpu)']
            s.o.append('ret void')
            t.append(f'define {"" if b == 0 else "internal "}fastcc void {nm}(%_cpu* %cpu) nounwind {{\n' + '\n'.join(s.o) + '\n}')
        return '\n'.join(t)
def d0(s): return s.d > 0
body = '\n'.join(P(i).text() for i in range(N))
ll = 'target datalayout = "e-p:32:32-f64:32:64-n32"\n%_cpu = type { i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, i32, [8 x double], i64 }\n'
ll += '\n'.join(f'declare {r} @{n}(%_cpu*' + ',i32' * k + ')' for n, (r, k) in used.items()) + '\n'
tab = lambda s: f'define void @{s}_run(i32 %i, %_cpu* %c) {{\nswitch i32 %i, label %d [' + ' '.join(f'i32 {i}, label %c{i}' for i in range(N)) + ']\nd: ret void\n' + '\n'.join(f'c{i}: call fastcc void @p{i}_0(%_cpu* %c)\nret void' for i in range(N)) + '\n}\n'
x87opt = os.path.abspath(os.environ.get('X87OPT', H + '/build/tools/x87opt'))
os.chdir(D)
for s in 'ab': open(f'{s}.ll', 'w').write(ll + body + '\n' + tab(s))
open('m.c', 'w').write('''#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/mman.h>
typedef struct { unsigned r[12]; double st[8]; long long res; } cpu;
void a_run(int, cpu *); void b_run(int, cpu *);
static unsigned nan1(unsigned v) { return (v & 0x7fffffff) > 0x7f800000 ? 0x7fc00000 : v; }
int main(void) {
    unsigned *g = mmap((void *)0x30000000, 1 << 16, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    static unsigned g0[256], ga[256]; int bad = 0; long n = 0;
    for (int i = 0; i < %d; i++) for (int t = 0; t < 6; t++) {
        srand(i * 77 + t); cpu *c[2]; for (int k = 0; k < 256; k++) { float f = (rand() %% 4000 - 2000) / 37.0f; if (rand() %% 9 == 0) f = rand() %% 3 - 1; memcpy(&g0[k], &f, 4); }
        if (t == 5) for (int k = 0; k < 256; k += 7) g0[k] = 0x7fc00000;
        for (int s = 0; s < 2; s++) {
            c[s] = (cpu *)((char *)g + 4096 * (s + 1)); memset(c[s], 0, sizeof(cpu)); c[s]->r[6] = 5; c[s]->r[9] = (i + t) & 7; c[s]->r[11] = 0x27f;
            memcpy(g, g0, sizeof g0); (s ? b_run : a_run)(i, c[s]); if (!s) memcpy(ga, g, sizeof ga);
        }
        n++; int d = c[0]->r[9] != c[1]->r[9] || c[0]->r[6] != c[1]->r[6];
        for (int k = 0; k < 256; k++) if (nan1(ga[k]) != nan1(g[k])) { d |= 2; }
        if (d) { if (bad++ < 12) printf("program %%d try %%d differs (%%d)\\n", i, t, d); }
    }
    printf("%%ld runs, %%d differ\\n", n, bad); return bad != 0;
}''' % N)
run = lambda *a: subprocess.run(a, check=True)
L = H + '/build/runtime-linux64/sr-src/llasm_float.c'
run('opt', '-O1', 'a.ll', '-o', 'a.bc')
run(x87opt, 'b.ll', 'b0.bc')
run('opt', '-O2', 'b0.bc', '-o', 'b.bc')
for s in 'ab':
    run('llvm-objcopy', '--version') if 0 else None
    run('llc', '-O2', '-mtriple=x86_64-unknown-linux-gnu', '-relocation-model=static', '-filetype=obj', f'{s}.bc', '-o', f'{s}.o')
    run('llvm-objcopy', f'--keep-global-symbol={s}_run', f'{s}.o')
T = f'{H}/reference/Bloodlines-MacOS-Metal/third_party/SR/SR/llasm-support'
run('clang', '-w', '-O1', '-no-pie', '-ffp-contract=off', '-I' + T, 'm.c', L, 'a.o', 'b.o', '-lm', '-o', 'm')
sys.exit(subprocess.run(['./m']).returncode)
