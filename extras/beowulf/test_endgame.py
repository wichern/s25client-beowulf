# SPDX-License-Identifier: GPL-2.0-or-later
import tempfile
import unittest
from pathlib import Path

from train_endgame import PROFILES, TEST, TRAIN, V12, export, reward


class EndgameTests(unittest.TestCase):
    def test_schedule(self):
        self.assertEqual(len(set(TEST)), 108)
        self.assertEqual(len(set(TRAIN)), 24)
        self.assertFalse({x[1] for x in TEST} & {x[1] for x in TRAIN})

    def test_export(self):
        with tempfile.TemporaryDirectory() as folder:
            for profile in PROFILES:
                lines = export(Path(folder) / "model", profile).read_text().splitlines()
                self.assertEqual(lines[0], "BWFR13")
                self.assertEqual(tuple(map(int, lines[4].split())), profile)
                self.assertEqual(
                    lines[1:4] + lines[5:], V12.read_text().splitlines()[1:]
                )

    def test_paired_score(self):
        row = {"start": TRAIN[0], "outcome": 0}
        game = {"losses": 10, "remaining": 20, "high": 4, "land": 500}
        self.assertEqual(reward(row, row, game, game), 0)
        self.assertGreater(reward(row, row, dict(game, losses=8), game), 0)
        self.assertLess(reward(row, row, dict(game, land=400), game), 0)
        self.assertEqual(reward(row, dict(row, outcome=-1), game, game), 0)
        for outcome in [-1, 1]:
            self.assertEqual(
                reward(dict(row, outcome=outcome), row, game, game), outcome * 3
            )
        with self.assertRaises(ValueError):
            reward(dict(row, start=TRAIN[1]), row, game, game)
