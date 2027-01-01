"""Scaling scenes: a map with exactly so many objects in front of a camera that stands still.
  scene.py <game dir> <map.bsp> <out.bsp> <count> [static|dynamic|npc|mixed] [--keep] [--solid]
The map's own static props, people, sprites, ropes and particles are taken out (--keep leaves them) and <count> objects are
put at free places the camera sees, from 150 to 1300 units away. The places come from one shuffled list, so the scene of 80 is a part
of that of 1500 and the mix of distances and models is the same in all. static: small props of the map's own list. dynamic:
prop_dynamic entities. npc: people who stand on the ground. mixed: a third of each. The input is never written."""
import argparse, importlib.util, math, random, re, struct
from pathlib import Path

COUNTS = (80, 150, 300, 500, 750, 1000, 1500)
EYE = 64
# The same place as spawn.py's CITY. The way to look is found: where most is free.
START = {'sm_hub_1': (-1800, 140, -95)}
OUT = ('npc_', 'prop_dynamic', 'prop_physics', 'env_sprite', 'env_particle', 'keyframe_rope', 'move_rope')


class Map:
    def __init__(self, data):
        assert data[:8] == b'VBSP\x11\0\0\0', 'expected an uncompressed VTMB map'
        self.d = bytearray(data)
        self.planes = list(struct.iter_unpack('<4f4x', self.lump(1)))
        self.nodes = list(struct.iter_unpack('<3i20x', self.lump(5)))
        self.leaves = list(struct.iter_unpack('<ihH6h4H4x', self.lump(10)))
        self.leafbrushes = [x for x, in struct.iter_unpack('<H', self.lump(17))]
        self.brushes = list(struct.iter_unpack('<3i', self.lump(18)))
        self.sides = [x[0] for x in struct.iter_unpack('<H6x', self.lump(19))]

    def where(self, i): return struct.unpack_from('<2I', self.d, 8 + 16 * i)
    def lump(self, i): o, n = self.where(i); return bytes(self.d[o:o + n])

    def append(self, blob):
        self.d += bytes(-len(self.d) % 4)
        at = len(self.d)
        self.d += blob
        return at

    def leaf(self, p):
        n = 0
        while n >= 0:
            q, f, b = self.nodes[n]; a = self.planes[q]
            n = f if a[0] * p[0] + a[1] * p[1] + a[2] * p[2] >= a[3] else b
        return -1 - n

    def solid(self, p):
        l = self.leaves[self.leaf(p)]
        if l[0] & 1 or l[1] < 0: return True
        for b in self.leafbrushes[l[11]:l[11] + l[12]]:
            first, n, contents = self.brushes[b]
            if contents & 0x1000B and all(self.planes[s][0] * p[0] + self.planes[s][1] * p[1] + self.planes[s][2] * p[2] <= self.planes[s][3] + .1
                                          for s in self.sides[first:first + n]): return True
        return False

    def sees(self, a, b):
        n = int(math.dist(a, b) / 12) + 1
        return not any(self.solid([a[j] + (b[j] - a[j]) * i / n for j in range(3)]) for i in range(1, n + 1))

    def leaves_in(self, lo, hi):
        out, todo = [], [0]
        while todo:
            n = todo.pop()
            if n < 0:
                if not self.leaves[-1 - n][0] & 1 and self.leaves[-1 - n][1] >= 0: out.append(-1 - n)
                continue
            q, f, b = self.nodes[n]; a = self.planes[q]
            c = sum(a[j] * (lo[j] + hi[j]) / 2 for j in range(3)) - a[3]
            r = sum(abs(a[j]) * (hi[j] - lo[j]) / 2 for j in range(3))
            if c >= -r: todo.append(f)
            if c <= r: todo.append(b)
        return sorted(out)


