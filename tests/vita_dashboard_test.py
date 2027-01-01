import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/vita_benchmark'))
import dashboard
import run


class ResultTest(unittest.TestCase):
    def test_scoring(self):
        valid = dict(environment="vita3k", scenario="CITY", build="base", mode="production",
                     frames=240, valid=True, eligible=True, complete=True, crash=False, fps_avg=12)
        with tempfile.TemporaryDirectory() as tmp:
            files = []
            for i, overrides in enumerate([{}, dict(environment="hardware"), dict(mode="no_render"),
                    dict(eligible=False), dict(crash=True), dict(complete=False), dict(valid=False),
                    dict(scenario="MENU"), dict(scenario="EMPTY_SCENE"), dict(scenario="HIGH_OVERDRAW"),
                    dict(frames=0), dict(crash=None), dict(mode="profile"), dict(fps_avg=None)]):
                path = Path(tmp) / str(i)
                row = dict(valid, fps_avg=12 if i == 0 else 300)
                row.update(overrides)
                path.write_text(json.dumps(row))
                files.append(path)
            data = dashboard.update({}, files)
            self.assertEqual(len(data["runs"]), len(files))
            board = data["fastest_observed_run"]
            for env, index in [('hardware', 1), ('vita3k', 0)]:
                self.assertEqual(list(board[env]), ['CITY'])
                self.assertTrue(board[env]['CITY'].endswith('/' + str(index)))
            self.assertEqual(dashboard.update(data, files[:1], True)["fastest_observed_run"]["hardware"], {})

    def test_configuration(self):
        log = "[scale] guest 854x480, internal 480x272\n[gxm] scratch 2 x 3072 KiB\n"
        self.assertEqual(run.configuration_errors(dict(BL_PRESET='PERFORMANCE'), log), [])
        self.assertEqual(run.configuration_errors(dict(BL_PRESET='QUALITY'), log), ["resolution unconfirmed"])
        self.assertEqual(run.configuration_errors(dict(BL_RING_MB=2), log), ["scratch layout unconfirmed"])
        self.assertEqual(run.configuration_errors(dict(BL_PRESET='QUALITY', BL_INTERNAL_RES='480x272'), log), [])
        self.assertEqual(run.configuration_errors({}, ''), [])
        flags = dict(BL_PARTICLE_SCALE='0.5')
        self.assertEqual(run.configuration_errors(flags, 'BL_PARTICLE_SCALE=0.5'), ['particle scale command absent'])
        self.assertEqual(run.configuration_errors(flags, 'boot: game dir, command line "+particle_scale 0.5"'), [])


if __name__ == "__main__":
    unittest.main()
