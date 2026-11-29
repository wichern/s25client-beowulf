# Beowulf progress log

One entry per finished step: what was done, the result, and the decision it led to. The plan and
step states are in [`progress.json`](progress.json). The dashboard (`analysis/progress_dashboard.py`
→ `.tmp/progress/index.html`) shows both together with the benchmark numbers.

**Resuming after a shutdown:** `./jobs/jobs.py status`, then `./jobs/jobs.py resume`. Before
shutting down, if possible: `./jobs/jobs.py stop`. Every job continues where it left off.

## 2026-11-29

- **0.1** The run3 changes (ExpansionGuard, SupplyGuard, PPO reward reweighting) were committed as
  `69ab4e5`. They had been coded but never run.
- **0.2** Added `jobs/jobs.py`. It runs jobs detached at low priority (nice 19, idle I/O) with
  heartbeats, graceful `stop` (SIGINT, then SIGTERM after 10 min) and `resume`. A dead supervisor
  shows up as `interrupted`. Self-tested: graceful stop, hard kill and resume.
- **0.3** Made every long-running tool resumable:
  - `benchmark.py --skip-existing`: needs `--seed-start`; a game counts only once its result JSON
    is complete.
  - `generate_replays.py`: `.done/` markers, because a partial replay used to count as finished.
  - `generate_dataset.py --skip-existing`: `.extracted/` markers.
  - IL/AWR trainers: a per-epoch `<out>.ckpt.pt` and `--resume`.
  - `train_ppo.py`: checkpoints after every iteration, atomically (before: only every
    `--export-every`). A graceful SIGINT finishes the iteration, and rollout workers ignore SIGINT.
    Added `--resume auto`.
  - Interrupted runs exit with 130, so they're never recorded as done.
  - Added the frozen protocol `analysis/eval_protocol.sh`: 6 train + 2 held-out maps, domination,
    24 games per map, 100k GF, seeds from 5000.
- **0.4** Added the progress dashboard, `analysis/progress_dashboard.py` → `.tmp/progress/index.html`.
  `jobs.py` re-renders it after each job, and the page reloads itself every 60 s.
- **0.5** Built `build_Release` with `full_training/setup.sh` (as a job). CUDA works in WSL: torch
  2.13 + cu130, RTX 3080. s25py loads. In a Debug `build/` with tests, all 41 Beowulf/AI test cases
  of `Test_integration` pass. That build needs the `build/share/s25rttr/RTTR -> data/RTTR` link,
  like `setup.sh` creates for Release.
  - A 100k-GF game takes about 17 s wall-clock, so the full protocol (192 games) takes minutes, not
    hours.
  - Smoke run (4 games, Bergruft): score 0/4, land ratio 0.48. With SupplyGuard the supply chain
    (farm/well/mill/brewery) is already near AIJH's. The gap is in the military tiers: guardhouses,
    watchtowers, fortresses and storehouses at less than 1/5 of AIJH's, and 28 barracks vs. 20.
- **0.7–0.9 Baselines** on the frozen protocol, 192 games each, 0 crashes, about 4 min per variant:

  | variant | train score [95 % CI] | held-out score | land train / held-out |
  | --- | --- | --- | --- |
  | AIJH mirror (sanity) | 0.49 [0.41–0.57] | 0.52 [0.38–0.66] | 0.97 / 1.01 |
  | awr_v3, guards on (installed default) | 0.04 [0.02–0.09] | 0.19 [0.10–0.32] | 0.47 / 0.43 |
  | awr_v3, guards off | 0.10 [0.06–0.16] | 0.29 [0.18–0.43] | 0.51 / 0.52 |

  - Fixed a scoring bug: in mirror matches, `benchmark.py` counted seat 0 as "A" in every game,
    which measured the maps' seat advantage (Bergruft 0.08, EISBERGE 1.00). "A" is now the seat
    the alternation gave it. The dashboard also uses total land A / total land B, because the mean
    of per-game ratios blew up to 179 on Suempfe when one side was nearly wiped out.
  - **The run3 guards hurt.** SupplyGuard and ExpansionGuard were coded but never benchmarked.
    Turned off, Beowulf scores better on every split, and on land, although the confidence
    intervals overlap. SupplyGuard makes Beowulf build the supply chain (farms 4.0 vs. 0.9 without
    it) but costs land.
  - With or without guards, the military buildings are skewed: about 19 barracks vs. AIJH's 9, but
    1–2 guardhouses vs. 7, 1–2 watchtowers vs. 4, 0.4–1 fortresses vs. 5, and 0.2–1 storehouses
    vs. 3.5. Beowulf expands with the smallest military building and doesn't build storehouses.
    That's the argmax-on-frequent-labels problem from phase 2, now for military types rather than
    breweries.
  - Decision: `awr_v3_noguards` is the reference to beat. Phase 1 (which component is weak) comes
    next, as planned.
- **0.10** The training outputs (`.npz`/`.json`) of the installed models were lost with `.tmp/`.
  `analysis/import_bin.py` recovers them from the engine `.bin` with a byte-identical round trip,
  so `awr_v3` can be fine-tuned again (`.tmp/models/awr_v3/`).
