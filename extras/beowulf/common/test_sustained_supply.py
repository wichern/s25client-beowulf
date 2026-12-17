# SPDX-License-Identifier: GPL-2.0-or-later
import unittest
from types import SimpleNamespace

import numpy as np

from .metrics import METRIC_NAMES
from .rollout import sustained_supply_rewards


class SustainedSupplyTest(unittest.TestCase):
    def setUp(self):
        self.frames = np.arange(0, 60_001, 10_000)
        self.own = np.zeros((len(self.frames), len(METRIC_NAMES)))
        self.other = self.own.copy()
        self.record = SimpleNamespace(
            mine_food_frames=[], recruit_frames=[], promotion_frames=[]
        )

    def pay(self):
        return sustained_supply_rewards(
            self.own, self.other, self.frames, self.record, 60_000, 1
        )

    def test_idle_and_initial_stock(self):
        self.own[:] = self.other[:] = 100
        self.record.mine_food_frames = [1000] * 10
        np.testing.assert_array_equal(self.pay(), 0)

    def test_deliveries_need_output_and_are_capped_per_window(self):
        self.record.mine_food_frames = [1000] * 20 + [15000] * 12
        self.own[1:, METRIC_NAMES.index("mined_coal")] = 100
        np.testing.assert_allclose(self.pay()[:, 0], [0.05, 0, 0, 0, 0, 0])
        self.own[2:, METRIC_NAMES.index("mined_iron_ore")] = 6
        self.assertAlmostEqual(self.pay()[:, 0].sum(), 0.1)

    def test_chains_need_events_and_pay_once(self):
        self.own[1:, :12] = 2
        np.testing.assert_array_equal(self.pay()[:, 2:5], 0)
        self.record.recruit_frames = [20000] * 3
        self.record.promotion_frames = [30000] * 5
        rewards = self.pay()
        self.assertAlmostEqual(rewards[1, 2], 0.4 / 6)
        self.assertAlmostEqual(rewards[2, 3], 0.3 / 6)
        np.testing.assert_allclose(rewards[:, 4], [0, 0.32, 0.14, 0, 0, 0])

    def test_late_military_balance_changes_sign(self):
        m = METRIC_NAMES.index("military")
        self.own[:, m] = 20
        self.other[-1, m] = 60
        np.testing.assert_allclose(self.pay()[:, 5] * 6, [0, 0, 0, 0, 0.5, -0.4])

    def test_no_complete_window(self):
        self.frames //= 10
        np.testing.assert_array_equal(self.pay(), 0)
