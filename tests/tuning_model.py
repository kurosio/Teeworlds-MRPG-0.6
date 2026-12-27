"""Run the server's standalone evaluator against the real generated seed."""
import json
from pathlib import Path
import subprocess
import sys
import unittest

BINARY = Path(sys.argv.pop(1)).resolve()
CATALOG = Path(__file__).resolve().parents[1] / 'src/game/server/core/balance/catalog.inc'


def simulate(settings, **params):
    result = subprocess.run([BINARY], input=json.dumps({'settings': settings, 'request': params}),
                            check=True, capture_output=True, text=True, timeout=5)
    return json.loads(result.stdout)


class Tuning(unittest.TestCase):
    def setUp(self):
        rows = [json.loads('[' + line[1:-2] + ']') for line in CATALOG.read_text().splitlines() if line.startswith('{')]
        self.settings = {row[1]: json.loads(row[2]) for row in rows}
        self.assertEqual(len(self.settings), 53)
        self.assertEqual(sum(row[0] for row in rows), 20)
        self.assertEqual(self.settings['mobs.mode'], 'off')

    def test_reference(self):
        cells = simulate(self.settings, level=60, context='dungeon')
        self.assertEqual(len(cells), 12)
        self.assertAlmostEqual(cells[6]['hp'], 2400)
        self.assertAlmostEqual(cells[6]['dps'], 26000 / 75)
        self.assertAlmostEqual(cells[6]['ttd'], 25)
        for index, seconds in [(2,9.6),(6,8),(10,6.7)]:
            self.assertAlmostEqual(cells[index]['ttk'], seconds, delta=.05)

    def test_dimensions(self):
        cells = simulate(self.settings)
        self.assertEqual(cells, simulate(self.settings))
        self.assertLess(len(json.dumps(cells)), 2 * 1024 * 1024)
        self.assertEqual(len({(r['level'],r['gear'],r['context'],r['build']) for r in cells}), 432)
        self.assertFalse(any(r['outside'] for r in cells))

    def test_modifiers(self):
        def fight(**args):
            return simulate(self.settings, level=60, context='dungeon', **args)[6]
        base = fight()
        self.assertAlmostEqual(fight(party=3)['hp']/base['hp'], 3**.85)
        self.assertAlmostEqual(fight(scale=150)['hp']/base['hp'], 1.5)
        self.assertTrue(fight(scale=150)['manual_override'])
        self.assertAlmostEqual(fight(profile='boss')['ttk'], 32)
        self.settings['mobs.profiles']['miniboss'] = [300,125]
        self.assertAlmostEqual(fight(profile='miniboss')['ttk'], 24)
        self.assertAlmostEqual(fight(tier=3)['threat']/base['threat'], 1.8)
        self.assertAlmostEqual(fight(tier=3)['gold']/base['gold'], 2.2 * 1.8**.85)
        self.settings['ctx.ttk']['dungeon'] = 9
        self.assertAlmostEqual(fight()['ttk'], 9)
        with self.assertRaises(subprocess.CalledProcessError):
            fight(profile='unknown')


if __name__ == '__main__':
    unittest.main()
