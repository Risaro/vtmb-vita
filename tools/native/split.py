#!/usr/bin/env python3
"""Split the decompiled client/vampire sources (reference/vampire-decomp, CC0) into one
C++ file per function block, the way its own build does: split.py <repo> <out dir>."""
import os, re, sys
R, O = sys.argv[1:3]
PRE = 'extern "C" { void nat_x_rdtsc(void *); int nat_x_fist(float); double sin(double); double cos(double); }\n'
VMA = ('{ dest[0] = start[0] + direction[0] * scale; dest[1] = start[1] + direction[1] * scale;'
       ' dest[2] = start[2] + direction[2] * scale; }')


def asm(t):
    """The x86 assembly of the common helpers (SinCos, rdtsc, fistp, VectorMA) as C++."""
    def r(m):
        b = re.sub(r'\s+', ' ', re.sub(r';[^\n]*|//[^\n]*', '', m[1])).lower().strip('{} ')
        if 'fsincos' in b and '[radians]' in b and '[sine]' in b:
            return '{ *sine = (float)sin(radians); *cosine = (float)cos(radians); }'
        if (g := re.fullmatch(r'mov ecx, (\w+) rdtsc mov (?:dword ptr )?\[ecx\], eax mov (?:dword ptr )?\[ecx ?\+ ?4\], edx', b)):
            v = re.search(r'mov\s+ecx,\s*(\w+)', m[1], re.I)[1]
            return '{ nat_x_rdtsc((void *)%s); }' % v
        if (g := re.fullmatch(r'fld (\w+) fistp (\w+)', b)):
            v = re.search(r'fld\s+(\w+)\s+fistp\s+(\w+)', m[1], re.I)
            return '{ %s = nat_x_fist(%s); }' % (v[2], v[1])
        return m[0]
    t = re.sub(r'_?_asm\s*(\{.*?\})', r, t, flags=re.S)
    m = re.search(r'__declspec\(naked\) (void \w+\(const float \*start, float scale, const float \*direction, float \*dest\))\s*\{.*\}', t, re.S)
    return t[:m.start()] + m[1] + VMA + t[m.end():] if m else t


for mod, src, pre in (('client', 'client/src', 'client.h'), ('vampire', 'src', 'vampire.h')):
    n = 0
    os.makedirs(f'{O}/{mod}', exist_ok=True)
    for d, _, fs in os.walk(f'{R}/{src}'):
        if '/_data' in d or '/_bss' in d or '/_init' in d:
            continue
        for f in fs:
            if not f.endswith('.cpp'):
                continue
            t = open(f'{d}/{f}', encoding='cp1252').read()
            for m in re.finditer(r'^// FUNCTION: 0x([0-9a-f]{8})[^\n]*\n(.*?)^// END FUNCTION', t, re.S | re.M):
                with open(f'{O}/{mod}/{m[1]}.cpp', 'w', encoding='cp1252') as w:
                    b = asm(m[2])
                    w.write((PRE if b != m[2] else '') + f'#include "{pre}"\n' + b)
                n += 1
    print(mod, n)
