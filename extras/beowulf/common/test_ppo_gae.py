# Copyright (C) 2005 - 2025 Settlers Freaks (sf-team at siedler25.org)
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""Unit tests for common/ppo.py's GAE. Run from extras/beowulf/:
`.venv/bin/python -m pytest common/test_ppo_gae.py` or `.venv/bin/python -m common.test_ppo_gae`."""
import numpy as np

from common.ppo import compute_gae, discount_for, lambda_factor


def test_single_step_truncated():
    adv, ret = compute_gae([1.0], [2.0], [0.5], bootstrap_value=4.0, lam=0.9)
    # delta = 1 + 0.5*4 - 2 = 1
    assert np.allclose(adv, [1.0]) and np.allclose(ret, [3.0])


def test_scalar_lambda_matches_hand_computation():
    r, v, d, lam = [1.0, 0.0, 2.0], [0.5, 1.0, 1.5], [0.9, 0.8, 0.7], 0.5
    boot = 3.0
    d2 = 2.0 + 0.7 * boot - 1.5
    d1 = 0.0 + 0.8 * 1.5 - 1.0
    d0 = 1.0 + 0.9 * 1.0 - 0.5
    a2 = d2
    a1 = d1 + 0.8 * lam * a2
    a0 = d0 + 0.9 * lam * a1
    adv, ret = compute_gae(r, v, d, boot, lam)
    assert np.allclose(adv, [a0, a1, a2])
    assert np.allclose(ret, np.array([a0, a1, a2]) + np.array(v))


def test_per_step_lambda_sequence_equals_scalar_when_constant():
    r, v, d = [0.3, -0.2, 0.7, 0.1], [0.0, 0.1, 0.2, 0.3], [0.99] * 4
    a1, _ = compute_gae(r, v, d, 0.0, 0.95)
    a2, _ = compute_gae(r, v, d, 0.0, [0.95] * 4)
    assert np.allclose(a1, a2)


def test_gametime_lambda():
    # Zero-GF follow-up decisions (BuildLocation after BuildOrder) are not decayed at all.
    assert lambda_factor(0.9, 100, 100, "gametime") == 1.0
    assert np.isclose(lambda_factor(0.9, 100, 150, "gametime"), 0.9)
    assert np.isclose(lambda_factor(0.9, 100, 200, "gametime"), 0.81)
    assert lambda_factor(0.9, 100, 200, "decision") == 0.9
    # Splitting an interval into many 0-GF decisions doesn't change the effective horizon.
    assert np.isclose(discount_for(0.99, 0, 50) * lambda_factor(0.9, 0, 50, "gametime"), 0.99 * 0.9)


def test_gametime_gae_independent_of_followup_count():
    """A reward 2 intervals later reaches the first step with the same weight, whether or not
    extra zero-GF steps (with zero value/reward) are inserted in between."""
    gamma, lam = 0.99, 0.9
    gfs = [0, 50, 100]
    r, v = [0.0, 0.0, 1.0], [0.0, 0.0, 0.0]
    d = [discount_for(gamma, a, b) for a, b in zip(gfs, gfs[1:] + [150])]
    lams = [lambda_factor(lam, a, b, "gametime") for a, b in zip(gfs, gfs[1:] + [150])]
    a_short, _ = compute_gae(r, v, d, 0.0, lams)

    gfs2 = [0, 50, 50, 50, 100]
    r2, v2 = [0.0, 0.0, 0.0, 0.0, 1.0], [0.0] * 5
    d2 = [discount_for(gamma, a, b) for a, b in zip(gfs2, gfs2[1:] + [150])]
    lams2 = [lambda_factor(lam, a, b, "gametime") for a, b in zip(gfs2, gfs2[1:] + [150])]
    a_long, _ = compute_gae(r2, v2, d2, 0.0, lams2)
    assert np.isclose(a_short[0], a_long[0])
    assert np.isclose(a_short[0], (gamma * lam) ** 2)


if __name__ == "__main__":
    for name, fn in list(globals().items()):
        if name.startswith("test_"):
            fn()
            print(f"{name}: ok")
