import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/vita_benchmark"))
from memory import summarize


class MemoryTest(unittest.TestCase):
    def test_boot_is_not_runtime_headroom(self):
        r = summarize("""[mem] free user RAM 367 MB, CDRAM 128 MB, phycont 1 MB
[mem] free user RAM 43 MB, CDRAM 128 MB, phycont 1 MB
[heap] 3 blocks, 324 MiB
[gxm] renderer up: 121856 KiB of CDRAM, 18432 KiB of RAM for buffers""")
        self.assertEqual(r["initial_free_user_mib"], 367)
        self.assertEqual(r["initial_guest_heap_mib"], 324)
        self.assertEqual(r["cdram_pool_reserved_kib"], 121856)
        for key in ("min_free_user_kib", "cdram_pool_peak_kib", "scratch_flushes"):
            self.assertIsNone(r[key])

    def test_independent_pools_and_cumulative_counts(self):
        r = summarize("""8.1 [gxm] frame 60: stats; 45000 + 3200 KiB used: textures 123, buffers 456 (8), targets 64, waiting 0;
[gxm] frame 120: stats; 40000 + 8000 KiB used: textures 222, buffers 345 (6), targets 64, waiting 1;
[mem] newlib used 99 KiB, kernel free user 6000 KiB, CDRAM 1024 KiB, phycont 1024 KiB
[mem] newlib used 90 KiB, kernel free user 5000 KiB, CDRAM 2048 KiB, phycont 1024 KiB
[gxm] a frame filled its 2 MB of scratch memory
[scratch] 1 flushes, 2048 KiB peak
[scratch] 2 flushes, 1910 KiB peak
[geometry] 10 evicted, 4 restored, 400 KiB backed
[geometry] 14 evicted, 10 restored, 300 KiB backed""")
        self.assertEqual(r["cdram_pool_peak_kib"], 45000)
        self.assertEqual(r["mapped_pool_peak_kib"], 8000)
        self.assertEqual(r["min_free_user_kib"], 5000)
        self.assertEqual(r["min_free_cdram_kib"], 1024)
        self.assertEqual(r["geometry_evictions"], 14)
        self.assertEqual(r["geometry_backed_peak_kib"], 400)
        self.assertEqual(r["scratch_flushes"], 3)
        self.assertTrue(r["pressure_logged"])
        self.assertFalse(r["oom_logged"])

    def test_paging(self):
        self.assertIsNone(summarize("")["geometry_saved_steps"])
        r = summarize("[paging] frame 600 slots 700 saved_steps 91000\n"
                      "[paging] frame 1200 slots 30 saved_steps 92000")
        self.assertEqual(r["geometry_saved_steps"], 92000)
        self.assertEqual(r["geometry_backed_slots"], 30)

    def test_failure_detection(self):
        r = summarize("[gxm] out of GPU memory: 1024 bytes wanted, 99 of 100 KiB used (500 times)")
        self.assertEqual(r["gpu_failures_lower_bound"], 500)
        self.assertTrue(r["oom_logged"])
        self.assertTrue(summarize("[heap] full asking 123 bytes")["oom_logged"])
        self.assertTrue(summarize("bloodlines runtime: out of guest memory")["oom_logged"])


if __name__ == "__main__":
    unittest.main()
