"""Use an isolated lock and dummy processes so a live build cannot affect the tests."""
import fcntl
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/vita_benchmark'))
import scene_lock as guard


class SceneLockTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        folder = Path(tmp.name)
        self.lock = folder / 'lock'
        self.report = folder / 'report.json'
        self.marker = folder / 'launched'
        self.cmd = [sys.executable, '-c', 'import pathlib,sys; pathlib.Path(sys.argv[1]).touch()', str(self.marker)]
        # Exclude existing unrelated builds but preserve real /proc scans of the test children.
        scan = guard.compilers
        dummy = {'x87opt-dummy', 'clang++-23'}
        mock = patch.object(guard, 'compilers', side_effect=lambda: [row for row in scan() if row[1] in dummy])
        self.scan = mock.start()
        self.addCleanup(mock.stop)

    def check_run(self, expected, command=None):
        self.assertEqual(expected, guard.run(command or self.cmd, self.report, self.lock))
        data = json.loads(self.report.read_text())
        self.assertEqual(data['valid'], expected == 0)
        return data

    def test_idle_and_nonzero(self):
        data = self.check_run(0)
        self.assertTrue(self.marker.exists())
        self.assertGreaterEqual(data['scans'], 2)
        self.check_run(7, [sys.executable, '-c', 'exit(7)'])

    def test_busy_or_unreadable(self):
        with self.lock.open('w') as f:
            fcntl.flock(f, fcntl.LOCK_EX)
            self.assertTrue(self.check_run(125)['errors'])
        self.scan.side_effect = PermissionError('proc denied')
        self.assertTrue(self.check_run(125)['errors'])
        self.assertFalse(self.marker.exists())

    def test_monitor_failure_after_start(self):
        def scan():
            if self.marker.exists():
                raise OSError('inspection failed')
            return []
        self.scan.side_effect = scan
        data = self.check_run(125)
        self.assertEqual(data['child_exit'], 0)
        self.assertIn('inspection failed', data['errors'])

    def test_lock_replacement(self):
        data = self.check_run(125, [sys.executable, '-c',
            'import os,sys; os.unlink(sys.argv[1]); open(sys.argv[1], "w").close()', str(self.lock)])
        self.assertIn('lock file replaced', data['errors'])

    def test_locked_through_child(self):
        probe = """import fcntl,sys
with open(sys.argv[1]) as f:
    try:
        fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        sys.exit(0)
    sys.exit(1)
"""
        self.check_run(0, [sys.executable, '-c', probe, str(self.lock)])

    def test_existing_compiler_survives(self):
        with subprocess.Popen(['x87opt-dummy', '1'], executable='/bin/sleep') as proc:
            try:
                data = self.check_run(125)
                self.assertFalse(self.marker.exists())
                self.assertEqual(data['conflicts'][0]['phase'], 'before')
                self.assertIsNone(proc.poll())
            finally:
                proc.terminate()

    def test_started_after_launch(self):
        data = self.check_run(125, ['/bin/bash', '-c', 'exec -a clang++-23 /bin/sleep 0.4'])
        self.assertEqual(data['child_exit'], 0)
        self.assertEqual(data['conflicts'][0]['phase'], 'during')

    def test_names(self):
        for tool in ('cc1plus', 'clang-19', 'x87opt-tree', 'llc', 'ld.lld', 'arm-vita-eabi-gcc', 'opt'):
            self.assertRegex(tool, guard.COMPILER)
        for tool in ('Vita3K', 'python3', 'clangd', 'x64_x87opt'):
            self.assertNotRegex(tool, guard.COMPILER)


if __name__ == '__main__':
    unittest.main()
