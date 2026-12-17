# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from unittest.mock import patch

from analysis.resource_duration import depleted
from train_campaign_supply import expansion_score, score


class SupplyDuration(unittest.TestCase):
    @patch("train_campaign_supply.score", return_value=0)
    def test_expansion_rewards_only_outcomes(self, _):
        p = {"deposit_orders": 10, "claimed_sites": 0, "targeted_mines": 0}
        game = {"winner": None, "players": [p]}
        self.assertEqual(expansion_score(game, 0), 0)
        p["claimed_sites"] = 1
        self.assertGreater(expansion_score(game, 0), 0)
        p["targeted_mines"] = 1
        self.assertAlmostEqual(expansion_score(game, 0), 0.4)
        game["winner"] = 0
        self.assertEqual(expansion_score(game, 0), 0)

    def test_temporary_gap(self):
        def end(values):
            return depleted(
                [(t, {"mine_coal": v}) for t, v in enumerate(values)], "coal"
            )

        self.assertEqual(end([0, 5, 0, 3, 0, 0]), 4)
        self.assertIsNone(end([0, 0]))
        self.assertIsNone(end([1, 0, 2]))

    @patch("train_campaign_supply.assess", return_value=0)
    def test_deliveries_over_time(self, _):
        def value(times):
            return score(
                {
                    "winner": None,
                    "max_gf": 200000,
                    "recruitment_events": [
                        {"player": 0, "gf": t, "count": 6} for t in times
                    ],
                },
                0,
            )

        self.assertGreater(value([110000, 140000]), value([110000, 120000]))
        self.assertEqual(value([100000]), 0.18)
