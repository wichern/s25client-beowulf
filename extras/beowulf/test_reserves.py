# SPDX-License-Identifier: GPL-2.0-or-later
import tempfile
import unittest
from pathlib import Path

from train_reserves import (
    PROFILES,
    REFINED,
    SWAMP,
    V9,
    export,
    production,
    score,
    training_value,
)


class ReserveTests(unittest.TestCase):
    def test_export_preserves_front(self):
        with tempfile.TemporaryDirectory() as folder:
            for profile in PROFILES + REFINED:
                lines = export(Path(folder) / "model", profile).read_text().splitlines()
                self.assertEqual(lines[0], "BWFR10")
                self.assertEqual(tuple(map(int, lines[2].split())), profile)
                self.assertEqual(
                    [lines[1], *lines[3:]], V9.read_text().splitlines()[1:]
                )

    def test_refinement_rewards_late_iron(self):
        def example(iron):
            return {
                "start": (SWAMP, 1, 1, 350000),
                "fitness": 0,
                "outcome": 0,
                "windows": [{"produced_iron": n} for n in iron],
            }

        early = example([12, 0, 0, 0])
        late = example([0, 0, 0, 12])
        self.assertEqual(training_value(early, False), training_value(late, False))
        self.assertGreater(training_value(late, True), training_value(early, True))

    def test_window_differences(self):
        game = {
            "series": {
                "gf": [25000, 50000, 75000, 100000],
                "metric_names": ["produced_iron"],
                "players": [[[1], [6], [6], [8]], [[2], [3], [3], [3]]],
            }
        }
        self.assertEqual([w["produced_iron"] for w in production(game, 0)], [6, 2])
        self.assertEqual([w["produced_iron"] for w in production(game, 1)], [3, 0])
        self.assertEqual(production({}, 0), [])

    def test_sustained_output_and_outcomes(self):
        def window(n):
            return {
                "produced_iron": 5 * n,
                "produced_weapons": 4 * n,
                "produced_coins": 4 * n,
            }

        paced = [window(1)] * 7
        burst = [window(7)] + [window(0)] * 6
        self.assertGreater(score(paced, 0), score(burst, 0))
        self.assertGreater(score([], 1), score(paced, 0))
        self.assertGreater(score(burst, 0), score(paced, -1))
        self.assertEqual(score([window(0)] * 7, 0), 0)
