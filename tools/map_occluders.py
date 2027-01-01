"""The large opaque walls of a map, for runtime/bl_occlude.c (what stands behind them is not drawn):
  map_occluders.py <game dir> <map.bsp> <out.occ> [least area=6000] [most walls=4000]
  map_occluders.py <game dir> --all <out dir> [least area] [most walls]    every map the game loads, and a list with sums
Only world polygons (nothing that can move) whose material is found and is neither see-through nor cut out, and of them only
what the map really draws: an original face that the map's compiler cut a piece from is put together from its drawn pieces."""
import hashlib, importlib.util, io, re, struct, sys, zipfile
from collections import defaultdict
from pathlib import Path
spec = importlib.util.spec_from_file_location('t', Path(__file__).resolve().parents[1] / 'reference/Bloodlines-MacOS-Metal/tools/tex_extract.py')
t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
NOT = re.compile(rb'\$(translucent|alphatest|additive|alpha|decal|vertexalpha)"?\s+"?(?!0"|0\s)', re.I)
MODS = ('Unofficial_Patch_RU', 'Unofficial_Patch')

def sub(a, b): return a[0] - b[0], a[1] - b[1], a[2] - b[2]
def cross(a, b): return a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]
def dot(a, b): return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
def turn(p, N):  # twice the area, positive counter-clockwise from the front
    return sum(dot(cross(sub(p[i], p[0]), sub(p[i + 1], p[0])), N) for i in range(1, len(p) - 1))

def corners(p, N):
    """p without the points that lie on a straight edge, or None where it bends inwards"""
    out = []
    for i in range(len(p)):
        a, b, c = p[i - 1], p[i], p[(i + 1) % len(p)]
        u, v = sub(b, a), sub(c, b); s = dot(cross(u, v), N); l = (dot(u, u) * dot(v, v)) ** .5
        if l == 0: continue
        if s < -1e-4 * l: return None
        if s > 1e-4 * l: out.append(b)
        elif dot(u, v) < 0: return None
    return out if len(out) > 2 else None

def join(ps, N):
    """convex pieces of one plane, joined where two with a common edge are convex together"""
    ps = [q for q in (corners(p, N) for p in ps) if q]
    again = True
    while again:
        again = False; at = {}
        for i, p in enumerate(ps):
            for k in range(len(p)): at[p[k], p[(k + 1) % len(p)]] = i, k
        used = set(); new = []
        for (a, b), (i, k) in list(at.items()):
            j, m = at.get((b, a), (None, 0))
            if j is None or j == i or i in used or j in used: continue
            p, q = ps[i], ps[j]; n = len(p); o = len(q)
            r = corners([p[(k + 1 + x) % n] for x in range(n)] + [q[(m + 2 + x) % o] for x in range(o - 2)], N)
            if r and abs(turn(r, N) - turn(p, N) - turn(q, N)) < 1e-3 * turn(r, N): used |= {i, j}; new.append(r); again = True
        ps = [p for i, p in enumerate(ps) if i not in used] + new
    return ps

