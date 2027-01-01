"""Read only. What a VTMB map draws, and what could be left out far away: bsp_look.py <map.bsp>"""
import struct, sys, collections, re
d = open(sys.argv[1], 'rb').read()
L = [struct.unpack_from('<4I', d, 8 + 16 * i) for i in range(64)]
lump = lambda i: d[L[i][0]:L[i][0] + L[i][1]]
print('faces', L[7][1] // 104, 'leaves', L[10][1] // 32, 'brushes', L[18][1] // 12, 'areas', L[20][1] // 8, 'areaportals', L[21][1] // 12)
v = lump(4); n, = struct.unpack_from('<I', v); w = (n + 7) // 8; seen = []
for i in range(n):
    o, = struct.unpack_from('<I', v, 4 + 8 * i); c = k = 0
    while k < w:
        if v[o]: c += bin(v[o]).count('1'); k += 1; o += 1
        else: k += v[o + 1]; o += 2
    seen.append(c)
seen.sort(); print('clusters', n, 'visible from one: median %d, 90%% %d, most %d' % (seen[n // 2], seen[n * 9 // 10], seen[-1]))
g = lump(35)
for i in range(struct.unpack_from('<I', g)[0]):
    kind, fl, ver, off, size = struct.unpack_from('<4sHHII', g, 4 + 16 * i)
    if kind != b'prps': continue
    p = d[off:off + size]; m, = struct.unpack_from('<I', p)
    names = [p[4 + 128 * j:132 + 128 * j].split(b'\0')[0].decode('latin1') for j in range(m)]
    q = 4 + 128 * m; r, = struct.unpack_from('<I', p, q); q += 4 + 2 * r; c, = struct.unpack_from('<I', p, q); q += 4
    # origin 3f, angles 3f, type, first leaf, leaf count H, solid B, flags B, skin i, fade min f, fade max f, lighting origin 3f
    props = [struct.unpack_from('<6f3HBBi2f3f', p, q + 56 * j) for j in range(c)]
    print('static props', c, 'models', m, 'version', ver, 'flags', collections.Counter(x[10] for x in props))
    print('fade (min, max):', collections.Counter((round(x[12]), round(x[13])) for x in props).most_common(12))
    for t, k in collections.Counter(x[6] for x in props).most_common(25): print('  %4d %s' % (k, names[t]))
e = lump(0).decode('latin1')
print('entities:', collections.Counter(re.findall(r'"classname"\s+"([^"]+)"', e)).most_common(25))
print('with fademaxdist:', collections.Counter(re.findall(r'"fademaxdist"\s+"([^"]+)"', e)).most_common(8), 'farz/fog:', re.findall(r'"(?:farz|fogend|fogstart|fogenable)"\s+"[^"]+"', e)[:8])
