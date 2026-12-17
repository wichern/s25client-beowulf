# SPDX-License-Identifier: GPL-2.0-or-later
import tempfile
import unittest
from pathlib import Path

from train_joint_reserves import (
    EXTRA,
    PROFILES,
    TRAINING,
    V9,
    export,
    late_games,
    reward,
)
from train_reserves import test_starts as evaluation_starts


def game(values):
    return {
        "start": TRAINING[0],
        "outcome": 0,
        "windows": [{"produced_iron": v} for v in values],
    }


class JointTests(unittest.TestCase):
    def test_schedule(self):
        a, b = [
            {row[:3] for row in rows} for rows in (TRAINING, evaluation_starts(116200))
        ]
        self.assertEqual((len(a), len(b)), (18, 108))
        self.assertFalse(a & b)

    def test_export(self):
        with tempfile.TemporaryDirectory() as folder:
            for profile in PROFILES + EXTRA:
                lines = export(Path(folder) / "joint", profile).read_text().splitlines()
                self.assertEqual(lines[0], "BWFR11")
                self.assertEqual(tuple(map(int, lines[2].split())), profile)
                self.assertEqual(
                    [lines[1], *lines[3:]], V9.read_text().splitlines()[1:]
                )

    def test_balance(self):
        early = game([20, 10, 6, 0, 0, 0, 0])
        late = game([10, 4, 8, 8, 2, 2, 2])
        joint = game([20, 10, 0, 0, 2, 2, 2])
        self.assertEqual(late_games([joint, early, late]), 2)
        self.assertAlmostEqual(reward(joint, early, late), 1)
        self.assertAlmostEqual(
            reward(joint, dict(early, start=list(early["start"])), late), 1
        )
        for row in (early, late):
            self.assertLess(reward(row, early, late), 1)
        self.assertGreater(reward(dict(joint, outcome=1), early, late), 1)
        self.assertLess(reward(dict(joint, outcome=-1), early, late), 0)
        with self.assertRaises(ValueError):
            reward(dict(joint, start=TRAINING[1]), early, late)
