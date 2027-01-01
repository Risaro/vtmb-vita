"""Build VSC1 sidecars from uncompressed VTMB VBSP 17 maps, static props v4.

All integers are little endian. Header fields are magic, BSP byte length, BSP
CRC32, payload CRC32, prop count, model count, leaf reference count and stride.
Records are in original prop order: position, angles, union of leaf mins/maxs,
model index, first ref, ref count, solid, flags, skin, fade min/max, normalized
model CRC32 and original prop index. The final table contains leaf index,
signed cluster, area and reserved zero. There is no model dictionary on disk.

Leaf ranges are spatial hints, not mesh bounds or proof of visibility. A prop
with no leaf uses full signed-short bounds. Consumers must fall back on any
identity mismatch (some BSP names are aliases for a different IDST name).
"""
import argparse
import json
import math
from pathlib import Path
import struct
import zlib

HEADER = struct.Struct('<4s7I')
RECORD = struct.Struct('<6f6h3HBBi2fII')
REF = struct.Struct('<HhHH')
PROP = struct.Struct('<6f3HBBi2f12x')
LEAF = struct.Struct('<ihH6h12x')
MAX_BSP = 128 << 20
MAX_COUNT = 65535
FULL = (-32768,) * 3 + (32767,) * 3


def require(condition, msg):
    if not condition:
        raise ValueError(msg)


def model_name(raw):
    """Same key for BSP dictionary names and IDST 2531 header bytes 12..139."""
    name, nul, _ = raw.partition(b'\0')
    name = name.lower().replace(b'\\', b'/').removeprefix(b'models/')
    require(nul and name.isascii() and len(name) > 4 and name.endswith(b'.mdl'),
            'invalid model name')
    return name


def build_cache(bsp):
    require(1036 <= len(bsp) <= MAX_BSP and bsp[:8] == b'VBSP\x11\0\0\0',
            'expected a bounded VBSP 17 map')
    data = memoryview(bsp)

    def lump(index):
        off, size, version, compressed = struct.unpack_from('<4I', data, 8 + 16 * index)
        require(not version and not compressed and off >= 1036 and off + size <= len(data),
                f'unsupported or truncated lump {index}')
        return off, data[off:off+size]

    _, leaf_data = lump(10)
    require(len(leaf_data) % LEAF.size == 0 and len(leaf_data) <= 65536 * LEAF.size,
            'invalid BSP leaf table')
    _, visibility = lump(4)
    require(len(visibility) >= 4, 'missing cluster count')
    clusters, = struct.unpack_from('<I', visibility)
    require(clusters <= 32768 and 4 + 8 * clusters <= len(visibility), 'invalid cluster table')
    _, areas = lump(20)
    require(len(areas) % 8 == 0 and len(areas) <= 512 * 8, 'invalid area table')

    base, game = lump(35)
    require(len(game) >= 4, 'missing game lump directory')
    entries, = struct.unpack_from('<I', game)
    start = 4 + 16 * entries
    require(entries <= MAX_COUNT and start <= len(game), 'invalid game lump directory')
    props = None
    for kind, flags, version, off, size in struct.iter_unpack('<4sHHII', game[4:start]):
        if kind == b'prps':
            require(props is None and not flags and version == 4 and
                    base + start <= off and off + size <= base + len(game),
                    'expected one uncompressed static prop lump v4')
            props = data[off:off+size]
    require(props is not None, 'missing static props')
    pos = 0

    def take(size):
        nonlocal pos
        require(pos + size <= len(props), 'truncated static props')
        pos += size
        return props[pos-size:pos]

    def count():
        n, = struct.unpack('<I', take(4))
        require(n <= MAX_COUNT, 'static table exceeds 16-bit limit')
        return n

    models = count()
    keys = [zlib.crc32(model_name(raw)) for raw, in struct.iter_unpack('<128s', take(128 * models))]
    require(len(set(keys)) == models, 'ambiguous model keys')
    refs = count()
    spatial, bounds = bytearray(), []
    for index, in struct.iter_unpack('<H', take(2 * refs)):
        require(index < len(leaf_data) // LEAF.size, 'invalid prop leaf')
        _, cluster, area_flags, *box = LEAF.unpack_from(leaf_data, index * LEAF.size)
        area = area_flags & 511
        require(-1 <= cluster < clusters and area < len(areas) // 8, 'invalid cluster or area')
        require(all(box[i] <= box[i+3] for i in range(3)), 'inverted leaf bounds')
        spatial.extend(REF.pack(index, cluster, area, 0))
        bounds.append(box)

    n = count()
    records = take(n * PROP.size)
    require(pos == len(props), 'wrong static prop stride')
    payload = bytearray()
    work = 0
    for prop_id, row in enumerate(PROP.iter_unpack(records)):
        model, first, length = row[6:9]
        work += length
        require(model < models and first + length <= refs and work <= MAX_COUNT,
                'invalid model or leaf span')
        require(all(math.isfinite(x) for x in row[:6] + row[-2:]), 'nonfinite prop')
        box = FULL
        if length:
            columns = zip(*bounds[first:first+length])
            box = tuple((min if i < 3 else max)(vals) for i, vals in enumerate(columns))
        payload.extend(RECORD.pack(*row[:6], *box, *row[6:], keys[model], prop_id))
    payload.extend(spatial)
    return HEADER.pack(b'VSC1', len(bsp), zlib.crc32(bsp), zlib.crc32(payload),
                       n, models, refs, RECORD.size) + payload


def validate(cache, bsp):
    require(len(cache) >= HEADER.size, 'short cache header')
    magic, size, identity, crc, n, models, refs, stride = HEADER.unpack_from(cache)
    require(magic == b'VSC1' and size == len(bsp) and identity == zlib.crc32(bsp),
            'wrong cache version or BSP identity')
    require(max(n, models, refs) <= MAX_COUNT and stride == RECORD.size and
            len(cache) == HEADER.size + n * stride + refs * REF.size, 'invalid cache size')
    require(crc == zlib.crc32(memoryview(cache)[HEADER.size:]), 'cache payload checksum failed')
    require(cache == build_cache(bsp), 'cache metadata differs from map')
    return dict(props=n, models=models, references=refs, bytes=len(cache),
                bsp_crc32=f'{identity:08x}', payload_crc32=f'{crc:08x}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('maps', type=Path, nargs='+')
    parser.add_argument('--out-dir', type=Path, help='default: validate in memory only')
    args = parser.parse_args()
    try:
        for path in args.maps:
            with path.open('rb') as stream:
                bsp = stream.read(MAX_BSP + 1)
            cache = build_cache(bsp)
            summary = validate(cache, bsp)
            if args.out_dir:
                args.out_dir.mkdir(parents=True, exist_ok=True)
                dest = args.out_dir / (path.stem + '.vsc')
                with dest.open('xb') as stream:
                    stream.write(cache)
                summary['cache'] = str(dest)
            print(json.dumps(dict(map=str(path), **summary)))
    except (ValueError, OSError) as exc:
        parser.error(str(exc))


if __name__ == '__main__':
    main()
