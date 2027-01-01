import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from vita_frame_report import measure


def sample(frame, ms):
    return f"1.0 [gxm] frame {frame}: {ms} ms/frame (0.0 fps), 200 draws, 2.0 scenes; draw 5.0 ms, present 0.1 ms"


class FrameReport(unittest.TestCase):
    def test_equal_windows(self):
        lines = [sample(60, 0), sample(120, 10), sample(180, 30)]
        self.assertEqual(measure(lines, 60, 180), (50, 20, 5, 200, 2, None, None))
        lines.insert(2, "[scratch] 2 flushes, 2048 KiB peak, 819 KiB uniforms/frame")
        with self.assertRaises(ValueError):
            measure(lines, 60, 180)
        lines.append("[scratch] 0 flushes, 700 KiB peak, 500 KiB uniforms/frame")
        self.assertEqual(measure(lines, 60, 180)[-2:], (2, 2048))

    def test_invalid_windows(self):
        for middle in ([], [sample(180, 0)], [sample(180, 10)] * 2,
                       ["[load] reading foo.bsp", sample(180, 10)]):
            with self.assertRaises(ValueError):
                measure([sample(120, 20)] + middle + [sample(240, 20)], 60, 240)


if __name__ == "__main__":
    unittest.main()
