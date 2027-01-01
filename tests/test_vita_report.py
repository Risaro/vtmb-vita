"""Synthetic timing and format tests. No game assets or device required."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/vita_benchmark"))
import report


def batch(last, dt=10000):
    return f"[bench] {last}" + f" {dt},1200,98,1240,210" * 30 + "\n"


def result(text):
    return report.summarize(text, "vita3k", "BEACH", "test", 30, 90)


class ReportTest(unittest.TestCase):
    def test_loads(self):
        rows = report.map_loads("""[load] camera active at 1 ms
[load] reading a.bsp at 20 ms
[load] reading a.bsp at 40 ms
[load] camera active at 200 ms
[load] camera active at 212 ms
[load] reading b.bsp at 222 ms
[load] reading c.bsp at 240 ms
[load] camera active at 230 ms
[load] camera active at 265 ms""")
        self.assertEqual([r["read_to_camera_ms"] for r in rows], [180,None,25])
        self.assertEqual([r["map"] for r in rows], ["a","b","c"])

    def test_gxm_isolation(self):
        def read(text):
            return report.summarize(text,"vita3k","BEACH","test",300,360)
        log = ("[config] BL_BENCH_MODE=no_gxm_draws\n[load] reading sm_pier_1.bsp at 3 ms\n"
               "[input] camera 1\n"+batch(330)+batch(360)+"[bypass] frame 360 skipped 1200\n")
        self.assertFalse(read(log)["valid"])
        log = log.replace(",98,1240,",",0,0,")
        self.assertTrue(read(log)["valid"])
        self.assertFalse(read(log)["eligible"])
        self.assertEqual(read(log)["subsystems"]["bypassed_draws_per_frame"],20)
        self.assertFalse(read(log.replace("skipped 1200","skipped 0"))["valid"])
        self.assertFalse(read(log.replace("no_gxm_draws","production"))["eligible"])

    def test_producer_isolation(self):
        def read(text):
            return report.summarize(text,"vita3k","BEACH","test",360,420)
        log = ("[config] BL_BENCH_MODE=no_draw_commands\n[load] reading sm_pier_1.bsp at 3 ms\n"
               "[input] camera 1\n"+batch(390)+batch(420)+"[drop] frame=420 calls=1200\n")
        self.assertFalse(read(log)["valid"])
        log = log.replace(",98,1240,",",0,0,")
        self.assertTrue(read(log)["valid"])
        self.assertFalse(read(log)["eligible"])
        for bad in [log.replace("calls=1200","calls=0"), log.replace("frame=420","frame=360"),
                    log+"[drop] frame=420 calls=1\n", log.replace("no_draw_commands","production")]:
            self.assertFalse(read(bad)["valid"])
            self.assertFalse(read(bad)["eligible"])

    def test_longest_draw(self):
        rows = ['[gxm] frame 60:', '[drawmax] frame 12 us 15500 type 4 count 10 vs 5 ps 6',
                '[gxm] frame 120:', '[drawmax] frame 88 us 1000 type 5 count 6 vs 0 ps 2']
        value = report._subsystems(rows, 0, 120)['longest_draw']
        self.assertEqual(value, dict(frame=12, ms=15.5, primitive=4, count=10,
                                     vertex_shader=5, pixel_shader=6))
        self.assertIsNone(report._subsystems(rows[:-1], 0, 120))
        self.assertIsNone(report._subsystems(rows[:-1]+[rows[-1].replace('88','24')], 0, 120))

    def test_cache_visits(self):
        rows = ['[visits] frame 60 slots 512 checks 6000 hits 4800',
                '[visits] frame 120 slots 512 checks 3000 hits 2400']
        summary = report._subsystems(rows, 0, 120)
        self.assertEqual(summary['cache_slots'], 512)
        self.assertEqual(summary['cache_locked_checks_per_frame'], 15)
        self.assertIsNone(report._subsystems(rows[:1], 0, 120))
        self.assertIsNone(report._subsystems([rows[0],rows[1].replace('512','64')],0,120))

    def test_uniform_staging(self):
        lines = ['[gxm] frame 60:', '[uniform] avoided 120 staging bytes',
                 '[gxm] frame 120:', '[uniform] avoided 360 staging bytes']
        self.assertEqual(report._subsystems(lines, 0, 120)['staging_saved_bytes_per_frame'], 4)
        self.assertIsNone(report._subsystems(lines[:-1], 0, 120))

    def test_metrics(self):
        rows = batch(60) + batch(90).replace("10000", "40000", 1)
        r = result(rows)
        self.assertTrue(r["valid"])
        self.assertAlmostEqual(r["fps_avg"], 1000 / 10.5)
        self.assertEqual((r["fps_median"], r["fps_1pct_low"]), (100, 25))
        self.assertEqual((r["p95_ms"], r["p99_ms"], r["worst_ms"]), (10, 40, 40))
        self.assertEqual((r["render_ms"], r["present_ms"]), (1.2, .21))
        self.assertEqual((r["draws"], r["triangles"]), (98, 1240))
        self.assertEqual(r["worst_frame"], dict(frame=61, frame_ms=40, render_ms=1.2,
                                               draws=98, triangles=1240, present_ms=.21))
        self.assertIsNone(result(batch(60))["worst_frame"])
        self.assertIsNone(r["asset_stalls"])
        self.assertIsNone(r["gpu_ms"])
        self.assertIsNone(r["shader_stall_ms"])
        self.assertIn("100.000", report.markdown(r))

    def test_failure_detection(self):
        ok = batch(60) + batch(90)
        for log in ("", batch(60), batch(90) + batch(60), batch(60, 0) + batch(90),
                    batch(60) + ok, ok + "[crash] sig 11", ok + "[heap] full asking",
                    ok + "[gxm] line 341: sceGxmBeginScene", "[input] camera 0\n" + ok,
                    batch(60) + "[load] reading foo.bsp at 100 ms\n" + batch(90)):
            self.assertFalse(result(log)["valid"])
        self.assertIsNone(result(batch(60))["fps_avg"])
        self.assertIsNone(result("")["crash"])
        self.assertTrue(result(ok + "[crash] sig 11")["crash"])

    def test_regression(self):
        ok = result(batch(60)+batch(90))
        slow = result(batch(60, 16000) + batch(90))
        self.assertIn("fps_avg", report.compare(ok, slow)["regressions"])
        self.assertFalse(report.compare(slow, ok)["regressions"])
        for mismatch in (dict(ok, environment="hardware"), dict(ok, start=42), result("")):
            with self.assertRaises(ValueError):
                report.compare(ok, mismatch)

    def test_subsystems(self):
        log = (batch(90) + batch(120) +
               "[queue] 120 bytes 60000 count/us space 1/30000 frame 3/60000 drain 0/0 image 1/600 stream 0/0\n"
               "[gxm] frame 120: ...\n[scratch] 1 flushes, 206 KiB peak, 112 KiB uniforms/frame\n"
               "[io] bulk 10 calls 1000000 bytes 10000 us 2 stalls 9000 stall_us 6000 max_us\n"
               "[gxm] shader 4321ffff0000ffff 60 ms, peak 150 KiB\n")
        r = report.summarize(log, "hardware", "CITY", "dev", 60, 120)
        self.assertEqual(r["subsystems"]["queue_frame_wait_ms"], 1)
        self.assertEqual(r["subsystems"]["scratch_flushes"], 1)
        self.assertEqual(r["shader_stall_ms"], 60)
        self.assertEqual((r["asset_stalls"], r["asset_stall_ms"]), (2, 9))

    def test_specialized(self):
        text = ("[config] BL_BENCH_MODE=no_render\n" + batch(90) + batch(120) +
                "[d3d] frame=120 window=60 SetTexture=180 SetRenderState=120\n"
                "[gxm] frame 120: ...\n[uniform] reused 600 buffers, saved 1200 KiB\n"
                "[shader] 1200 specialized, 2400 eligible\n"
                "[sync] overflow 1200 us, segment 1 waits 6000 us\n")
        r = report.summarize(text, "vita3k", "BEACH", "test", 60, 120)
        self.assertFalse(r["eligible"])
        self.assertEqual(r["subsystems"]["d3d_calls_per_frame"]["SetTexture"], 3)
        self.assertEqual(r["subsystems"]["segment_wait_ms"], .1)
        self.assertEqual(r["subsystems"]["specialized_draws_per_frame"], 20)
        self.assertEqual(r["subsystems"]["eligible_draws_per_frame"], 40)
        self.assertEqual(r["subsystems"]["saved_vs_kib_per_frame"], 20)
        with self.assertRaises(ValueError):
            report.compare(r, dict(r,mode="production"))

    def test_gameplay_evidence(self):
        capture = "[input] camera 1\n" + batch(60) + batch(90)
        self.assertFalse(result(capture)["eligible"])
        self.assertFalse(result("[load] reading sm_hub_1.bsp at 0 ms\n" + capture)["valid"])
        self.assertTrue(result("[load] reading sm_pier_1.bsp at 0 ms\n" + capture)["eligible"])

    def test_runtime_format(self):
        # Exercise the actual C emitter across two resets of the 60-frame sum.
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "bench"
            subprocess.run(["cc", "-Iruntime/plat", "-Iruntime/d3d9", "-Wall", "-Werror",
                            "-x", "c", "-", "-o", str(exe)], input="""
