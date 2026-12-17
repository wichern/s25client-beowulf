# SPDX-License-Identifier: GPL-2.0-or-later
import tempfile
import unittest
from pathlib import Path

from analysis.expansion_mines import mine_results
from train_expansion import CONTROLS, PROFILES, TEST, TRAIN, V11, export, reward


class ExpansionTests(unittest.TestCase):
    def test_schedule(self):
        self.assertEqual(len(set(TEST)), 108)
        self.assertEqual(len(set(TRAIN)), 18)
        self.assertFalse({x[1] for x in TEST} & {x[1] for x in TRAIN})
        self.assertTrue(
            all(
                cost and reserve and minimum
                for cost, reserve, minimum in PROFILES[len(CONTROLS) :]
            )
        )

    def test_export(self):
        with tempfile.TemporaryDirectory() as folder:
            for profile in PROFILES:
                lines = export(Path(folder) / "model", profile).read_text().splitlines()
                self.assertEqual(lines[0], "BWFR12")
                self.assertEqual(tuple(map(int, lines[3].split())), profile)
                self.assertEqual(
                    lines[1:3] + lines[4:], V11.read_text().splitlines()[1:]
                )

    def test_rebuild_is_separate(self):
        def event(name, gf, x=1, player=0):
            return {
                "event": name,
                "type": 11,
                "gf": gf,
                "x": x,
                "y": 1,
                "player": player,
            }

        data = {
            "gf": 1000,
            "mining_order_events": [
                event("expansion_ready", 100),
                event("queued", 300),
                event("expansion_ready", 400),
            ],
            "supply_producer_events": [
                event("output", 50, 2),
                event("output", 150, 2),
                event("output", 160),
                event("output", 170, 1, 1),
                event("output", 500),
            ],
        }
        self.assertEqual(
            mine_results(data, 0), [(11, 1, 60, True), (11, 1, 100, False)]
        )

    def test_sustained_chain(self):
        def score(amounts, coal=True):
            return reward(
                {
                    "outcome": 0,
                    "windows": [
                        {
                            "mined_coal": 2 * n if coal else 0,
                            "mined_iron_ore": n,
                            "produced_iron": n,
                        }
                        for n in amounts
                    ],
                }
            )

        steady = [20, 20, 5, 5, 5, 5, 5]
        self.assertGreater(score(steady), score([20, 20, 25, 0, 0, 0, 0]))
        self.assertGreater(score(steady), score(steady, False))
        self.assertLess(score(steady), reward({"outcome": 1}))
        self.assertLess(reward({"outcome": -1}), score([0] * 7))
        with self.assertRaises(ValueError):
            score([1])
