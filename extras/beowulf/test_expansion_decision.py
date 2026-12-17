# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from copy import deepcopy

from train_expansion_decision import ALLOW, compare_pair, fit, model


class OrderDecision(unittest.TestCase):
    def setUp(self):
        decisions = [[20000, 10, 20, 1, *ALLOW], [30000, 8, 7, 1, *ALLOW]]
        self.a = {
            "players": [{"expansion_decisions": decisions}],
            "recruitment_events": [],
            "supply_producer_events": [],
            "gf": 60000,
            "max_gf": 400000,
            "winner": 0,
        }
        self.b = deepcopy(self.a)
        self.b["players"][0]["expansion_decisions"][1][3] = 0
        self.b["winner"] = 1

    def test_only_second_order(self):
        row = compare_pair(self.a, self.b, 0, 2)
        self.assertEqual(row["value"], 4)
        self.assertEqual(row["gf"], 30000)
        self.b["players"][0]["expansion_decisions"][0][3] = 0
        with self.assertRaises(ValueError):
            compare_pair(self.a, self.b, 0, 2)

    def test_reject_earlier_divergence(self):
        self.b["recruitment_events"].append({"gf": 29999, "player": 0, "count": 1})
        with self.assertRaises(ValueError):
            compare_pair(self.a, self.b, 0, 2)

    def test_learn_distance(self):
        rows = [
            {"features": [1, -d, *([0] * 6)], "value": v}
            for d, v in [(10, 2), (40, -2)]
        ]
        weights = fit(rows, 4)
        self.assertGreater(weights[0] - 10 * weights[1], 0)
        self.assertLess(weights[0] - 40 * weights[1], 0)
        self.assertEqual(model(weights).split()[-1], "0")
        self.assertEqual(model(ALLOW, 2).split()[-1], "2")
