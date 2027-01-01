import sys
import unittest
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/vita_benchmark'))
from breakdown import window, comparison


class Timing(unittest.TestCase):
    def test_phase(self):
        log = '[phase60] last=419 samples=60 server_us=120000 client_us=0 screen_us=90000 rest_us=0'
        self.assertEqual(window(log,'phase60',360,420)['screen_ms'],1.5)
        for bad in [log,log.replace('60 server','59 server'),log.replace('419','420')]:
            self.assertIsNone(window(bad,'phase60'))
        self.assertIsNone(window(log.replace('60 server','59 server'),'phase60',360,420))

    def test_queue(self):
        log = ''.join(f'[encode] frame={f} calls=300 draw_us=60000\n' for f in range(420,601,60))
        self.assertEqual(window(log,'encode'),dict(calls=5,draw_ms=1))
        for bad in [log+log,log.replace('420','480'),log.replace('600 calls','601 calls'),log.replace('300','-1')]:
            self.assertIsNone(window(bad,'encode'))

    def test_contrasts(self):
        a = dict(scenario='BEACH',eboot_sha256='a',power_screen=True,draws=300,frame_ms=100)
        self.assertFalse(comparison(a,dict(a,draws=0))['production_eligible'])
        for b in [dict(a,scenario='CITY'),dict(a,eboot_sha256='b')]:
            with self.assertRaises(ValueError):
                comparison(a,b)


if __name__ == '__main__':
    unittest.main()
