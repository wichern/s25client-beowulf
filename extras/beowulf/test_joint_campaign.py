# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from train_joint_campaign import assess, coin_bonus, loss_adjustment


class CampaignScore(unittest.TestCase):
    def test_exchange_uses_recruits_and_common_horizon(self):
        def stock(gf, a, b):
            return {"gf": gf, "players": [{"soldiers": a}, {"soldiers": b}]}

        game = {
            "recruitment_stocks": [
                stock(0, 40, 40),
                stock(100000, 35, 30),
                stock(101000, 0, 0),
            ],
            "recruitment_events": [
                {"gf": 100000, "player": 0, "count": 5},
                {"gf": 101000, "player": 1, "count": 50},
            ],
        }
        self.assertAlmostEqual(loss_adjustment(game, 0), -0.1)
        self.assertAlmostEqual(loss_adjustment(game, 1), -0.1)
        game["recruitment_events"] = []
        self.assertGreater(loss_adjustment(game, 0), loss_adjustment(game, 1))

    def test_coin_bonus(self):
        events = [
            {"player": 0, "event": "coin_delivery"},
            {"player": 0, "event": "coin_promotion", "front": 3, "rank": 4},
        ]
        game = {"military_defense_events": events}
        self.assertEqual(coin_bonus(game, 1), 0)
        self.assertGreater(coin_bonus(game, 0), 0)
        events.extend([events[1]] * 30)
        self.assertAlmostEqual(coin_bonus(game, 0), 0.35)

    def test_decisive_outcomes_dominate_timeouts(self):
        game = {
            "winner": None,
            "gf": 100000,
            "max_gf": 100000,
            "players": [
                {"stats": dict.fromkeys(("military", "merchandise", "country"), n)}
                for n in (100, 0)
            ],
            "recruitment_stocks": [{"players": [{"soldiers": 100}, {"soldiers": 0}]}],
        }
        self.assertAlmostEqual(assess(game, 0), 2)
        self.assertAlmostEqual(assess(game, 0), -assess(game, 1))
        self.assertGreater(assess(game | {"winner": 0}, 0), assess(game, 0))
        self.assertLess(assess(game | {"winner": 0}, 1), assess(game, 1))
        self.assertGreater(
            assess(game | {"winner": 0, "gf": 50000}, 0),
            assess(game | {"winner": 0}, 0),
        )
