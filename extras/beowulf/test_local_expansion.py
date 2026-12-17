# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from train_local_expansion import ALLOW, candidates, explore, games, model


class LocalExpansion(unittest.TestCase):
    def test_intervention_defaults_off(self):
        parts = model(ALLOW).split()
        self.assertEqual(parts[0], "BWR12")
        self.assertEqual([int(x) for x in parts[-16:]], ALLOW + [0, 0])

    def test_held_out_seeds(self):
        seeds = {s[1] for s in candidates()}
        self.assertTrue(seeds.isdisjoint(s[1] for s in games(290200, 10, 400000)))

    def test_wait_then_reconsider(self):
        def simulate(base, start, wait):
            decisions = [
                [gf, 3, 7, int(k > wait), *ALLOW]
                for k, gf in enumerate([34000, 44000, 54000], 1)
            ]
            return {
                "gf": 90000,
                "max_gf": 90000,
                "winner": int(wait == 1),
                "players": [{"expansion_decisions": decisions}],
                "supply_producer_events": [],
                "recruitment_events": [],
            }

        with (
            TemporaryDirectory() as folder,
            patch("train_local_expansion.simulate", simulate),
        ):
            rows = explore(Path(folder), ["test", 1, 0, 90000])
            self.assertEqual([r["gf"] for r in rows], [34000, 44000])
            self.assertEqual([r["value"] for r in rows], [4, -4])
