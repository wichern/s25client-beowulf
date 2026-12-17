# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from train_expansion_return import (
    TEST,
    TEST27,
    TRAIN,
    V25,
    VALID,
    VALID27,
    bonus,
    delta,
    model_text,
)


class ExpansionReturn(unittest.TestCase):
    def test_equal_duration_and_own_output_only(self):
        def game(end, count):
            events = [
                {"player": p, "gf": t, "event": event, "ware": "GoodType::" + ware}
                for p, t, event, ware in [
                    (0, 10, "output", "Coal"),
                    (0, 11, "output", "Coal"),
                    (1, 10, "output", "IronOre"),
                    (0, 10, "input", "Iron"),
                    (0, 10, "output", "IronOre"),
                    (0, 10, "output", "Iron"),
                ]
            ]
            return {
                "gf": end,
                "supply_producer_events": events if count else [],
                "recruitment_events": [
                    {"player": p, "gf": t, "count": count}
                    for p, t in [(0, 10), (0, 11), (1, 10)]
                ],
            }

        a, b = game(11, 3), game(10, 0)
        self.assertEqual(delta(a, b, 0), (1, 1, 1, 3))
        self.assertEqual(delta(b, a, 0), (-1, -1, -1, -3))
        self.assertEqual(delta(a, a, 0), (0, 0, 0, 0))

    def test_reward(self):
        self.assertEqual(bonus((0, 0, 0, 0)), 0)
        self.assertLess(bonus((30, 20, 0, -5)), 0)
        self.assertGreater(
            bonus((25, 15, 10, 5)), bonus((25, 15, 0, 0)) + bonus((0, 0, 10, 5))
        )

    def test_distinct_starts(self):
        self.assertEqual(len({s[:3] for s in TRAIN + VALID + TEST}), 96)

    def test_expansion_weights_preserve_v25(self):
        weights = [-5, 1, 2, 3, 4, 5]
        model = model_text(weights, True).split()
        self.assertEqual(model[0], "BWR10")
        self.assertEqual(model[1:-6], V25[1:])
        self.assertEqual(list(map(int, model[-6:])), weights)
        self.assertEqual(model_text(V25[-11:], False).split(), V25)

    def test_gate_starts(self):
        self.assertEqual(len({s[:3] for s in TRAIN + VALID27 + TEST27}), 96)
        self.assertTrue(set(VALID27).issubset(TEST))
        self.assertTrue(set(TEST27).isdisjoint(TEST))
