"""Gives a map's static props a distance to fade out at, by their size on the screen. The input is never written:
  map_fade.py <game dir> <map.bsp> <out.bsp> [pixels=14]
A prop goes once its longest side is under <pixels> on the 854 wide picture. Left as they are: the 3D sky's models and
anything large (over 512 units), whose absence shows."""
import importlib.util, math, struct, sys
from pathlib import Path
spec = importlib.util.spec_from_file_location('t', Path(__file__).resolve().parents[1] / 'reference/Bloodlines-MacOS-Metal/tools/tex_extract.py')
t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)

def main(game, src, dst, pixels=14.0):
    assert Path(src).resolve() != Path(dst).resolve(), 'write a copy'
    d = bytearray(open(src, 'rb').read()); idx = t.vpk_index(game)
    assert d[:8] == b'VBSP\x11\0\0\0'
    L = [struct.unpack_from('<2I', d, 8 + 16 * i) for i in range(64)]
    lump = lambda i: bytes(d[L[i][0]:L[i][0] + L[i][1]])
    nodes = list(struct.iter_unpack('<3i20x', lump(5))); planes = list(struct.iter_unpack('<4f4x', lump(1)))
    leaves = list(struct.iter_unpack('<ihH24x', lump(10)))
    def area(p):
        n = 0
        while n >= 0:
            q, f, b = nodes[n]; a = planes[q]
            n = f if a[0] * p[0] + a[1] * p[1] + a[2] * p[2] >= a[3] else b
        return leaves[-1 - n][2] & 511
    import re
    sky = None
    for e in re.findall(r'\{[^{}]*\}', lump(0).decode('latin1')):
        if '"sky_camera"' in e: sky = area([float(x) for x in re.search(r'"origin"\s+"([^"]+)"', e)[1].split()])
    sizes = {}
    def size(name):
        if name not in sizes:
            loose = [Path(game) / m / name for m in ('Unofficial_Patch_RU', 'Unofficial_Patch')]
            m = next((p.read_bytes() for p in loose if p.exists()), None) or t.read(game, idx, name.lower())
            if not m or m[:4] != b'IDST': sizes[name] = None
            else:
                h = struct.unpack_from('<6f', m, 180)
                s = [h[i + 3] - h[i] for i in range(3)]
                sizes[name] = max(s) if all(0 <= x < 1e5 for x in s) and max(s) > 1 else None
        return sizes[name]
    g = lump(35); stat = dict(props=0, changed=0, sky=0, large=0, unknown=0)
    for i in range(struct.unpack_from('<I', g)[0]):
        kind, _, ver, off, n = struct.unpack_from('<4sHHII', g, 4 + 16 * i)
        if kind != b'prps': continue
        assert ver == 4
        m, = struct.unpack_from('<I', d, off)
        names = [bytes(d[off + 4 + 128 * j:off + 132 + 128 * j]).split(b'\0')[0].decode('latin1') for j in range(m)]
        q = off + 4 + 128 * m; r, = struct.unpack_from('<I', d, q); q += 4 + 2 * r; c, = struct.unpack_from('<I', d, q); q += 4
        assert q + 56 * c == off + n
        for j in range(c):
            p = q + 56 * j; x = struct.unpack_from('<3f', d, p); ty, = struct.unpack_from('<H', d, p + 24); fl = d[p + 31]
            lo, hi = struct.unpack_from('<2f', d, p + 36); s = size(names[ty]); stat['props'] += 1
            if area(x) == sky: stat['sky'] += 1; continue
            if s is None: stat['unknown'] += 1; continue
            if s > 512: stat['large'] += 1; continue
            far = max(500.0, s * 417 / pixels)
            if fl & 1 and 0 < hi <= far: continue
            d[p + 31] = fl | 1; struct.pack_into('<2f', d, p + 36, far * 0.88, far); stat['changed'] += 1
    Path(dst).write_bytes(d); print(Path(src).name, stat)
    for k, v in sorted(sizes.items(), key=lambda a: a[1] or 0)[::12]: print('   size', v, k)
main(*sys.argv[1:4], *map(float, sys.argv[4:]))
