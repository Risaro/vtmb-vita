"""Synthetic BL_TREE logs. No game files or SDK required."""
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/vita_benchmark"))
import tree

NM = """81001000 T bl_tree_frame
81001041 t loc_200305E0
81001080 T native_draw
81001081 W native_draw_alias
81001100 D data_only
"""
LOG = """[startup] test
[time] [tree] base 0x81003001 us 1800000 frames 180
[tree] lane 0 ticks 10 empty 1 unstable 1 deep 1 full 1 unmatched 2 mismatch 1
[tree-fn] 0 81003041 7 3
[tree-fn] 0 81003080 4 2
[tree-fn] 0 81003100 1 1
[tree] lane 1 ticks 10 empty 0 unstable 0 deep 0 full 0 unmatched 0 mismatch 0
[tree-fn] 1 81003080 10 10
[tree] end rows 4
[other] line
"""


def summary(log=LOG, nm=NM):
    with patch.object(tree.subprocess, "check_output", return_value=nm):
        return tree.summarize(log, Path("vtmb.elf"))


class TreeTests(unittest.TestCase):
    def test_slide_thumb_tags_and_uncovered(self):
        report = summary()
        self.assertEqual(report["aslr_delta"], 0x2000)
        game = report["lanes"]["game"]
        self.assertEqual(game["coverage_pct"], 60)
        self.assertEqual(game["resolved_coverage_pct"], 50)
        self.assertEqual(game["uncovered_ms_per_frame"], 4)
        self.assertEqual(game["unresolved_self"], 1)
        self.assertEqual(game["unresolved"][0]["elf_address"], "0x81001100")
        self.assertTrue(any("mismatch" in w for w in report["warnings"]))
        guest, = game["top_guest"]
        self.assertEqual(guest["symbol"], "loc_200305E0")
        self.assertEqual(guest["exclusive_ms_per_frame"], 3)
        self.assertEqual(guest["inclusive_ms_per_frame"], 7)
        native = report["lanes"]["render"]["top_native"][0]
        self.assertEqual(native["symbol"], "native_draw")
        self.assertEqual(native["aliases"], ["native_draw_alias"])
        self.assertEqual(native["exclusive_ms_per_frame"], 10)

    def test_missing_data_or_invalid_counts(self):
        for text in ("", LOG+LOG, LOG.split("[tree] end")[0], LOG.replace("end rows 4", "end rows 3"),
                     LOG.replace("lane 0", "lane 1"), LOG.replace("3001 us", "3001 us invalid"),
                     LOG.replace("frames 180", "frames 60"), LOG.replace("ticks 10", "ticks 0"),
                     LOG.replace("7 3", "7 2"), LOG.replace("7 3", "8 3"), LOG.replace("7 3", "2 3"),
                     LOG.replace("81003041", "81003080"), LOG.replace("lane 1 ticks 10", "lane 1 ticks 9")):
            with self.subTest(text=text), self.assertRaises(ValueError):
                summary(text)
        for nm in ("", NM+"81001100 T bl_tree_frame\n"):
            with self.assertRaises(ValueError):
                summary(nm=nm)

    def test_zero_coverage_and_top_twenty(self):
        records = [f"[tree-fn] 0 {0x81003001+4*i:x} 21 {i}" for i in range(1,22)]
        text = "\n".join(["[tree] base 81003000 us 180000 frames 180",
                          "[tree] lane 0 ticks 231 empty 0 unstable 0 deep 0 full 0 unmatched 0 mismatch 0",
                          *records,
                          "[tree] lane 1 ticks 231 empty 231 unstable 0 deep 0 full 0 unmatched 0 mismatch 0",
                          "[tree] end rows 21"])
        lanes = summary(text)["lanes"]
        self.assertEqual(lanes["game"]["guest_self"], 231)
        self.assertEqual([r["self"] for r in lanes["game"]["top_guest"]], list(range(21,1,-1)))
        self.assertEqual(lanes["render"]["coverage_pct"], 0)
        self.assertEqual(lanes["render"]["top_native"], [])


if __name__ == "__main__":
    unittest.main()
