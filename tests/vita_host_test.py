import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/vita_benchmark'))
from host import summarize


class HostTest(unittest.TestCase):
    def test_intervals(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'host.tsv'
            path.write_text('1\ta\t330\t0\t30\t800000\n2\ta\t360\t1\t31\t2800000\t2900000\n'
                            '3\tb\t480\t-\t-\t-\n4\ta\t570\t1\t32\t2700000\n'
                            '5\ta\t600\t0\t32\t800000\n6\tc\t420\t0\t10\t800000\n')
            summary = summarize([path])
            self.assertEqual(summary['a'],dict(samples=2,ac_throughout_samples=True,
                                               min_mhz=2700,median_mhz=2800,max_mhz=2900))
            self.assertIsNone(summary['b']['median_mhz'])
            self.assertIsNone(summary['b']['ac_throughout_samples'])
            self.assertFalse(summary['c']['ac_throughout_samples'])


if __name__ == '__main__':
    unittest.main()
