"""The large opaque walls of a map, for runtime/bl_occlude.c (what stands behind them is not drawn):
  map_occluders.py <game dir> <map.bsp> <out.occ> [least area=6000]
Only world polygons (nothing that can move) whose material is found and is neither see-through nor cut out."""
import importlib.util, io, re, struct, sys, zipfile
from pathlib import Path
spec = importlib.util.spec_from_file_location('t', Path(__file__).resolve().parents[1] / 'reference/Bloodlines-MacOS-Metal/tools/tex_extract.py')
t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
NOT = re.compile(rb'\$(translucent|alphatest|additive|alpha|decal|vertexalpha)"?\s+"?(?!0"|0\s)', re.I)

def main(game, src, dst, least=6000.0):
    d = open(src, 'rb').read(); assert d[:8] == b'VBSP\x11\0\0\0'
    L = [struct.unpack_from('<2I', d, 8 + 16 * i) for i in range(64)]
    lump = lambda i: d[L[i][0]:L[i][0] + L[i][1]]
    idx = t.vpk_index(game)
    try: pak = zipfile.ZipFile(io.BytesIO(lump(40))); inside = {n.lower(): n for n in pak.namelist()}
    except zipfile.BadZipFile: pak, inside = None, {}
    def vmt(name, deep=0):
        f = 'materials/' + name.lower().replace('\\', '/') + '.vmt'
        b = None
        if f in inside:
            with pak.open(inside[f]) as h: h._expected_crc = None; b = h.read()  # the map tools left some sums wrong
        for m in ('Unofficial_Patch_RU', 'Unofficial_Patch'):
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
    stat = dict(world=count, sky_or_tool=0, see_through=0, unknown=0, small=0, kept=0); ok = {}; out = []; seen = set()
    for f in F[first:first + count]:
        o = f[-2]
        if 0 <= o < len(O):
            if o in seen: continue
            seen.add(o); g = O[o]
        else: g = f
        plane, side, _, e0, n, ti, disp = f[0], f[1], f[2], g[3], g[4], f[5], f[6]
        flags, td = texinfo[ti]
        if disp >= 0 or flags & 0x28E: stat['sky_or_tool'] += 1; continue   # sky, warp, no draw, hint, skip
        if td not in ok:
            b = vmt(texdata[td]); ok[td] = -1 if b is None else 0 if NOT.search(re.sub(rb'//[^\n]*', b'', b)) else 1
        if flags & 0x10 or ok[td] == 0: stat['see_through'] += 1; continue
        if ok[td] < 0: stat['unknown'] += 1; continue
        p = []
        for s in surf[e0:e0 + n]: p.append(verts[edges[s][0] if s >= 0 else edges[-s][1]])
        N = planes[plane]; N = N if not side else tuple(-x for x in N)
        c = [sum(x) / 2 for x in zip([min(q[i] for q in p) for i in range(3)], [max(q[i] for q in p) for i in range(3)])]
        A = [0.0] * 3
        for i in range(1, n - 1):
            u = [p[i][k] - p[0][k] for k in range(3)]; v = [p[i + 1][k] - p[0][k] for k in range(3)]
            A = [A[0] + u[1] * v[2] - u[2] * v[1], A[1] + u[2] * v[0] - u[0] * v[2], A[2] + u[0] * v[1] - u[1] * v[0]]
        turn = sum(A[k] * N[k] for k in range(3)); area = abs(turn) / 2
        if area < least: stat['small'] += 1; continue
        if turn < 0: p.reverse()      # counter-clockwise from the front
        out.append((area, N[:3], sum(p[0][k] * N[k] for k in range(3)), c, max(sum((q[k] - c[k]) ** 2 for k in range(3)) for q in p) ** .5, p))
    out.sort(key=lambda x: -x[0]); out = out[:6000]; stat['kept'] = len(out)
    b, w, at = bytearray(), bytearray(), 0
    for a, N, D, c, r, p in out:
        b += struct.pack('<9f2H', *N, D, *c, r, a, at, len(p)); at += len(p)
        for q in p: w += struct.pack('<3f', *q)
    assert at < 65536
    Path(dst).write_bytes(struct.pack('<4s3I', b'OCC1', len(out), at, 0) + b + w)
    print(Path(src).name, stat, 'triangles', sum(len(x[5]) - 2 for x in out), 'largest', round(out[0][0]) if out else 0,
          'unknown:', [texdata[k] for k, v in ok.items() if v < 0][:4])
main(*sys.argv[1:4], *map(float, sys.argv[4:]))
