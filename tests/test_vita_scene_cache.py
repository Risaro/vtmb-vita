"""VSC1 layout, invalidation and malformed VBSP tests."""
import struct
import sys
import unittest
from pathlib import Path
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/vita_benchmark'))
import scene_cache as sc


def fixture():
    bsp = bytearray(1036)
    bsp[:8] = b'VBSP\x11\0\0\0'

    def store(index, payload):
        struct.pack_into('<II', bsp, 8 + 16 * index, len(bsp), len(payload))
        bsp.extend(payload)

    store(4, struct.pack('<I16x', 2))
    store(20, bytes(16))
    store(10, struct.pack('<ihH6h12x', 0, 1, 0x401, -4, -5, -6, 8, 9, 10)
          + struct.pack('<ihH6h12x', 0, -1, 0, -7, -2, -3, 5, 6, 15))
    props = struct.pack('<I128sIHHI', 1, b'MODELS\\Signs\\One.MDL', 2, 1, 0, 2)
    props += struct.pack('<6f3HBBi2f12x', 1, 2, 3, 0, 90, 0, 0, 0, 2, 6, 1, -3, 256, 512)
    props += struct.pack('<6f3HBBi2f12x', -1, -2, -3, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0, 0)
    store(35, struct.pack('<I4sHHII', 1, b'prps', 0, 4, len(bsp)+20, len(props)) + props)
    return bsp


class StaticCache(unittest.TestCase):
    def test_exact_layout(self):
        bsp = fixture()
        cache = sc.build_cache(bsp)
        self.assertEqual(len(cache), 32 + 2 * 64 + 2 * 8)
        self.assertEqual(struct.unpack_from('<4s7I', cache),
                         (b'VSC1', len(bsp), zlib.crc32(bsp), zlib.crc32(cache[32:]), 2, 1, 2, 64))
        self.assertEqual(struct.unpack_from('<6f6h3HBBi2fII', cache, 32),
                         (1, 2, 3, 0, 90, 0, -7, -5, -6, 8, 9, 15, 0, 0, 2,
                          6, 1, -3, 256, 512, zlib.crc32(b'signs/one.mdl'), 0))
        self.assertEqual(struct.unpack_from('<6h', cache, 96+24), (-32768,)*3 + (32767,)*3)
        self.assertEqual(struct.unpack_from('<I', cache, 96+60), (1,))
        self.assertEqual(list(struct.iter_unpack('<HhHH', cache[160:])),
                         [(1, -1, 0, 0), (0, 1, 1, 0)])
        self.assertEqual(sc.validate(cache, bsp)['props'], 2)

    def test_stale_identity_and_corruption(self):
        bsp = fixture()
        cache = sc.build_cache(bsp)
        for offset in (0, 4, 8, 12, 16, 20, 24, 28, 32, len(cache)-1):
            changed = bytearray(cache)
            changed[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                sc.validate(changed, bsp)
        with self.assertRaises(ValueError):
            sc.validate(cache[:-1], bsp)
        bsp[1032] ^= 1
        with self.assertRaises(ValueError):
            sc.validate(cache, bsp)

    def test_bounded_input(self):
        bsp = fixture()
        game, = struct.unpack_from('<I', bsp, 8 + 35 * 16)
        leaves, = struct.unpack_from('<I', bsp, 8 + 10 * 16)
        prop = game + 20
        first = prop + 144
        for offset, fmt, value in [
                (4, 'I', 18), (8 + 16 * 10 + 12, 'I', 1), (game, 'I', 65536),
                (game+8, 'H', 1), (game+10, 'H', 5), (game+12, 'I', 0),
                (prop, 'I', 65536), (prop+132, 'I', 65536), (prop+136, 'H', 2),
                (prop+140, 'I', 65536), (first, 'f', float('nan')),
                (first+24, 'H', 1), (first+26, 'H', 65535), (first+28, 'H', 3),
                (leaves+4, 'h', 2), (leaves+6, 'H', 2), (leaves+8, 'h', 30)]:
            changed = bytearray(bsp)
            struct.pack_into('<'+fmt, changed, offset, value)
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                sc.build_cache(changed)
        for limit in [0, 8, 1035, len(bsp)-1]:
            with self.assertRaises(ValueError):
                sc.build_cache(bsp[:limit])

    def test_name_normalization(self):
        self.assertEqual(sc.model_name(b'Signs/One.MDL\0ignore'), b'signs/one.mdl')
        self.assertNotEqual(sc.model_name(b'Models/a_lit.mdl\0'), sc.model_name(b'a.mdl\0'))
        for invalid in [b'\0', b'no-nul.mdl', b'\xff.mdl\0', b'models/foo.wav\0']:
            with self.assertRaises(ValueError):
                sc.model_name(invalid)


if __name__ == '__main__':
    unittest.main()
