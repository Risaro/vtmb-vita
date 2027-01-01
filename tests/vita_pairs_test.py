import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/'tools/vita_benchmark'))
import pairs
import report


class PairTest(unittest.TestCase):
    def setUp(self):
        self.base = dict.fromkeys(report.METRICS, 10)
        self.base.update(environment="vita3k", scenario="CITY", maps=["sm_hub_1"],
                         build="A", mode="production", start=360, end=600, complete=True,
                         valid=True, crash=False, eligible=True, config={"BL_DATA_DIR":"A"})

    def test_staging(self):
        b = dict(self.base, build="B", config={"BL_DATA_DIR":"B", "BL_DIRECT_UNIFORMS":1},
                 fps_avg=9, subsystems={"staging_saved_bytes_per_frame":10000})
        diff = pairs.matching(self.base,b)
        self.assertEqual(diff["regressions"], ["fps_avg"])
        self.assertEqual(diff["subsystems"]["staging_saved_bytes_per_frame"], [None,10000])

    def test_workload(self):
        for changes, keys in [(dict(draws=10.5), []), (dict(draws=11, triangles=9), ["draws", "triangles"])]:
            row = pairs.matching(self.base,dict(self.base,build="B",**changes))
            self.assertEqual(row["workload_flags"], keys)
            self.assertFalse(row["regressions"])

    def test_power_check(self):
        pair = dict(before="a", after="b")
        power = {"a":dict(ac_throughout_samples=True)}
        self.assertEqual(pairs.power_check(pair,power), "unavailable")
        power["b"] = dict(ac_throughout_samples=False)
        self.assertEqual(pairs.power_check(pair,power), "battery observed")
        power["b"]["ac_throughout_samples"] = True
        self.assertEqual(pairs.power_check(pair,power), "AC sampled")

    def test_different(self):
        for args in [dict(config={"BL_INTERNAL_RES":"480x272"}), dict(mode="rain_half"),
                     dict(eligible=False), dict(scenario="BEACH"), dict(complete=False), dict(crash=True)]:
            with self.assertRaises(ValueError):
                pairs.matching(self.base,dict(self.base,**args))


if __name__ == "__main__":
    unittest.main()
