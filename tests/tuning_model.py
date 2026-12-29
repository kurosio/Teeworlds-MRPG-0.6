"""Run the server's standalone evaluator against the real generated seed."""
import json
import math
import os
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

    @unittest.skipUnless(os.getenv('EDITOR_MODEL'), 'optional Editor Studio comparison')
    def test_editor_preview(self):
        php = """require $argv[1];
            $input = json_decode(stream_get_contents(STDIN), true, 16, JSON_THROW_ON_ERROR);
            echo json_encode(tuning_simulate($input['settings'], $input['request']), JSON_THROW_ON_ERROR);"""
        for request in [{}, dict(level=17, profile='boss', party=3, scale=135, tier=3, depth=4),
                        dict(level=60, context='map', mob_power=750, mob_level=35, boss=True),
                        dict(level=1, context='quest', mob_power=25),
                        dict(level=100, context='dungeon', mob_power=400, boss=True, party=4, depth=100)]:
            with self.subTest(request=request):
                expected = simulate(self.settings, **request)
                output = subprocess.run(['php', '-r', php, os.environ['EDITOR_MODEL']],
                                        input=json.dumps(dict(settings=self.settings, request=request)),
                                        text=True, capture_output=True, timeout=5, check=True)
                actual = json.loads(output.stdout)
                self.assertEqual(len(expected), len(actual))
                for i, (row, preview) in enumerate(zip(expected, actual)):
                    self.assertEqual(row.keys(), preview.keys())
                    for key, value in row.items():
                        if isinstance(value, float):
                            self.assertAlmostEqual(value, preview[key], delta=1e-10 * max(1, abs(value)),
                                                   msg=f'cell {i}: {key}')
                        else:
                            self.assertEqual(value, preview[key], f'cell {i}: {key}')

    def test_reference(self):
        cells = simulate(self.settings, level=60, context='dungeon')
        self.assertEqual(len(cells), 12)
        self.assertAlmostEqual(cells[6]['hp'], 3600)
        self.assertAlmostEqual(cells[6]['dps'], 26000 / 112.5)
        self.assertAlmostEqual(cells[6]['ttd'], 37.5)
        for index, gear in [(2, .75), (6, 1.), (10, 1.3)]:
            self.assertAlmostEqual(cells[index]['ttk'], 12 * gear**(-.65))

    def test_dimensions(self):
        cells = simulate(self.settings)
        self.assertEqual(cells, simulate(self.settings))
        self.assertLess(len(json.dumps(cells)), 2 * 1024 * 1024)
        self.assertEqual(len({(r['level'],r['gear'],r['context'],r['build']) for r in cells}), 432)
        self.assertFalse(any(r['outside'] for r in cells if r['context'] != 'map'))

    def test_modifiers(self):
        def fight(**args):
            return simulate(self.settings, level=60, context='dungeon', **args)[6]
        base = fight()
        self.assertAlmostEqual(fight(party=3)['hp']/base['hp'], 3**.85)
        self.assertAlmostEqual(fight(scale=150)['hp']/base['hp'], 1.5)
        self.assertTrue(fight(scale=150)['manual_override'])
        self.assertAlmostEqual(fight(profile='boss')['ttk'], 72)
        self.assertAlmostEqual(fight(profile='boss')['ttd'], 30 / .9)
        self.settings['mobs.profiles']['miniboss'] = [300,125]
        self.assertAlmostEqual(fight(profile='miniboss')['ttk'], 36)
        self.assertAlmostEqual(fight(tier=3)['threat']/base['threat'], 1.8)
        self.assertAlmostEqual(fight(tier=3)['gold']/base['gold'], 2.2 * 1.8**.85)
        self.settings['ctx.ttk']['dungeon'] = 9
        self.assertAlmostEqual(fight()['ttk'], 13.5)
        with self.assertRaises(subprocess.CalledProcessError):
            fight(profile='unknown')

    def test_damage_budget(self):
        subprocess.run([BINARY, '--check-damage-budget'], check=True, timeout=5)

    def test_map_stats_are_fixed(self):
        cells = simulate(self.settings, context='map', level=60, mob_power=800, party=4)
        self.assertEqual({(row['hp'], row['dps']) for row in cells}, {(800, 20 / 1.5)})
        self.assertGreater(cells[0]['ttk'], cells[-1]['ttk'])
        self.assertLess(cells[0]['ttd'], cells[8]['ttd'])

    def test_fixed_boss_hp_matches_authored_power(self):
        for power in (1, 800, 25000, 2147483647):
            for level in (1, 60):
                rows = simulate(self.settings, context='map', level=level, mob_level=30,
                                mob_power=power, profile='boss', party=24, scale=350, tier=3, depth=100)
                self.assertEqual({row['hp'] for row in rows}, {power})
                for row in rows:
                    self.assertAlmostEqual(row['dps'], max(1, power // 40) * 35 / 30)
                self.assertLess(rows[0]['ttd'], rows[8]['ttd'])

    def test_fixed_hp_ignores_context_targets_and_elite_profile(self):
        self.settings['ctx.ttk']['map'] = 250
        for power in (250, 15000):
            rows = simulate(self.settings, context='map', level=100, mob_power=power,
                            profile='elite', scale=275, party=4)
            self.assertEqual({row['hp'] for row in rows}, {power})

    def test_adaptive_power_tunes_every_build(self):
        for context in ('scenario', 'dungeon', 'quest'):
            for boss in (False, True):
                fights = [simulate(self.settings, level=45, context=context, boss=boss, party=4, mob_power=power)
                          for power in (1, 25, 100, 400, 1000000)]
                for low, high in zip(fights, fights[1:]):
                    for easier, harder in zip(low, high):
                        self.assertGreater(harder['hp'], easier['hp'])
                        self.assertGreater(harder['dps'], easier['dps'])
                        self.assertLess(harder['ttd'], easier['ttd'])
                        if boss:
                            self.assertGreaterEqual(easier['ttk'], 60)
                            self.assertGreaterEqual(harder['ttd'], 30)
                self.assertFalse(any(row['manual_override'] for row in fights[2]))
                self.assertTrue(all(row['manual_override'] for row in fights[3]))

    def test_power_respects_catalog_bounds(self):
        self.settings['mobs.min_power'] = 25
        self.settings['mobs.max_power'] = 400
        for context in ('scenario', 'dungeon', 'quest'):
            request = dict(level=30, context=context)
            self.assertEqual(simulate(self.settings, **request, mob_power=1),
                             simulate(self.settings, **request, mob_power=25))
            self.assertEqual(simulate(self.settings, **request, mob_power=10000),
                             simulate(self.settings, **request, mob_power=400))

    def test_depth_rises_without_multiplying_damage_at_the_hp_rate(self):
        cells = [simulate(self.settings, level=60, context='dungeon', depth=depth)[6] for depth in (0, 5, 25, 100)]
        for early, late in zip(cells, cells[1:]):
            self.assertGreater(late['hp'] / early['hp'], late['dps'] / early['dps'])
            self.assertGreater(late['dps'], early['dps'])
        self.assertAlmostEqual(cells[-1]['hp'] / cells[0]['hp'], 1 + math.log(16))

    def test_boss_targets_across_rosters_and_levels(self):
        for level in (1, 60, 10000):
            for party in (1, 4, 64):
                for context in ('scenario', 'dungeon', 'quest'):
                    cells = simulate(self.settings, level=level, context=context, party=party,
                                     profile='elite', boss=True, tier=3, depth=100, scale=1)
                    for row in cells:
                        self.assertGreaterEqual(row['ttk'] + 1e-8, 60)
                        self.assertAlmostEqual(row['ttd'], 30 / .9)


if __name__ == '__main__':
    unittest.main()
