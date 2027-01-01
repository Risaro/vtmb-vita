import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/vita_benchmark"))
from phase import summarize


ROW = ("[phase] ms: wait+input 0.6 server 9.3 client 7.6 screen 29.2 "
       "sound1 0.0 sound 0.0 sound2 0.3 tail 0.0")


class PhaseTest(unittest.TestCase):
    def test_absent(self):
        r = summarize("[budget] gxm 240 frames")
        self.assertEqual(r["windows"], 0)
        self.assertIsNone(r["screen_ms"])
        self.assertIsNone(r["latest_server_ms"])

    def test_full_windows(self):
        r = summarize("41.87 " + ROW + "\n" + ROW.replace("29.2", "24.7"))
        self.assertEqual(r["windows"], 2)
        self.assertEqual(r["screen_ms"], 26.95)
        self.assertEqual(r["latest_screen_ms"], 24.7)
        self.assertEqual(r["wait_input_ms"], 0.6)
        self.assertEqual(r["sound_ms"], 0)
        self.assertEqual(r["sound2_ms"], 0.3)
        self.assertFalse(any("cpu" in key for key in r))

    def test_corrupt_windows(self):
        r = summarize("\n".join([ROW, ROW[:-4], ROW.replace("server", "client"),
                                 *(ROW.replace("9.3", v) for v in ("-1", "nan", "inf", "x"))]))
        self.assertEqual(r["windows"], 1)
        self.assertEqual(r["invalid_windows"], 6)
        self.assertEqual(r["latest_server_ms"], 9.3)


if __name__ == "__main__":
    unittest.main()
