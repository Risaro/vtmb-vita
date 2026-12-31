#!/usr/bin/env python3
"""Points the recompiled procs at the native functions:
patch_ll.py <module> <in.ll> <hooks> <out.ll> [table]
With "table" every hook jumps through nat_tab_<module>[i] (i: its place in the sorted hooks) when
that is set, and all procs are exported: the PC stand then only relinks (switch.py).
Replaces the body of every hooked loc_<VA> by a jump to nat_thunk_<module>_<VA>, and exports
the sections and procs the native code refers to (<module>_sec_*, <module>_fn_*)."""
import re, sys
m, src, hk, out = sys.argv[1:5]
sw = sys.argv[5] if len(sys.argv) > 5 else None
order = {}
hooks = {l.strip() for l in open(hk)}
order = {a: i for i, a in enumerate(sorted(hooks))}
fns = set() if sw else {l.strip() for l in open(hk + '.fns')}
d = re.compile(r'define (?:internal|private|protected)? ?(?:fastcc )?void @loc_([0-9A-F]+)\(')
seen, secs, skip, cc = set(), [], False, {}
with open(src, errors='surrogateescape') as f, open(out, 'w', errors='surrogateescape') as w:
    for l in f:
        if skip:
            skip = l[0] != '}'
            continue
        if l.startswith('define '):
            g = d.match(l)
            if g:
                a = g[1]
                if sw or a in fns:
                    cc[a] = 1
                if a in hooks:
                    seen.add(a)
                    if sw:
                        i = order[a]
                        w.write(l + f'%i = load i32, i32* getelementptr ([{len(hooks)} x i32], [{len(hooks)} x i32]* @nat_tab_{m}, i32 0, i32 {i})\n'
                                f'%c = icmp ne i32 %i, 0\nbr i1 %c, label %n, label %o\nn:\n'
                                f'%f = inttoptr i32 %i to void(%_cpu*)*\n'
                                f'musttail call fastcc void %f(%_cpu* %cpu) nounwind\nret void\no:\n'
                                f'musttail call fastcc void @orig_{a}(%_cpu* %cpu) nounwind\nret void\n}}\n')
                        w.write(l.replace(f'@loc_{a}(', f'@orig_{a}('))
                        continue
                    w.write(l + f'musttail call fastcc void @nat_thunk_{m}_{a}(%_cpu* %cpu) nounwind\nret void\n}}\n')
                    skip = True
                    continue
        elif l.startswith('@_') and (g := re.match(r'@_(data|rdata|text|idata) = private \w+ (%\w+) ', l)):
            secs.append((g[1], g[2]))
        w.write(l)
    w.write('\n')
    for a in () if sw else sorted(seen):
        w.write(f'declare fastcc void @nat_thunk_{m}_{a}(%_cpu*)\n')
    if sw:
        w.write(f'@nat_tab_{m} = external global [{len(hooks)} x i32]\n')
    for n, t in secs:
        w.write(f'@{m}_sec_{n} = alias i8, i8* bitcast ({t}* @_{n} to i8*)\n')
    for a in sorted(cc):
        w.write(f'@{m}_fn_{a} = alias void(%_cpu*), void(%_cpu*)* @loc_{a}\n')
print(f'{m}: {len(seen)} of {len(hooks)} hooked, {len(cc)} of {len(fns)} procs exported, sections {[s[0] for s in secs]}')
