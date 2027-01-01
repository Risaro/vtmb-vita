import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from vita_frame_report import loads, measure


def sample(frame, ms):
    return f"1.0 [gxm] frame {frame}: {ms} ms/frame (0.0 fps), 200 draws, 2.0 scenes; draw 5.0 ms, present 0.1 ms"


class FrameReport(unittest.TestCase):
    def test_bulk_read_to_camera(self):
        lines = [
            "[load] camera active at 1 ms",
            "9.20 [load] reading Home.bsp at 100 ms",
            "[load] reading home.bsp at 120 ms",
            "[load] camera active at 240 ms",
            "[load] camera active at 305 ms",
            "[load] reading home.bsp at 400 ms",
            "[save] reading save contents at 490 ms",
            "[load] reading home.bsp at 500 ms",
            "[load] reading beach.bsp at 600 ms",
            "[load] camera active at 900 ms",
            "[load] reading city.bsp at 1000 ms",
        ]
        self.assertEqual(list(loads(lines)), [
            ("Home.bsp", 100, 140), ("home.bsp", 400, None), ("home.bsp", 500, None),
            ("beach.bsp", 600, 300), ("city.bsp", 1000, None)])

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
                       ["[load] reading foo.bsp", sample(180, 10)],
                       ["[save] reading save contents at 2 ms", sample(180, 10)]):
            with self.assertRaises(ValueError):
                measure([sample(120, 20)] + middle + [sample(240, 20)], 60, 240)


if __name__ == "__main__":
    unittest.main()
