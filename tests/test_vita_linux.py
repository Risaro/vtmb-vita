import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools/vita_benchmark'))
from linux_report import result


class Stand(unittest.TestCase):
    def test_isolated_window(self):
        with tempfile.TemporaryDirectory() as root:
            out=Path(root)
            (out/'vtmb').write_bytes(b'test')
            (out/'binary.sha256').write_text(hashlib.sha256(b'test').hexdigest())
            for level in ('sm_hub_1','sm_pier_1'):
                d=out/level
                d.mkdir()
                log=d/'launch.log'
                text=f'''boot: command line "-game Unofficial_Patch_RU +map {level} +fps_max 240"
[gl] test
[gl] frame 1150 -> capture.png
[cpu] warm: 31 ms per frame over 1201 frames
[budget] stand 240 frames, 50 fps, p95 22 ms, p99 24 ms, max 31 ms
[cpu] idle: 18 ms per frame over 240 frames
[play] end
'''
                log.write_text(text)
                (d/'map.bsp').write_bytes(level.encode())
            self.assertEqual(result(out)['scenes']['CITY']['warmup_frames'],1200)
            log.write_text(text.replace('1150','1201'))
            with self.assertRaisesRegex(ValueError,'screenshot'):
                result(out)
            log.write_text(text)
            (d/'map.bsp').unlink()
            with self.assertRaisesRegex(ValueError,'fixture'):
                result(out)
