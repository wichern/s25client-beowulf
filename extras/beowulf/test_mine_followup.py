# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from unittest.mock import patch

from analysis.mine_followup import targets
from train_campaign_supply import followup_score


class MineFollowup(unittest.TestCase):
    def setUp(self):
        claim = {
            "player": 0,
            "type": 11,
            "gf": 20000,
            "x": 10,
            "y": 12,
            "event": "claimed",
        }
        self.output = claim | {"event": "output", "gf": 25000}
        self.game = {
            "winner": None,
            "mining_order_events": [claim],
            "supply_producer_events": [],
        }

    def test_require_correct_mine_after_claim(self):
        self.game["supply_producer_events"] = [
            self.output | change
            for change in ({"player": 1}, {"type": 12}, {"gf": 15000}, {"x": 13})
        ]
        self.assertEqual(targets(self.game, 0), [{"claimed"}])

    @patch("train_campaign_supply.score", return_value=0)
    def test_nearby_production_counts_once(self, _):
        self.assertLess(followup_score(self.game, 0), 0)
        self.game["supply_producer_events"] = [self.output | {"x": 12}] * 2
        self.assertAlmostEqual(followup_score(self.game, 0), 0.4)
        self.assertNotIn("output", targets(self.game, 0)[0])
        self.game["winner"] = 1
        self.assertEqual(followup_score(self.game, 0), 0)
