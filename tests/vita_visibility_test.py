"""Small synthetic VBSP 17 tests. No game files needed."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/vita_benchmark'))
from visibility import audit, point_leaf, pvs_rows


def fixture():
    bsp = bytearray(1036)
    struct.pack_into('<4sI', bsp, 0, b'VBSP', 17)

    def store(index, payload):
        struct.pack_into('<II', bsp, 8 + 16 * index, len(bsp), len(payload))
        bsp.extend(payload)

    store(0, b'"classname" "info_player_start"\n"origin" "2 0 0"')
    store(1, struct.pack('<4f4x', 1, 0, 0, 0))
    store(4, struct.pack('<5I2B', 2, 20, 0, 21, 0, 3, 2))
    store(5, struct.pack('<3i20x', 0, -1, -2))
    store(7, bytes(104 * 3))
    store(10, b''.join(struct.pack('<ihH12xHH8x', 0, i, 1, i * 2, 2) for i in range(2)))
    store(16, struct.pack('<4H', 0, 1, 1, 2))
    store(20, bytes(16))
    props = struct.pack('<I128xI3HI', 1, 3, 0, 1, 0, 2)
    props += struct.pack('<24x3H26x', 0, 0, 2) + struct.pack('<24x3H26x', 0, 2, 1)
    store(35, struct.pack('<I4sHHII', 1, b'prps', 0, 4, len(bsp) + 20, len(props)) + props)
    return bsp


class Visibility(unittest.TestCase):
    def test_candidate_union(self):
        result = audit(fixture())
        self.assertEqual(result['static_props'], 2)
        self.assertEqual(result['sample']['pvs_static_props'], 2)
        self.assertEqual(result['sample']['pvs_leaf_faces'], 3)
        back = audit(fixture(), (-1, 0, 0))['sample']
        self.assertEqual(back['cluster'], 1)
        self.assertEqual(back['pvs_static_props'], 1)
        self.assertEqual(back['pvs_leaf_faces'], 2)

    def test_run_lengths(self):
        table = struct.pack('<I', 9) + 9 * struct.pack('<II', 76, 0)
        self.assertEqual(list(pvs_rows(table + bytes([0, 1, 255]))), [256] * 9)
        for invalid in [[], [0], [0, 0], [0, 3], [0, 1], [1, 0, 2]]:
            with self.assertRaises(ValueError):
                list(pvs_rows(table + bytes(invalid)))

    def test_bad_geometry(self):
        with self.assertRaises(ValueError):
            point_leaf((0, 0, 0), [(1, 0, 0, 0)], [(0, 0, 0)])
        with self.assertRaises(ValueError):
            audit(fixture()[:-1])
        with self.assertRaises(ValueError):
            audit(fixture(), (float('nan'), 0, 0))


if __name__ == '__main__':
    unittest.main()