def place(m, eye, yaw, need, ground):
    """Free places the camera sees, in an order that does not depend on how many are wanted."""
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    step = 36 if ground else 44
    cells = []
    for i in range(4, int(1300 / step)):
        x = i * step
        half = int(x * math.tan(math.radians(36)) / step)
        for j in range(-half, half + 1):
            if ground: cells.append((x, j * step, 0))
            else:
                up = int(x * math.tan(math.radians(25)) / step)
                cells += [(x, j * step, k * step) for k in range(-up, up + 1)]
    random.Random(1).shuffle(cells)
    found = []
    for x, y, z in cells:
        if x < 150: continue
        p = [eye[0] + c * x - s * y, eye[1] + s * x + c * y, eye[2] + z]
        if m.solid(p): continue
        if ground:
            while p[2] > eye[2] - 400 and not m.solid((p[0], p[1], p[2] - 8)): p[2] -= 8
            if p[2] <= eye[2] - 400: continue
            p[2] += 2
            if any(m.solid((p[0] + a, p[1] + b, p[2] + h)) for a in (-16, 16) for b in (-16, 16) for h in (4, 68)): continue
            if not m.sees(eye, (p[0], p[1], p[2] + 40)): continue
        elif any(m.solid((p[0] + a, p[1] + b, p[2] + h)) for a, b, h in ((18, 0, 0), (-18, 0, 0), (0, 18, 0), (0, -18, 0), (0, 0, 18), (0, 0, -18))) or not m.sees(eye, p): continue
        found.append(p)
        if len(found) == need: break
    return found


def model_sizes(game):
    root = Path(__file__).resolve().parents[2]
    spec = importlib.util.spec_from_file_location('tex_extract', root / 'reference/Bloodlines-MacOS-Metal/tools/tex_extract.py')
    t = importlib.util.module_from_spec(spec); spec.loader.exec_module(t)
    index = t.vpk_index(str(game))

    def size(name):
        data = next((p.read_bytes() for p in (Path(game) / g / name for g in ('Unofficial_Patch_RU', 'Unofficial_Patch')) if p.exists()), None) or t.read(str(game), index, name.lower())
        if not data or data[:4] != b'IDST': return 0
        h = struct.unpack_from('<6f', data, 180)
        s = max(h[i + 3] - h[i] for i in range(3))
        return s if 0 < s < 1e5 else 0
    return size


def props(m):
    g, n = m.where(35)
    for i in range(struct.unpack_from('<I', m.d, g)[0]):
        entry = g + 4 + 16 * i
        kind, _, ver, off, size = struct.unpack_from('<4sHHII', m.d, entry)
        if kind == b'prps':
            assert ver == 4
            return entry, bytes(m.d[off:off + size])
    raise ValueError('no static props in the map')


