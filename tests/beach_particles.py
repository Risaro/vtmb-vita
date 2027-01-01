"""python3 tests/beach_particles.py"""
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from native.beach_particles import case_misses, map_definitions, packed_particles, spawn_rates


class ParticleTest(unittest.TestCase):
    def test_packed(self):
        with tempfile.TemporaryDirectory() as root:
            directory = Path(root)
            path = directory / 'pack000.vpk'
            name = b'particles/example.txt'
            data = b'Particle { spawn { particle "drop" rate "1~2" } }'
            entry = struct.pack('<I', len(name)) + name + struct.pack('<II', 0, len(data))
            path.write_bytes(data + entry + struct.pack('<IIB', 1, len(data), 0))
            self.assertEqual(packed_particles(directory), {'example.txt': [(path, 0, len(data))]})
            self.assertEqual(spawn_rates(data), {'drop':'1~2'})
            path.write_bytes(struct.pack('<IIB', 100, 0, 0))
            with self.assertRaises(ValueError):
                packed_particles(directory)

    def test_case(self):
        with tempfile.TemporaryDirectory() as root:
            directory = Path(root)
            (directory / 'example.txt').touch()
            text = 'Missing file at a (target path: ux0:/vtmb/unofficial_patch_ru/particles/Example.txt)'
            self.assertEqual(case_misses(text, directory), ['Example.txt'])
            self.assertEqual(case_misses(text.replace('Example.txt', 'example.txt'), directory), [])

    def test_map(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / 'map.bsp'
            block = b'{ "particle_definition" "fixture" "active" "0" }' * 3
            path.write_bytes(struct.pack('<4sIII', b'VBSP', 17, 16, len(block)) + block)
            self.assertEqual(map_definitions(path), [dict(name='fixture', initial_active='0', count=3)])


if __name__ == '__main__':
    unittest.main()
