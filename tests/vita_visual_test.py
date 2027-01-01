"""Synthetic capture statistics and optional integration with local run PNGs."""
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/vita_benchmark'))
from visual import HEIGHT, WIDTH, inspect, regions, samples


class VisualTest(unittest.TestCase):
    def setUp(self):
        self.tiles = [(20+i, 45, 50, 8) for i in range(98)]

    def test_blank(self):
        for color, expected in [(0, 'black_scene'), (4, 'black_scene'), (63, 'blank_scene')]:
            tiles = regions(bytes([color]) * (3 * WIDTH * HEIGHT))
            self.assertEqual(len(tiles), 98)
            tiles[42] = (180, 90, 30, 80)
            self.assertIn(expected, inspect(tiles)['flags'])

    def test_local_motion(self):
        moved = self.tiles.copy()
        moved[20:23] = [(210, 170, 140, 50)] * 3
        self.assertFalse(inspect(moved, self.tiles)['flags'])

    def test_geometry_and_contrast(self):
        for tile, flag in [((0, 0, 0, 0), 'new_black_regions'),
                           ((180, 0, 190, 8), 'scene_change')]:
            self.assertIn(flag, inspect([tile]*20 + self.tiles[20:], self.tiles)['flags'])
        noisy = [(r, g, b, 40) for r, g, b, _ in self.tiles]
        self.assertIn('contrast_change', inspect(noisy, self.tiles)['flags'])

    def test_dimensions(self):
        # Check decoder routing for hardware and emulator without writing any frames.
        with tempfile.TemporaryDirectory() as tmp, patch('visual.subprocess.run') as decoder:
            path = Path(tmp) / 'capture.png'
            decoder.return_value.returncode = 0
            decoder.return_value.stdout = bytes(WIDTH * HEIGHT * 3)
            for w, h in ((960, 544), (1024, 600), (8000, 600)):
                path.write_bytes(b'\x89PNG\r\n\x1a\n\0\0\0\rIHDR' + struct.pack('>II', w, h) + bytes(9))
                if w == 8000:
                    with self.assertRaises(ValueError):
                        samples(path)
                    self.assertEqual(decoder.call_count, 2)
                else:
                    samples(path)
                    self.assertEqual('-crop' in decoder.call_args.args[0], w == 1024)

    def test_local_captures(self):
        runs = ROOT / 'build/bench/runs'
        paths = {name: runs / name / 'screen.png'
                 for name in ('city35', 'city39', 'city37full', 'beach35', 'beach39', 'beach37full')}
        if not shutil.which('magick') or not all(p.is_file() for p in paths.values()):
            self.skipTest('requires local benchmark captures and ImageMagick')
        grids = {name: regions(samples(p)) for name, p in paths.items()}
        for scene in ('city', 'beach'):
            for tag in ('39', '37full'):
                self.assertFalse(inspect(grids[scene + tag], grids[scene + '35'])['flags'])
        self.assertIn('scene_change', inspect(grids['city39'], grids['beach35'])['flags'])


if __name__ == '__main__':
    unittest.main()
