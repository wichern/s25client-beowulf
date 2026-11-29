#!/usr/bin/env python3
"""Print score / land ratio (train and held-out) of frozen-protocol variants side by side.

    ./analysis/compare_variants.py up_aijh_mirror bjh_beowulf v4_beowulf
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import progress_dashboard as d  # noqa: E402

for name in sys.argv[1:]:
    v = d.load_variant(d.TMP / "eval" / name)
    cols = " | ".join(f"{sp} {v[sp]['score']:.3f} [{v[sp]['ci'][0]:.2f}-{v[sp]['ci'][1]:.2f}] land {v[sp]['land_ratio']:.2f}"
                      for sp in ("train", "holdout"))
    crashed = sum(m["crashed"] for m in v["maps"].values())
    print(f"{name:28s} {v['done']:3d}/{v['expected']} crashed {crashed} | {cols}")
