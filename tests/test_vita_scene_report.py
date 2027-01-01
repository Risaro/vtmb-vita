import sys
import unittest
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/vita_benchmark'))
from scene_report import scopes,NAMES

INIT='[scene-init] mode=1 props=8\n'
DATA=''.join(f'[scene] 420 {name} n=4 calls=20 us=8000 self=4000 static=1000 server=0\n' for name in NAMES)
CACHE='[scene-cache] 420 map=1 instances=10 found=9 static_draws=12 studio_draws=15 box=0/10/1 pose=0/8/1 mismatch=0 disabled=0 invalid=0\n'

class Scene(unittest.TestCase):
    def test_inclusive(self):
        r=scopes(INIT+DATA+CACHE,360,420)
        self.assertEqual(r['scopes']['static']['inclusive_ms'],2)
        self.assertEqual(r['scopes']['studio']['exclusive_ms'],1)
        self.assertEqual(r['scopes']['draw']['in_static_ms'],.25)
        self.assertEqual(r['cache']['box_checked'],10)
        self.assertEqual(r['sample_frames'],4)

    def test_bad_windows(self):
        for log in (INIT+DATA,DATA+CACHE,INIT+DATA*2+CACHE,INIT+DATA+CACHE*2,
                    INIT+DATA.replace('n=4','n=2')+CACHE,
                    INIT+DATA.replace('server=0','server=4000')+CACHE):
            with self.assertRaises(ValueError):
                scopes(log,360,420)
