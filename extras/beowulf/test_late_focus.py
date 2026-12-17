# SPDX-License-Identifier: GPL-2.0-or-later
import re
import unittest

from train_late_focus import ROOT, model, transfer


class LateFocus(unittest.TestCase):
    def test_bundled_parameters(self):
        source = (ROOT.parents[1] / "libs/s25main/ai/beowulf/Beowulf.cpp").read_text()
        body = source.split("void Beowulf::applyBundledCampaign()", 1)[1].split(
            "bool Beowulf::setUnifiedConstruction", 1
        )[0]
        self.assertIn("requireGarrison(true)", body)
        actual = re.findall(r"-?[0-9]+", body)
        expected = []
        for path in ("timber_v15.txt", "campaign_v21.txt"):
            expected.extend((ROOT / path).read_text().split()[1:])
        self.assertEqual(actual, expected)

    def test_v30_uses_v28_until_late_focus(self):
        weights = [4, 12, 100, 3, 12, 40, -30, 6]
        fields = model(weights).split()
        self.assertEqual(fields[0], "BWR13")
        self.assertEqual(
            fields[1:-8], (ROOT / "campaign_v28.txt").read_text().split()[1:]
        )
        self.assertEqual(list(map(int, fields[-8:])), weights)

    def test_transfer_keeps_fitted_focus(self):
        weights = (ROOT / "campaign_v30.txt").read_text().split()[-8:]
        self.assertEqual(transfer(weights), (ROOT / "campaign_v30b.txt").read_text())