def convert(game, idx, src, dst, least, most):
    d = open(src, 'rb').read(); assert d[:8] == b'VBSP\x11\0\0\0', src
    L = [struct.unpack_from('<2I', d, 8 + 16 * i) for i in range(64)]
    lump = lambda i: d[L[i][0]:L[i][0] + L[i][1]]
    try: pak = zipfile.ZipFile(io.BytesIO(lump(40))); inside = {n.lower(): n for n in pak.namelist()}
    except zipfile.BadZipFile: pak, inside = None, {}
    def vmt(name, deep=0):
        f = 'materials/' + name.lower().replace('\\', '/') + '.vmt'
        b = None
        if f in inside:
            with pak.open(inside[f]) as h: h._expected_crc = None; b = h.read()  # the map tools left some sums wrong
        for m in MODS:
            p = Path(game) / m / f
            if b is None and p.exists(): b = p.read_bytes()
        if b is None: b = t.read(game, idx, f)
        if b is None:  # a cube map's copy: maps/<map>/<name>_<x>_<y>_<z>
            m = re.match(r'maps/[^/]+/(.+?)(_-?\d+_-?\d+_-?\d+)?$', name.lower().replace('\\', '/'))
            return vmt(m[1], 1) if m and not deep else None
        inc = re.search(rb'"?include"?\s+"([^"]+)"', b, re.I)
        if inc and deep < 3:
            more = vmt(re.sub(r'^materials/|\.vmt$', '', inc[1].decode('latin1').lower()), deep + 1)
            return b + more if more else None
        return b
    strs, table = lump(43), lump(44)
    names = [strs[o:strs.index(b'\0', o)].decode('latin1') for o, in struct.iter_unpack('<i', table)]
    texdata = [names[x[3]] for x in struct.iter_unpack('<3f5i', lump(2))]
    texinfo = [x[16:] for x in struct.iter_unpack('<16f2i', lump(6))]
    planes = list(struct.iter_unpack('<4f4x', lump(1))); verts = list(struct.iter_unpack('<3f', lump(3)))
    edges = list(struct.iter_unpack('<2H', lump(12))); surf = [x for x, in struct.iter_unpack('<i', lump(13))]
    F = list(struct.iter_unpack('<32xHBBi4h24xifiiiiiI', lump(7))); O = list(struct.iter_unpack('<32xHBBi4h24xifiiiiiI', lump(27)))
    first, count = struct.unpack_from('<36x3i', lump(14), 0)[1:]
    stat = dict(world=count, sky_or_tool=0, see_through=0, unknown=0, cut=0, kept=0); ok = {}; out = []; groups = defaultdict(list)
    def poly(f, N):
        p = [verts[edges[s][0] if s >= 0 else edges[-s][1]] for s in surf[f[3]:f[3] + f[4]]]
        return p[::-1] if turn(p, N) < 0 else p
    for i, f in enumerate(F[first:first + count]):
        flags, td = texinfo[f[5]]
        if f[6] >= 0 or flags & 0x28E: stat['sky_or_tool'] += 1; continue   # sky, warp, no draw, hint, skip
        if td not in ok:
            b = vmt(texdata[td]); ok[td] = -1 if b is None else 0 if NOT.search(re.sub(rb'//[^\n]*', b'', b)) else 1
        if flags & 0x10 or ok[td] == 0: stat['see_through'] += 1; continue
        if ok[td] < 0: stat['unknown'] += 1; continue
        groups[(f[-2], f[0], f[1]) if 0 <= f[-2] < len(O) else (-1 - i, f[0], f[1])].append(f)
    for (o, plane, side), fs in groups.items():
        N = planes[plane]; N = tuple(-x for x in N[:3]) if side else N[:3]
        ps = [poly(f, N) for f in fs]; drawn = sum(turn(p, N) for p in ps) / 2
        if drawn < least: continue
        whole = poly(O[o], N) if o >= 0 else None
        whole = corners(whole, N) if whole else None
        if whole and abs(turn(whole, N) / 2 - drawn) < 0.002 * drawn: ps = [whole]
        else: stat['cut'] += 1; ps = join(ps, N)
        for p in ps:
            a = turn(p, N) / 2
            if a < least or len(p) > 64: continue
            c = [(min(q[i] for q in p) + max(q[i] for q in p)) / 2 for i in range(3)]
            out.append((a, N, max(dot(q, N) for q in p), c, max(dot(sub(q, c), sub(q, c)) for q in p) ** .5, p))
    out.sort(key=lambda x: -x[0]); out = out[:int(most)]; stat['kept'] = len(out)
    b, w, at = bytearray(), bytearray(), 0
    for a, N, D, c, r, p in out:
        b += struct.pack('<9f2H', *N, D, *c, r, a, at, len(p)); at += len(p)
        for q in p: w += struct.pack('<3f', *q)
    assert at < 65536
    data = struct.pack('<4s3I', b'OCC1', len(out), at, 0) + b + w
    Path(dst).write_bytes(data)
    print(Path(src).name.lower(), len(data), hashlib.sha256(data).hexdigest()[:16], stat, 'triangles', sum(len(x[5]) - 2 for x in out), 'largest', round(out[0][0]) if out else 0,
          'unknown:', [texdata[k] for k, v in ok.items() if v < 0][:4], flush=True)
    return len(data)

def main(game, src, dst, least=6000, most=4000):
    idx = t.vpk_index(game)
    if src != '--all': return convert(game, idx, src, dst, float(least), most)
    maps = {}
    for m in ('Vampire', 'Unofficial_Patch', 'Unofficial_Patch_RU'):  # the last one wins
        for p in sorted((Path(game) / m / 'maps').glob('*.bsp')): maps[p.stem.lower()] = p
    Path(dst).mkdir(parents=True, exist_ok=True)
    sizes = [convert(game, idx, maps[n], Path(dst) / (n + '.occ'), float(least), most) for n in sorted(maps)]
    print(len(sizes), 'maps,', sum(sizes), 'bytes, the largest', max(sizes))
main(*sys.argv[1:])
