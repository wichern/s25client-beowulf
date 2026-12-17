# SPDX-License-Identifier: GPL-2.0-or-later
import unittest

import numpy as np

from train_front_cost import END, HORIZON, contrasts


class FrontCostTest(unittest.TestCase):
    def setUp(self):
        self.rows = np.zeros((3, END + 63))
        self.rows[:, 3] = [1, 4, 5]
        self.rows[:, END] = HORIZON

    def test_build_counts_are_not_a_reward(self):
        self.rows[1, END + 55 : END + 57] = 15
        np.testing.assert_array_equal(contrasts(self.rows)[2], 0)

    def test_reserves_and_completions(self):
        self.rows[1, END + 59 : END + 61] = [36, 12]
        self.rows[2, END + 59 : END + 61] = [30, 24]
        self.rows[2, END + 57] = 4
        self.rows[1, END + 58] = 3
        np.testing.assert_allclose(contrasts(self.rows)[2], [4.5, -1])

    def test_terminal_ignores_production_difference(self):
        self.rows[1, END : END + 2] = [1000, 1]
        self.rows[0, END + 1] = -1
        self.rows[2, END + 7] = 99999
        np.testing.assert_array_equal(contrasts(self.rows)[2], [48, 24])

    def test_progress_is_bounded(self):
        self.rows[1, END + 2] = 99999
        np.testing.assert_array_equal(contrasts(self.rows)[2], 12)
