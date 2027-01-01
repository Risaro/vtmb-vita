import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/vita_benchmark"))
import draws


def sample(frame, **changes):
    counters = dict(submit_us=61000, draws=100, errors=0, dp=10, dip=70, up=12, iup=8, tiny=25,
                    back=84, offscreen=16, no_color=1, alpha_only=2, opaque=64, tested=10,
                    blended=23, tex_none=1, tex_default=40, tex_model=20, tex_ui=15,
                    tex_beam=4, tex_world=20, pairs=61, program=41, fixed=30, texture=21,
                    stream=10, uniform=6, contiguous=2)
    counters.update(changes)
    return f"[drawprofile] frame={frame} " + " ".join(f"{k}={v}" for k, v in counters.items()) + "\n"


class DrawTest(unittest.TestCase):
    def test_window(self):
        text = sample(360, errors=1) + sample(420, submit_us=73000) + "[gxm] frame 480:\n"
        text += "prefix " + sample(480) + sample(540) + sample(600) + sample(660)
        result = draws.summarize(text)
        self.assertEqual(result["submit_ms"], 1.0667)
        self.assertNotIn("submit_us", result)
        self.assertEqual(result["draws"], 1.6667)
        self.assertEqual(result["pairs"], 1.0167)
        self.assertEqual(result["contiguous"], .0333)

    def test_empty_draw_window(self):
        row = sample(60, **dict.fromkeys(draws.FIELDS, 0))
        result = draws.summarize(row, 0, 60)
        self.assertTrue(result and not any(result.values()))

    def test_missing_and_duplicate(self):
        a, b = sample(60), sample(120)
        for text in ("", a, b, b + a, a + a + b, a + b + b, a + sample(90) + b):
            self.assertIsNone(draws.summarize(text, 0, 120))
        for start, end in ((0, 119), (1, 120), (60, 60), (120, 60), (-60, 120)):
            self.assertIsNone(draws.summarize(a + b, start, end))

    def test_corruption(self):
        for key in ("dp", "offscreen", "tested", "tex_none", "errors", "tiny", *draws.FUNNEL):
            self.assertIsNone(draws.summarize(sample(60, **{key: 101}), 0, 60))
        self.assertIsNone(draws.summarize(sample(60, pairs=80), 0, 60))
        row = sample(60)
        for text in (row.replace(" tiny=25", ""), row.replace("dp=10", "dp=-10"),
                     row.replace("program=41", "program=62"), row.rstrip() + " dip=70"):
            self.assertIsNone(draws.summarize(text, 0, 60))


if __name__ == "__main__":
    unittest.main()