#include "d3d9_bench.h"
#include <stdarg.h>
void plat_log(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); puts("");
}
int main(void) {
    for (unsigned n = 1; n <= 150; n++)
        gxm_bench_sample(n, n*25000, ((n-1)%60+1)*500, 300, 24000, 50);
}
""", cwd=ROOT, text=True, check=True)
            data = subprocess.check_output([exe], text=True)
            r = report.summarize(data, "hardware", "MENU", "test", 1, 150)
            self.assertEqual((r["frames"], r["render_ms"], r["fps_avg"]), (149, .5, 40))

    def test_cli(self):
        with tempfile.TemporaryDirectory() as d:
            path = Path(d)
            script = [sys.executable, report.__file__]
            for i, dt in enumerate((10000, 13000)):
                (path / "log").write_text(batch(60, dt) + batch(90, dt))
                subprocess.run(script + ["summarize", "log", "--scenario", "CITY", "--build", str(i),
                                         "--environment", "vita3k", "--start", "30", "--end", "90",
                                         "--json", str(i)], cwd=path, check=True)
            p = subprocess.run(script + ["compare", "0", "1", "--json", "diff", "--markdown", "diff.md"], cwd=path)
            self.assertEqual(p.returncode, 1)
            self.assertIn("p95_ms", json.loads((path / "diff").read_text())["regressions"])
            self.assertIn("Regressions", (path / "diff.md").read_text())


if __name__ == "__main__":
    unittest.main()
