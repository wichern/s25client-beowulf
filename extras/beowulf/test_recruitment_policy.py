# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from train_recruitment import reward


class RecruitmentPolicy(unittest.TestCase):
    def setUp(self):
        self.row = {
            "boards": 250,
            "recruits": 8,
            "weapons": 10,
            "iron": 20,
            "dry_samples": 2,
            "starving": 3,
            "land": 2000,
            "coins": 12,
            "beer": 6,
        }

    def test_rewards_actual_recruits(self):
        self.assertGreater(
            reward(self.row | {"recruits": 9}), reward(self.row | {"weapons": 20})
        )
        self.assertEqual(reward(self.row), reward(self.row | {"beer": 20}))
        self.assertGreater(reward(self.row), reward(self.row | {"dry_samples": 3}))

    def test_early_result(self):
        self.assertGreater(reward({"outcome": 1}), reward(self.row))
        self.assertLess(reward({"outcome": -1}), reward(self.row))
        with self.assertRaises(ValueError):
            reward({"outcome": 0})
