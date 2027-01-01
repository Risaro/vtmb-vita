import sys
import struct
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/vita_benchmark'))
import rain


class RainTest(unittest.TestCase):
    data = b''.join(b'spawn { particle "' + name + b'"\r\n rate "1,5~10"\r\n}\r\n'
                    for name in (b'RainDrops', b'RainMist', b'RainDrops2'))

    def test_scale(self):
        self.assertEqual(rain.scaled(self.data, 1), self.data)
        self.assertEqual(rain.scaled(self.data, 2), self.data.replace(b'1,5~10', b'1,3~5'))
        self.assertEqual(rain.scaled(self.data, 4), self.data.replace(b'1,5~10', b'1,1~3'))

    def test_invalid(self):
        for invalid in [self.data+b'rate "3"', self.data.replace(b'~', b'.'), b'', self.data*2]:
            with self.assertRaises(ValueError):
                rain.scaled(invalid, 2)

    def test_packed(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            seed, box = root/'seed', root/'box'
            source, dest = [folder/'Vampire'/'pack001.vpk' for folder in (seed,box)]
            source.parent.mkdir(parents=True)
            dest.parent.mkdir(parents=True)
            name = b'particles/Rain_Box_emitter.txt'
            table = struct.pack('<I',len(name))+name+struct.pack('<II',4,len(self.data))
            archive = b'head'+self.data+table+struct.pack('<IIB',1,4+len(self.data),0)
            source.write_bytes(archive)
            dest.hardlink_to(source)
            args = seed,box,'mod',root,'packed_half'
            with self.assertRaises(ValueError):
                rain.packed_fixture(*args,True)
            dest.unlink()
            dest.write_bytes(archive)
            rain.packed_fixture(*args,True)
            expected = rain.scaled(self.data,2).ljust(len(self.data),b' ')
            self.assertEqual(dest.read_bytes(),archive.replace(self.data,expected))
            self.assertEqual(source.read_bytes(),archive)
            rain.packed_fixture(*args,False)
            dest.write_bytes(archive)
            with self.assertRaises(ValueError):
                rain.packed_fixture(*args,False)

    @patch.object(rain, 'emitter', return_value=data)
    def test_restore(self, _):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            target = root/'mod'/'particles'/rain.NAME
            target.parent.mkdir(parents=True)
            with self.assertRaises(RuntimeError):
                with rain.fixture(root, 'mod', root, 'rain_half'):
                    self.assertEqual(target.read_bytes(), rain.scaled(self.data, 2))
                    raise RuntimeError()
            self.assertFalse(target.exists())
            target.write_bytes(b'old')
            with self.assertRaises(ValueError):
                with rain.fixture(root, 'mod', root, 'rain_full'):
                    pass
            self.assertEqual(target.read_bytes(), b'old')


if __name__ == '__main__':
    unittest.main()
