import sys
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
