"""Read-only visibility audit for VTMB's uncompressed VBSP 17 maps.

Cache only immutable per-map PVS rows and static leaf memberships. Actual
visibility depends on camera, area portals, moving objects and render pass.
Candidate counts are neither submitted draws nor unique on-screen objects.
"""
import argparse
import json
import math
import re
import struct
from pathlib import Path
from statistics import median


def check(ok, message):
    if not ok:
        raise ValueError(message)


def pvs_rows(data):
    """Expand Source visibility zero runs. The second offset is PAS, not PVS."""
    count, = struct.unpack_from('<I', data)
    start = 4 + 8 * count
    check(0 < count <= 32768 and start <= len(data), 'bad visibility table')
    width = (count + 7) // 8
    for i in range(count):
        off, = struct.unpack_from('<I', data, 4 + 8 * i)
        check(start <= off < len(data), 'bad PVS offset')
        row = bytearray()
        while len(row) < width:
            check(off < len(data), 'truncated PVS row')
            byte = data[off]
            off += 1
            if byte:
                row.append(byte)
            else:
                check(off < len(data) and 0 < data[off] <= width - len(row), 'bad PVS run')
                row.extend(bytes(data[off]))
                off += 1
        yield int.from_bytes(row, 'little') & ((1 << count) - 1)


def point_leaf(point, planes, nodes):
    # World model root is node 0. Negative children encode -(leaf + 1).
    node = 0
    for _ in range(len(nodes)):
        check(0 <= node < len(nodes), 'bad node')
        plane, front, back = nodes[node]
        check(0 <= plane < len(planes), 'bad split plane')
        a, b, c, dist = planes[plane]
        x, y, z = point
        node = front if a*x + b*y + c*z >= dist else back
        if node < 0:
            return -1 - node
    raise ValueError('cyclic BSP')


def audit(data, point=None):
    check(data[:8] == b'VBSP\x11\0\0\0' and len(data) >= 1036, 'expected VBSP 17')
    directory = list(struct.iter_unpack('<4I', data[8:1032]))

    def lump(index):
        off, length, version, compressed = directory[index]
        check(not version and not compressed and off + length <= len(data),
              f'unsupported or truncated lump {index}')
        return memoryview(data)[off:off+length]

    rows = list(pvs_rows(lump(4)))
    leaves = list(struct.iter_unpack('<ihH12xHH8x', lump(10)))
    faces = [f for f, in struct.iter_unpack('<H', lump(16))]
    area_count = len(lump(20)) // 8
    face_count, rem = divmod(len(lump(7)), 104)
    check(not rem and all(f < face_count for f in faces), 'bad face reference')
    cluster_faces = [0] * len(rows)
    cluster_props = [0] * len(rows)
    for contents, cluster, area, first, n in leaves:
        check(-1 <= cluster < len(rows) and first + n <= len(faces), 'bad leaf')
        if cluster >= 0 and not contents & 1:
            for face in faces[first:first+n]:
                cluster_faces[cluster] |= 1 << face

    game = lump(35)
    game_start, game_size = directory[35][:2]
    num, = struct.unpack_from('<I', game)
    check(4 + 16*num <= game_size, 'truncated game lump')
    counts = {}
    for kind, flags, version, off, size in struct.iter_unpack('<4sHHII', game[4:4+16*num]):
        if kind not in (b'prps', b'prpd'):
            continue
        check(not flags and game_start <= off <= off + size <= game_start + game_size,
              'invalid prop lump')
        props = memoryview(data)[off:off+size]
        models, = struct.unpack_from('<I', props)
        pos = 4 + models * 128
        if kind == b'prpd':
            n, = struct.unpack_from('<I', props, pos)
            check(version == 2 and pos + 4 + 40*n <= size, 'unsupported detail props')
            counts['detail_props'] = n
            continue
        refs, = struct.unpack_from('<I', props, pos)
        pos += 4
        indices = [i for i, in struct.iter_unpack('<H', props[pos:pos+2*refs])]
        pos += 2*refs
        n, = struct.unpack_from('<I', props, pos)
        check(version == 4 and pos + 4 + 56*n == size, 'unsupported static props')
        counts.update(static_props=n, static_models=models)
        for i, (model, first, length) in enumerate(struct.iter_unpack('<24x3H26x', props[pos+4:])):
            check(model < models and first + length <= refs, 'bad static prop')
            for leaf in indices[first:first+length]:
                check(leaf < len(leaves), 'bad prop leaf')
                cluster = leaves[leaf][1]
                if cluster >= 0:
                    cluster_props[cluster] |= 1 << i

    if point is None:
        match = re.search(rb'"classname"\s+"info_player_start"[^{}]*?"origin"\s+"([^"]+)"', lump(0))
        check(match, 'missing player start, supply --point')
        point = list(map(float, match[1].split()))
    check(len(point) == 3 and all(map(math.isfinite, point)), 'bad point')
    nodes = list(struct.iter_unpack('<3i20x', lump(5)))
    planes = list(struct.iter_unpack('<4f4x', lump(1)))
    leaf = point_leaf(point, planes, nodes)
    check(leaf < len(leaves), 'bad point leaf')
    contents, cluster, area, _, _ = leaves[leaf]
    sample = dict(point=point, leaf=leaf, cluster=cluster, area=area & 511, solid=bool(contents & 1))
    if cluster >= 0 and not sample['solid']:
        mask = rows[cluster]
        candidates = props = 0
        for i in range(len(rows)):
            if mask & (1 << i):
                candidates |= cluster_faces[i]
                props |= cluster_props[i]
        sample.update(pvs_clusters=mask.bit_count(), pvs_leaf_faces=candidates.bit_count(),
                      pvs_static_props=props.bit_count())
    sizes = [r.bit_count() for r in rows]
    return dict(nonempty_lumps=sum(bool(n) for _, n, _, _ in directory), leaves=len(leaves),
                nodes=len(nodes), areas=area_count, faces=face_count, **counts,
                clusters=len(rows), visibility_lump_bytes=len(lump(4)), expanded_pvs_bytes=len(rows)*((len(rows)+7)//8),
                distinct_pvs_rows=len(set(rows)), median_pvs_clusters=median(sizes),
                max_pvs_clusters=max(sizes), sample=sample)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('maps', type=Path, nargs='+')
    parser.add_argument('--point', type=float, nargs=3, help='defaults to the first player start')
    args = parser.parse_args()
    try:
        print(json.dumps({str(p): audit(p.read_bytes(), args.point) for p in args.maps}, indent=2))
    except (OSError, ValueError, struct.error) as exc:
        parser.error(str(exc))
