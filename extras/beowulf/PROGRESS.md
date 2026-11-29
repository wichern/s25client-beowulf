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
