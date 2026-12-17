# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from types import SimpleNamespace

import numpy as np

from .feature_names import ALL_BUILDING_TYPES, build_order_names
from .metrics import METRIC_NAMES
from .rollout import conversion_rewards, opening_examples


class ConversionTest(unittest.TestCase):
    def setUp(self):
        self.frames = np.arange(0, 60_001, 10_000)
        self.own = np.zeros((len(self.frames), len(METRIC_NAMES)))
        self.other = self.own.copy()
        self.record = SimpleNamespace(recruit_frames=[])
        self.land = METRIC_NAMES.index("country")
        self.own[:, self.land] = self.other[:, self.land] = 100

    def pay(self):
        return conversion_rewards(
            self.own, self.other, self.frames, self.record, 60_000
        )

    def test_idle_mines_and_stockpiling(self):
        idle = self.pay()
        self.own[:, METRIC_NAMES.index("produced_iron")] = 10
        self.own[1:, METRIC_NAMES.index("mined_coal")] = 100
        self.own[1:, METRIC_NAMES.index("mined_iron_ore")] = 100
        np.testing.assert_array_equal(idle, self.pay())
        np.testing.assert_allclose(idle, [0, 0, 0, -1 / 12, -1 / 12, -1 / 12])

    def test_first_output_is_early_and_paid_once(self):
        self.own[1:, METRIC_NAMES.index("produced_iron")] = 1
        self.assertAlmostEqual(self.pay()[0], 0.65 * (1 - 10000 / 35000))
        self.assertEqual(self.pay()[2], 0)

    def test_transit_and_recruitment(self):
        self.own[1:, METRIC_NAMES.index("produced_iron")] = 10
        self.own[2:, METRIC_NAMES.index("produced_weapons")] = 6
        before = self.pay()
        self.record.recruit_frames = [20000] * 3
        np.testing.assert_allclose(self.pay() - before, [0, 0.1, 0, 0, 0, 0])

    def test_gains_and_reversals_after_recruitment(self):
        self.own[1:, METRIC_NAMES.index("produced_iron")] = 10
        self.own[1:, METRIC_NAMES.index("produced_weapons")] = 6
        self.record.recruit_frames = [20000]
        before = self.pay()
        self.own[1, self.land] = 300
        self.own[5, self.land] = 300
        np.testing.assert_allclose(self.pay() - before, [0, 0, 0, 0, 0.5, -0.5])

    def test_short_game(self):
        self.frames //= 10
        np.testing.assert_array_equal(self.pay(), 0)


class OpeningTest(unittest.TestCase):
    def setUp(self):
        self.names = build_order_names(7)
        self.step = SimpleNamespace(
            kind=0,
            gf=7000,
            action=1,
            action_mask=np.ones(41, dtype=bool),
            policy_global=np.zeros(len(self.names)),
        )

    def targets(self):
        steps = [self.step] * 5
        return [ALL_BUILDING_TYPES[action] for _, _, action in opening_examples(steps)]

    def test_examples_are_unique_and_do_not_force_actions(self):
        self.assertEqual(self.targets(), ["Ironsmelter", "CoalMine", "IronMine"])
        self.assertEqual(self.step.action, 1)
        self.assertTrue(self.step.action_mask.all())

    def test_mask_buildings_and_sites(self):
        self.step.action_mask[ALL_BUILDING_TYPES.index("Ironsmelter")] = False
        self.step.policy_global[self.names.index("building_count[CoalMine]")] = 0.3
        self.step.policy_global[self.names.index("building_site_count[IronMine]")] = 0.3
        self.assertEqual(self.targets(), [])

    def test_only_early_build_actions(self):
        for gf, action in [(5000, 1), (25000, 1), (7000, 40)]:
            self.step.gf, self.step.action = gf, action
            self.assertEqual(self.targets(), [])
