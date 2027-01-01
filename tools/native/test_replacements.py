"""python3 tools/native/test_replacements.py (no game or SDK required)."""
import json
import unittest
from hotspots import aggregate
from audit_replacements import HERE, profile, validate


class ReplacementTest(unittest.TestCase):
    def setUp(self):
        self.rows = json.loads((HERE / 'replacements.json').read_text())['replacements']

    def test_source_links(self):
        validate(self.rows)

    def test_duplicate_address(self):
        with self.assertRaises(ValueError):
            validate(self.rows + self.rows[:1])

    def test_stack_cleanup(self):
        for row in self.rows:
            with self.subTest(symbol=row['symbol']), self.assertRaises(ValueError):
                validate([dict(row, pop_bytes=row['pop_bytes'] + 4)])

    def test_relocation_and_markers(self):
        rows = profile("""[gxm] frame 480: test
[prof] 100 samples, base 0x81002000
[prof] 81003000:20 3:6 81003010:4
[prof] 81003000:3""", {0x81001000: 'bl_prof_frame', 0x81002000: 'loc_20114780'})
        self.assertEqual(rows, [(480, 100, {'loc_20114780':23, '3':6, 'unknown':4})])

    def test_complete_intervals(self):
        data = aggregate([(240, 100, {'1': 40}), (360, 100, {'1': 60}),
                          (420, 100, {'1': 80, 'loc_20114780': 10})], 360)
        self.assertEqual(data['unreported'], 10)
        self.assertEqual(data['top'][0], dict(symbol='draw', samples=80, percent=80))
        with self.assertRaises(ValueError):
            aggregate([(360, 100, {'1': 40})], 360)

    def test_malformed_profile(self):
        for s in ('[prof] 200:1', '[prof] 1 samples, base 0x100\n[prof] 1:2', ''):
            with self.subTest(s=s), self.assertRaises(ValueError):
                profile(s, {0x100:'bl_prof_frame'})


if __name__ == '__main__':
    unittest.main()
