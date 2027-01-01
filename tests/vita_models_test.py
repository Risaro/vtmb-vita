import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/vita_benchmark'))
from models import summarize

WINDOW = ('[studio-window] frame {frame} calls 120 prop_flag 90 other 29 unknown 1 character 20 '
          'reduced 110 preserved 3 names 2 overflow_calls 0 timed 1 guest_us 60500 '
          'prop_us 30000 other_us 30000 unknown_us 500')
LEADERS = ('[studio-model] frame {frame} rank 1 calls 90 guest_us 30000 name scenery/shop light.mdl\n'
           '[studio-model] frame {frame} rank 2 calls 29 guest_us 30000 name character/other.mdl')
EMPTY = ('[studio-window] frame 60 calls 0 prop_flag 0 other 0 unknown 0 character 0 '
         'reduced 0 preserved 0 names 0 overflow_calls 0 timed 0 guest_us 0 '
         'prop_us 0 other_us 0 unknown_us 0')
LOG = '\n'.join(('17.2 ' + WINDOW + '\n' + LEADERS).format(frame=i) for i in range(360, 661, 60))


class ModelTests(unittest.TestCase):
    def test_complete(self):
        r = summarize(LOG)
        self.assertEqual(r['calls'], 2)
        self.assertEqual(r['prop_flag'], 1.5)
        self.assertEqual(r['unknown'], .0167)
        self.assertEqual(r['guest_ms'], 1.0083)
        self.assertEqual(r['prop_ms'], .5)
        self.assertEqual(r['names_per_window'], 2)
        self.assertEqual(r['leaders'][0], dict(name='scenery/shop light.mdl', calls=1.5, guest_ms=.5))

    def test_zero_and_counts_only(self):
        r = summarize(EMPTY, 0, 60)
        self.assertEqual(r['calls'], 0)
        self.assertIsNone(r['guest_ms'])
        self.assertEqual(r['leaders'], [])
        self.assertEqual(summarize(EMPTY.replace('timed 0', 'timed 1'), 0, 60)['guest_ms'], 0)

    def test_bad_windows(self):
        for bad in ['', LOG.replace('frame 420', 'frame 415'), LOG + '\n' + LOG,
                    LOG.replace('timed 1', 'timed 0'), LOG.replace('guest_us 60500', 'guest_us 0'),
                    LOG.replace('calls 120', 'calls 119'), LOG.replace('prop_flag 90', 'prop_flag -1'),
                    LOG.replace('reduced 110', 'reduced 119'), LOG.replace('character 20', 'character 120')]:
            self.assertIsNone(summarize(bad))
        self.assertIsNone(summarize(LOG, 361, 479))
        self.assertIsNone(summarize(EMPTY + '\n' + WINDOW.format(frame=120), 0, 120))

    def test_only_complete_blocks(self):
        single = WINDOW.format(frame=480)
        self.assertEqual(summarize(single, 361, 539)['calls'], 2)
        self.assertIsNone(summarize(single, 361, 540))

    def test_absent_or_corrupt_leader_rows(self):
        for bad in [WINDOW.format(frame=420), LOG.replace('rank 2', 'rank 1'),
                    LOG.replace('calls 90', 'calls 91'), LOG.replace('frame 420 rank 2', 'missing')]:
            summary = summarize(bad, 360, 420)
            self.assertEqual(summary['calls'], 2)
            self.assertIsNone(summary['leaders'])


if __name__ == '__main__':
    unittest.main()
