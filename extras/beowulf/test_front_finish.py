# SPDX-License-Identifier: GPL-2.0-or-later
import tempfile
import unittest
from pathlib import Path

from analysis.finish_pairs import GOODS, ahead
from train_front_finish import PROFILES, V8, export, rank


class FinishPolicyTests(unittest.TestCase):
    def test_export_preserves_v8(self):
        with tempfile.TemporaryDirectory() as folder:
            for profile in PROFILES:
                model = export(Path(folder) / "model.txt", profile)
                lines = model.read_text().splitlines()
                self.assertEqual(lines[0], "BWFR9")
                self.assertEqual(tuple(map(int, lines[1].split())), profile)
                self.assertEqual(lines[2:], V8.read_text().splitlines()[1:])

    def test_rank(self):
        win = {"outcome": 1, "score": 1}
        loss = {"outcome": -1, "score": -1}
        lead = {"outcome": 0, "score": 0.95}
        self.assertGreater(rank([win, loss]), rank([lead, lead]))
        self.assertGreater(rank([win, lead]), rank([win, loss]))

    def test_lead_requires_both(self):
        game = {
            "series": {
                "gf": [50000],
                "metric_names": ["country", *GOODS],
                "players": [[[130, 2, 2, 2, 2]], [[100, 1, 1, 1, 1]]],
            }
        }
        self.assertTrue(ahead(game, 0, 50000))
        self.assertFalse(ahead(game, 1, 50000))
        self.assertFalse(ahead(game, 0, 25000))
        game["series"]["players"][1][0][0] = 130
        self.assertFalse(ahead(game, 0, 50000))
        game["series"]["players"][1][0] = [100, 1, 1, 1, 5]
        self.assertFalse(ahead(game, 0, 50000))
