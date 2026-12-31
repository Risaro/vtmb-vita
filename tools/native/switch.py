#!/usr/bin/env python3
"""switch.py <module> <all hooks> <native hooks> <out.c>: fills nat_tab_<module> (patch_ll.py ... table).
At run time NAT_<module>=lo-hi keeps only that range of the native ones, NAT_OFF=<file> leaves
the listed addresses to the recompiled code."""
import sys
m, al, nat, out = sys.argv[1:5]
A = sorted(l.strip() for l in open(al))
N = [a for a in sorted(l.strip() for l in open(nat)) if a in set(A)]
at = {a: i for i, a in enumerate(A)}
with open(out, 'w') as w:
    w.write('#include <stdio.h>\n#include <stdlib.h>\ntypedef void F(void *);\n')
    w.write(''.join(f'F nat_thunk_{m}_{a};\n' for a in N))
    w.write(f'unsigned nat_tab_{m}[{len(A)}];\nstatic const struct {{ unsigned a, i; F *f; }} t[] = {{\n')
    w.write(''.join(f'{{0x{a}, {at[a]}, nat_thunk_{m}_{a}}},\n' for a in N))
    w.write(f"""}};
__attribute__((constructor)) static void init(void)
{{
    int lo = 0, hi = {len(N)};
    if (getenv("NAT_{m}")) sscanf(getenv("NAT_{m}"), "%d-%d", &lo, &hi);
    for (int i = lo; i < hi && i < {len(N)}; i++) nat_tab_{m}[t[i].i] = (unsigned)(unsigned long)t[i].f;
    FILE *f = getenv("NAT_OFF") ? fopen(getenv("NAT_OFF"), "r") : 0; unsigned a;
    while (f && fscanf(f, "%x", &a) == 1) for (int i = 0; i < {len(N)}; i++) if (t[i].a == a) nat_tab_{m}[t[i].i] = 0;
}}
""")
