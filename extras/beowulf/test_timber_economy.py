# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from train_timber_economy import missing_beer, reward


class TimberReward(unittest.TestCase):
    def setUp(self):
        self.row = {
            "boards": 260,
            "iron": 15,
            "weapons": 7,
            "recruits": 8,
            "land": 1800,
            "coins": 13,
            "starving": 3,
        }

    def test_missing_beer(self):
        def sample(gf, stores):
            return {"gf": gf, "players": [{"warehouses": stores}]}

        equipped = [0, 0, 1, 1, 0, 1]
        beer = [0, 0, 0, 0, 1, 0]
        game = {
            "recruitment_stocks": [
                sample(20000, [equipped]),
                sample(21000, [equipped, beer]),
                sample(22000, [beer]),
                sample(50000, [equipped]),
                sample(51000, [equipped]),
            ]
        }
        self.assertEqual(missing_beer(game, 0), 1)

    def test_saturated_boards(self):
        self.assertGreater(reward(self.row | {"boards": 280}), reward(self.row))
        self.assertEqual(
            reward(self.row | {"boards": 280}), reward(self.row | {"boards": 400})
        )

    def test_production_chain(self):
        for key in ["iron", "weapons", "recruits"]:
            self.assertGreater(
                reward(self.row | {key: self.row[key] + 1}), reward(self.row)
            )
        self.assertLess(reward(self.row | {"starving": 4}), reward(self.row))

    def test_early_result(self):
        self.assertGreater(reward({"outcome": 1}), reward(self.row))
        self.assertLess(reward({"outcome": -1}), reward(self.row))
        with self.assertRaises(ValueError):
            reward({"outcome": 0})
