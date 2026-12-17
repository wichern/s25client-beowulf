# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

from train_campaign_finish import STALLS, V21_TIMEOUTS, finish_reward


class CampaignFinish(unittest.TestCase):
    def test_outcome_order(self):
        scores = [finish_reward(x) for x in (-6, -5, -2, 2, 5, 6)]
        self.assertEqual(scores, sorted(set(scores)))
        self.assertLess(finish_reward(2), 0)
        self.assertGreater(finish_reward(5), 0)

    def test_disjoint_starts(self):
        starts = {
            (m, i, s)
            for m, pairs in STALLS.items()
            for i, seeds in enumerate(pairs)
            for s in seeds
        }
        self.assertEqual(len(starts), 18)
        self.assertTrue(all(200000 + s < 210100 for _, _, s in starts))

    def test_breakthrough_starts(self):
        self.assertEqual(len(set(V21_TIMEOUTS)), 24)
        self.assertEqual([len(V21_TIMEOUTS[g::3]) for g in range(3)], [8, 8, 8])
        self.assertTrue(
            all(
                seed < 220100 and horizon == 180000
                for _, seed, _, horizon in V21_TIMEOUTS
            )
        )