def build(game, data, name, count, kind='static', keep=False, solid=False):
    m = Map(data)
    start = START[name]
    eye = (start[0], start[1], start[2] + EYE)
    assert not m.solid(eye), 'the camera stands in a wall'
    yaw = max(range(0, 360, 15), key=lambda a: len(place(m, eye, a, 250, True)) + sum(min(d, 1300) / 1300 for d in reach(m, eye, a)))
    want = {k: 0 for k in ('static', 'dynamic', 'npc')}
    if kind == 'mixed': want = {'static': count - 2 * (count // 3), 'dynamic': count // 3, 'npc': count // 3}
    else: want[kind] = count
    ground = place(m, eye, yaw, want['npc'], True) if want['npc'] else []
    air = place(m, eye, yaw, want['static'] + want['dynamic'], False) if want['static'] + want['dynamic'] else []
    if len(ground) < want['npc'] or len(air) < want['static'] + want['dynamic']:
        raise ValueError(f'places for only {len(ground)} people and {len(air)} things')

    size = model_sizes(game)
    start_e, n_e = m.where(0)
    blocks = re.findall(r'\{[^{}]*\}', m.lump(0).rstrip(b'\0').decode('latin1'))
    cls = lambda b: re.search(r'"classname"\s+"([^"]+)"', b)[1]
    get = lambda b, k: (re.search(r'"%s"\s+"([^"]*)"' % k, b) or (0, ''))[1]
    dynamic = sorted({get(b, 'model') for b in blocks if cls(b) == 'prop_dynamic' and get(b, 'model').endswith('.mdl')})
    dynamic = [x for x in dynamic if 12 <= size(x) <= 110]
    person = [b for b in blocks if cls(b) == 'npc_VPedestrian']
    if not keep: blocks = [b for b in blocks if not cls(b).startswith(OUT)]
    first = next(i for i, b in enumerate(blocks) if cls(b) == 'info_player_start')
    blocks[first] = '{\n"classname" "info_player_start"\n"angles" "0 %d 0"\n"origin" "%d %d %d"\n}' % ((yaw,) + start)
    at = lambda p: '%.1f %.1f %.1f' % tuple(p)
    for i, p in enumerate(air[want['static']:]):
        blocks.append('{\n"classname" "prop_dynamic"\n"angles" "0 %d 0"\n"solid" "0"\n"disableshadows" "1"\n"model" "%s"\n"origin" "%s"\n}' % (i * 47 % 360, dynamic[i % len(dynamic)], at(p)))
    for i, p in enumerate(ground):
        b = person[i % len(person)]
        b = re.sub(r'"targetname"\s+"[^"]*"\n', '', b)
        for k, v in (('origin', at(p)), ('angles', '0 %d 0' % (i * 47 % 360)), ('use_interesting', '0')):
            b = re.sub(r'("%s"\s+)"[^"]*"' % k, lambda x: '%s"%s"' % (x[1], v), b)
        blocks.append(b)
    edicts = sum(not cls(b).startswith(('light', 'info_node', 'infodecal')) for b in blocks)
    assert edicts < 1900, f'{edicts} entities: the engine has room for 2048'
    text = ('\n'.join(blocks) + '\n').encode('latin1') + b'\0'
    struct.pack_into('<2I', m.d, 8, m.append(text), len(text))

    entry, old = props(m)
    k, = struct.unpack_from('<I', old); names = old[4:4 + 128 * k]; q = 4 + 128 * k
    nl, = struct.unpack_from('<I', old, q); leaves = list(struct.unpack_from('<%dH' % nl, old, q + 4)); q += 4 + 2 * nl
    np, = struct.unpack_from('<I', old, q); items = old[q + 4:] if keep else b''
    if not keep: leaves = []
    model = lambda j: names[128 * j:128 * j + 128].split(b'\0')[0].decode('latin1')
    uses = {}
    for j in range(np): t, = struct.unpack_from('<H', old, q + 4 + 56 * j + 24); uses[t] = uses.get(t, 0) + 1
    sizes = {j: size(model(j)) for j in uses}
    kinds = sorted((j for j in uses if 16 <= sizes[j] <= 96), key=lambda j: (-uses[j], j))[:12]
    assert kinds, 'no small model in the map'
    for i, p in enumerate(air[:want['static']]):
        j = kinds[i % len(kinds)]; r = sizes[j]
        inside = m.leaves_in([x - r for x in p], [x + r for x in p])
        items += struct.pack('<6f3HBBi2f3f', *p, 0, i * 47 % 360, 0, j, len(leaves), len(inside), 6 if solid else 0, 0, 0, 0, 0, *p)
        leaves += inside
    assert len(leaves) < 65536
    blob = struct.pack('<I', k) + names + struct.pack('<I%dH' % len(leaves), len(leaves), *leaves) + struct.pack('<I', len(items) // 56) + items
    struct.pack_into('<II', m.d, entry + 8, m.append(blob), len(blob))
    return bytes(m.d), dict(yaw=yaw, **want, entities=len(blocks), edicts=edicts, static_props=len(items) // 56, models=[model(j).split('/')[-1] for j in kinds], dynamic_models=len(dynamic))


def reach(m, eye, yaw):
    """How far one sees in 9 directions around yaw."""
    for a in range(-32, 33, 8):
        d = 0; c, s = math.cos(math.radians(yaw + a)), math.sin(math.radians(yaw + a))
        while d < 1300 and not m.solid((eye[0] + c * d, eye[1] + s * d, eye[2])): d += 24
        yield d


if __name__ == '__main__':
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument('game'), a.add_argument('map', type=Path), a.add_argument('out', type=Path), a.add_argument('count', type=int)
    a.add_argument('kind', nargs='?', default='static', choices=('static', 'dynamic', 'npc', 'mixed'))
    a.add_argument('--keep', action='store_true'), a.add_argument('--solid', action='store_true')
    a = a.parse_args()
    assert a.map.resolve() != a.out.resolve(), 'write a copy'
    data, info = build(a.game, a.map.read_bytes(), a.map.stem, a.count, a.kind, a.keep, a.solid)
    a.out.write_bytes(data)
    print(a.map.name, info)
