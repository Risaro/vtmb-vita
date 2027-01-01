import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/vita_benchmark'))
from attribution import summarize

EMPTY = ('[studio-draws] frame 60 producer 0 attributed 0 prop 0 other 0 unknown 0 overflow 0 names 0')
ROW = ('[studio-draws] frame {f} producer 600 attributed 420 prop 330 other 60 unknown 30 overflow 10 names 4\n'
       '[studio-draw-model] frame {f} rank 1 calls 45 draws 240 name scenery/street light.mdl\n'
       '[studio-draw-model] frame {f} rank 2 calls 21 draws 60 name scenery/car.mdl\n'
       '[studio-draw-model] frame {f} rank 3 calls 30 draws 50 name character/npc.mdl')
LOG = '\n'.join('12.7 ' + ROW.format(f=f) for f in range(360, 661, 60))


class Attribution(unittest.TestCase):
    def test_complete(self):
        r = summarize(LOG)
        self.assertEqual(r['producer'], 10)
        self.assertEqual(r['outside'], 3)
        self.assertEqual(r['attributed'], 7)
        self.assertEqual(r['prop'], 5.5)
        self.assertEqual(r['overflow'], .1667)
        self.assertEqual(r['leaders'][0], dict(name='scenery/street light.mdl', draws=4, calls=.75))

    def test_empty_and_absent(self):
        r = summarize(EMPTY, 0, 60)
        self.assertEqual(r['leaders'], [])
        self.assertEqual(r['attributed'], 0)
        self.assertIsNone(summarize('[studio-window] frame 60', 0, 60))
        self.assertIsNone(summarize(EMPTY, 0, 120))
        self.assertIsNone(summarize(EMPTY, 1, 119))

    def test_invalid_totals_or_coverage(self):
        self.assertIsNone(summarize(LOG + '\n' + LOG))
        for field, value in [('prop 330', 'prop 300'), ('producer 600', 'producer 100'),
                             ('overflow 10', 'overflow 400'), ('frame 480', 'frame 415'),
                             ('calls 21', 'calls 0'), ('rank 1', 'rank 3'), ('names 4', 'names 3'),
                             ('draws 60', 'draws 48'), ('draws 240', 'draws 320'),
                             ('draws 50', 'draws 10'), ('other 60', 'other -1')]:
            self.assertIsNone(summarize(LOG.replace(field, value)), field)

    def test_leaders_are_lower_bounds(self):
        text = ROW.format(f=60) + '\n' + EMPTY.replace('frame 60', 'frame 120')
        self.assertEqual(summarize(text, 0, 120)['leaders'][0]['draws'], 2)
        self.assertIsNone(summarize(text.replace('rank 3', 'missing'), 0, 120))


if __name__ == '__main__':
    unittest.main()
