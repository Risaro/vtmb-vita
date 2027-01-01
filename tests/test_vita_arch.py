from pathlib import Path
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/vita_benchmark'))
from architecture import windows

SAMPLE = """[arch] last=419 n=60 invalid=0 input=6000 server=600000 client=120000 screen=1800000 audio=18000 tail=12000
[arch-model] last=420 frames=4 calls=20 us=20000
[arch-power] 360 arm=444 gpu=222 bus=222 ac=1 battery=99
[arch-power] 420 arm=444 gpu=222 bus=222 ac=1 battery=99
[arch-thread] game 360 rc=0 clocks=0 mask=70000 cpu=0 switches=0
[arch-thread] game 420 rc=0 clocks=0 mask=70000 cpu=0 switches=0
"""


class Windows(unittest.TestCase):
    def test_scopes(self):
        r=windows(SAMPLE,360,420)
        self.assertAlmostEqual(r['phase_sum_ms'],42.6)
        self.assertEqual(r['model_ms'],5)
        self.assertIsNone(r['threads']['game']['raw_clock_delta'])
        self.assertFalse(r['power_issues'])

    def test_missing_or_duplicate(self):
        for text in (SAMPLE+SAMPLE, SAMPLE.replace('n=60','n=59'), SAMPLE.replace('frames=4','frames=0')):
            with self.assertRaises(ValueError):
                windows(text,360,420)

    def test_power(self):
        r=windows(SAMPLE.replace('420 arm=444','420 arm=333').replace('ac=1','ac=0'),360,420)
        self.assertEqual(len(r['power_issues']),2)


if __name__=='__main__':
    unittest.main()
