# Beowulf progress log

One entry per finished step: what was done, the result, and the decision it led to. The plan and
step states are in [`progress.json`](progress.json). The dashboard (`analysis/progress_dashboard.py`
→ `.tmp/progress/index.html`) shows both together with the benchmark numbers.

Condensed overview of attempts, findings and the ranked backlog: [`FINDINGS.md`](FINDINGS.md).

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

## 2026-11-29 · Phase 1: which component is weak?

Three hybrids, each AIJH with Beowulf's ML parts swapped in (`beowulf-battle --ai ...`). This keeps
the comparison clean: each hybrid differs from plain AIJH only in the swapped parts.
- `aijh+blmodel`: AIJH decides what and when. Each spot it found is replaced by the BuildLocation
  model's best candidate, or nothing is built if the model has none.
- `aijh+bomodel`: the BuildOrder model's decisions become build tokens. AIJH only wants what it
  holds a token for (including the military type), and places it with its own search.
- `aijh+bomodel+blmodel`: both models inside AIJH, so only the non-ML parts differ from Beowulf
  (roads, site connection, economy, attacks).

| variant (192 games each) | train score | held-out score | land train / held-out |
| --- | --- | --- | --- |
| AIJH (mirror) | 0.49 | 0.52 | 0.97 / 1.01 |
| B: what = model, where = AIJH | 0.41 | 0.51 | 0.89 / 1.16 |
| A: what = AIJH, where = model (after 1.4) | 0.32 | 0.46 | 0.76 / 0.80 |
| C: both models, AIJH infrastructure (after 1.4) | 0.27 | 0.35 | 0.71 / 0.67 |
| Beowulf, guards off (after 1.4) | 0.10 | 0.27 | 0.53 / 0.52 |

- **The BuildOrder model ("what") is nearly good enough.** On AIJH's infrastructure it is within
  noise of AIJH, and even ahead on held-out land. It still overbuilds barracks (12 vs. 7) and
  underbuilds guardhouses (2.8 vs. 6.7).
- **The BuildLocation model ("where") is the weaker ML part.** It costs about 0.2 of the land ratio.
- **Beowulf's own non-ML infrastructure costs about as much again** (C 0.71 → Beowulf 0.53). That
  covers RoadBuilder, site connection (20–30 % unconnectable sites in run2), EconomyManager and
  attacks. Neither model is the main reason Beowulf loses.
- **1.4:** Military candidates near another military building were only filtered *after* the
  1024-location cap. For barracks and guardhouses the cap filled with exactly those points, leaving
  no candidate: 145–507 vetoed placements per game. They are now skipped before the cap
  (`BuildLocations::CalculateForPlayer(minBq, forMilitary)`, regression test
  `CalculateForPlayerForMilitarySkipsPointsNearMilitaryBeforeCap`). Correct now, but the scores
  didn't move beyond noise. The vetoed spots mostly would have failed anyway.
- Tests: `AI/PositionOverride_ReplacesOrVetoesAIJHSpot` and `AI/BuildOrderOverride_DecidesWhatAIJHBuilds`
  cover the AIJH hooks. All 44 Beowulf/AI test cases pass.
- **Engine crash found:** `GameObject` destroyed while still in the event manager's kill list.
  Reproduce with `beowulf-battle --map "<RTTR_RTTR>/MAPS/OTHER/Suempfe.swd" --objective domination
  --maxGF 100000 --random_init 5005 --random_ai_init 5005 --ai aijh --ai aijh+bomodel`: Release
  segfaults at about 71k GF, Debug asserts in `GameObject.cpp#44`. Only that hybrid triggers it,
  in 1 of 192 games. Valid game commands must never crash the game, so it's on the robustness
  list (4.5).
- **Open decision (1.5):** build Beowulf on AIJH's infrastructure (roads, site connection, economy,
  attacks) and keep only the decisions learned, or debug Beowulf's own infrastructure.

## 2026-11-29 · Rebased onto upstream/master

- The history was squashed into 3 commits and rebased onto upstream `f370ea5` (2026-11-22, 214
  commits newer). Branch: `beowulf-rl-rebased`. The old history is tag `beowulf-rl-history`.
  - Dropped: the 30 MB s25rttr tarball (the s25py Makefile downloads it), a scratch prompt file,
    and the build-generated license texts that had been committed into `data/RTTR/texte/*/readme.txt`.
  - `extras/ai-battle` is upstream's version again (our old extensions now live in `beowulf-battle`).
- Adapted to upstream's lowerCamelCase rename, and Beowulf's own methods follow the convention now.
  This was done with a rename script plus GCC's "did you mean" suggestions. Real API changes found:
  `MapPoint::invalid()`, and `nofFarmhand::getWorkRadius(ggs, job)`, which now depends on the game
  settings.
- Reverted our `nofCarrier` change (`RANDOM_RAND` instead of `rand()` for the next idle animation).
  `next_animation` is only used for drawing, so the change was unnecessary. It also shifted the
  synchronized RNG sequence, which broke upstream's `Production/CoalMineS4LikeSuccessfulCycleIgnoresNoOutputFallback`.
- The full test suite passes: 20/20 ctest targets, including all Beowulf/AI tests. s25py loads.
- Re-measured on the new base (prefix `up_`, 192 games each, 0 crashes):

  | variant | train score | held-out score | land train / held-out |
  | --- | --- | --- | --- |
  | AIJH mirror | 0.53 | 0.48 | 1.00 / 0.93 |
  | awr_v3, guards on | 0.06 | 0.23 | 0.46 / 0.43 |
  | awr_v3, guards off | 0.14 | 0.31 | 0.55 / 0.56 |
  | B: what = model | 0.38 | 0.54 | 0.85 / 1.17 |
  | A: where = model | 0.29 | 0.42 | 0.76 / 0.86 |
  | C: both models in AIJH | 0.27 | 0.40 | 0.70 / 0.79 |

  Same picture as before the rebase. The Suempfe crash of the `aijh+bomodel` hybrid didn't recur:
  the random sequence differs now, so the bug is still open but no longer reproducible with that
  seed.

## 2026-11-29 · Scope decisions

- Beowulf must be its own computer player, selectable in the lobby next to AIJH. AIJH's behaviour
  must not change. Any shared code needs defaults that keep AIJH bit-identical, and the lobby
  doesn't offer Beowulf yet.
- Long-term, more decisions should be learned: attacks, coin distribution and economy settings
  (phase 5). Ant colony optimization for roads is to be explored much later. The decision points
  should therefore be built as pluggable interfaces (rules or model) from the start.

## 2026-11-29 · Beowulf built on AIJH

- **Design.** AIJH (`AIJH::AIPlayerJH`, no longer `final`) has virtual decision points:
  - `isBuildingWanted`, `chooseMilitaryBuildingType` and `chooseBuildingPosition`: by default
    AIJH's own rules.
  - `onRunGF` and `onConstructionOrdered`: empty by default.

  `beowulf::Beowulf` is a subclass that answers what and where with its models (build tokens via
  `ModelBuildOrder`, placement via `ModelPlacement`). Everything else is AIJH's code.
- **Removed:** the experiment hooks (`std::function`), the `aijh+…` battle names and
  `--beowulf-economy`. Beowulf's own road, site-connection, attack and economy code is no longer
  used by Beowulf.
  - `EconomyManager`, `DeconstructionPlanner` and `RoadBuilder` stay for now: `PpoPlayer` uses
    them, and `BuildLocations` uses `RoadBuilder`. Porting `PpoPlayer` is step 3.0.
  - Ablations are now `--beowulf-buildorder aijh` and `--beowulf-buildlocation aijh`.
  - The guards are off by default.
- **AIJH is unchanged.** `analysis/check_aijh_identity.py` played 12 AIJH-vs-AIJH games (4 maps ×
  3 seeds, 100k GF) with an upstream build and this one. The AI commands and the final game state
  are identical. The only differences are the build revision, the save timestamp and the map's path
  inside the replay.
- **Selectable in the game.** The lobby slot now cycles AIJH Easy → Medium → Hard → Beowulf →
  Dummy → Locked, and the player is named "Beowulf N (AI)" (test `ParseAIOptionsTests/AINames`).
  Open:
  - Not clicked through in the GUI here (no game data on this machine).
  - Lua's `SetAI(level)` can't select Beowulf yet: that would extend the scripting API.
  - Older clients can't decode the new AI type in network messages, so this needs an
    upstream decision.
- Lower-camel-case cleanup of the remaining methods. `GameObserver::observeBuildOrder` and
  `observeBuildLocations` no longer share the name of the `BuildLocations` class.
- Tests: all 20 ctest targets pass. The `BeowulfAgent` suite was rewritten for the new
  architecture, and the AIJH decision points are tested with a test subclass.
- Benchmarks (192 games each). They reproduce the phase-1 hybrids game for game, as expected:

  | variant | train score | held-out score | land train / held-out |
  | --- | --- | --- | --- |
  | Beowulf (both models) | 0.27 | 0.40 | 0.70 / 0.79 |
  | Beowulf, what = AIJH | 0.29 | 0.42 | 0.76 / 0.86 |
  | Beowulf, where = AIJH | 0.38 | 0.54 | 0.85 / 1.17 |
  | old Beowulf (own infrastructure, guards off) | 0.14 | 0.31 | 0.55 / 0.56 |

  Next ML work: the BuildLocation model (largest remaining loss), then the military-type bias of
  the BuildOrder model.

## 2026-11-29 · Where-to-build model improved

- **Diagnosis.** New option `--beowulf-buildlocation-scope military|economy`, with AIJH deciding
  what to build:
  - the model places only military buildings: land 0.92 / 0.90, nearly AIJH's level;
  - the model places only economy buildings: land 0.78 / 0.84.

  So the loss was almost all in economy placement.
- **Feature bugs found and fixed** (`GameObserver`):
  - Quarries counted *underground* granite (what granite mines use) instead of the stone piles on
    the surface.
  - Fisheries only searched walkable land, but the fish are in the water.
  - Granite mines had no resource feature at all.
  - Foresters had no signal for free planting space.
  - New candidate feature: `military_land_gain`, the share of a military building's radius we
    don't own yet. Candidate features: 14 → 15.
- **Dataset v4:** 576 AIJH-vs-AIJH replays (6 training maps × 50k/200k GF × 48), 253k placement
  samples. The replays take about 1 s each, the extraction 1–2 s.
  - 51 % of AIJH's build orders are dropped: they are *failed* military attempts right next to
    another military building, which the game rejects.
  - Before the candidate fix (1.4) these invalid spots were training labels.
  - The BuildOrder dataset still counts them as decisions, which probably causes the barracks bias
    (step 2.0).
- **Model `bl_v4`** (2 × 128, 30 epochs, GPU, about 15 min): validation top-1 0.30, top-3 0.50.
  A larger model (2 × 256, 60 epochs) reached 0.315 but didn't play better, so the smaller one is
  installed as `libs/s25main/ai/beowulf/buildlocation_model.bin`.
- **Robustness:** a location model whose input dimensions don't match the observation now falls
  back to AIJH's spot instead of placing nothing.

| variant (192 games) | train score | held-out score | land train / held-out |
| --- | --- | --- | --- |
| AIJH (reference) | 0.53 | 0.48 | 1.00 / 0.93 |
| what = AIJH, where = old model | 0.29 | 0.42 | 0.76 / 0.86 |
| **what = AIJH, where = bl_v4** | **0.44** | **0.54** | **0.84 / 1.00** |
| Beowulf with the old location model | 0.27 | 0.40 | 0.70 / 0.79 |
| **Beowulf with bl_v4 (installed)** | **0.32** | **0.40** | **0.76 / 0.76** |
| Beowulf, where = AIJH (for comparison) | 0.38 | 0.54 | 0.85 / 1.17 |

With AIJH deciding what to build, the location model is now close to AIJH's own placement. In the
full Beowulf the gain is smaller. AIJH's placement still does better there, because the
BuildOrder model's choices (e.g. many barracks) and the location model interact. The BuildOrder
model is the next step (2.0).

## 2026-11-30 · BuildOrder labels: only accepted build orders

- **Extraction:** a `SetBuildingSite` command becomes a sample only once the game accepted it
  (`BuildingSiteAdded`). The observation is still taken before the command executes.
  - An interval whose orders all failed produces no "build nothing" sample either.
  - About 40 % of AIJH's build orders are rejected military attempts. They had made up half of all
    "build" labels:

    | building | old labels | new labels |
    | --- | --- | --- |
    | barracks | 17.8 % | 4.7 % |
    | watchtower | 15.7 % | 3.4 % |
    | guardhouse | 14.8 % | 4.7 % |
    | fortress | 10.3 % | 4.2 % |

  - Rare buildings now get twice their old share (brewery 0.24 → 0.47 %, well 1.4 → 2.8 %).
- **`bo_v5`** (imitation only, 2 × 256, best epoch 15). Beowulf's building mix now matches AIJH
  (barracks 6.4 vs. 6.6, farms 5.6 vs. 6.6, wells 5.3 vs. 5.8), but it doesn't win more land:

  | variant | train score | held-out | land train / held-out |
  | --- | --- | --- | --- |
  | old BO (AWR), AIJH places | 0.38 | 0.54 | 0.85 / 1.17 |
  | bo_v5, AIJH places | 0.26 | 0.48 | 0.66 / 0.89 |
  | Beowulf, old BO + bl_v4 | 0.32 | 0.40 | 0.76 / 0.76 |
  | Beowulf, bo_v5 + bl_v4 | 0.32 | 0.38 | 0.72 / 0.75 |

  The old model's surplus of military orders happened to expand faster.
- **Token refund:** a build site the game rejects now gives its token back. Logically correct, but
  no measurable effect: `v5r_*` and `v4r_*` are within noise of the variants without it.
- **Not installed.** The installed BuildOrder model stays the old AWR model. Next: why so many
  build tokens go unused (backlog #1), and an AWR fine-tune of bo_v5.
- **Noteworthy game:** Beowulf's first decisive win against AIJH (`v4_beowulf`, STEFFEN5, game 14,
  GF 81000) is in `.tmp/noteworthy/20261129-first-win-vs-aijh` (`tools/view_replay.sh`).

## 2026-11-30 · Unused build tokens → expired-token cooldown; new default models

- **Diagnosis.** Six games, per building type: build tokens granted vs. spots AIJH's search found
  vs. built. The location model always had a spot once AIJH found one (0 cases without a
  candidate for economy buildings). The loss is earlier: AIJH finds no feasible spot for most
  requests.

  | type | tokens granted | AIJH found a spot | built |
  | --- | --- | --- | --- |
  | quarry | 256 | 120 | 117 |
  | coal mine | 186 | 60 | 60 |
  | farm | 96 | 34 | 34 |
  | iron smelter | 61 | 17 | 17 |
  | armory | 44 | 13 | 13 |

  The model keeps asking for things it can't build right now (e.g. coal mines without coal in
  reach): nothing changes in its input, so it asks again. Those tokens waste the decision's burst.
- **Fix (rule as a mask).** When a token expires unused, its type is masked for 1000 GF
  (`--beowulf-token-cooldown`, 0 = off), so the decision goes to a buildable type.

  | variant | train score | held-out | land train / held-out |
  | --- | --- | --- | --- |
  | bo_v5 + bl_v4 | 0.33 | 0.42 | 0.72 / 0.72 |
  | **bo_v5 + bl_v4 + cooldown (new default)** | **0.32** | **0.44** | **0.80 / 0.80** |
  | old BO + bl_v4 (previous default) | 0.32 | 0.42 | 0.77 / 0.73 |
  | old BO + bl_v4 + cooldown | 0.23 | 0.17 | 0.71 / 0.59 |

  The old model only expanded through its surplus of (often impossible) military requests, which
  the cooldown removes. The new model asks in AIJH's proportions and profits.
- **Installed** `bo_v5` as `libs/s25main/ai/beowulf/buildorder_model.bin`. The cooldown is on by
  default. Beowulf's best land ratio so far is 0.80 on both splits; the score is the same within
  noise.
- **Noteworthy:** a decisive win on the held-out map Suempfe at GF 59400 (game 18), replay in
  `.tmp/noteworthy/20261130-heldout-win-suempfe`.
- Earlier noteworthy replays were made with the previous binary. Since the refund and the cooldown
  change Beowulf's behaviour, `make_replay.py` can no longer recreate those games exactly. The
  saved replay files stay valid.

## 2026-11-30 · Cooldown length, type embedding, AWR, noise check

| variant | train score | held-out | land train / held-out |
| --- | --- | --- | --- |
| default (bo_v5 + bl_v4, cooldown 1000) | 0.32 | 0.44 | 0.80 / 0.80 |
| cooldown 500 | 0.35 | 0.38 | 0.79 / 0.75 |
| cooldown 2000 | 0.35 | 0.31 | 0.80 / 0.62 |
| location model with type embedding | 0.34 | 0.42 | 0.79 / 0.79 |
| AWR (1 epoch on AIJH data) | 0.38 | 0.40 | 0.84 / 0.96 |
| **default, seeds 9000** | 0.35 | 0.42 | 0.80 / 0.86 |
| **AWR, seeds 9000** | 0.33 | 0.35 | 0.78 / 0.85 |

- **Cooldown:** 1000 GF stays the default.
- **Type embedding:** gives the location model the building type as input. No gain, not installed.
- **AWR on pure AIJH data barely moves the model:** the weighted validation loss stayed flat over 15
  epochs. Its apparent gain vanished on new seeds, so it was noise. AWR needs Beowulf's own
  exploration games as data.
- **Fixed:** AWR runs were selected by the *plain* validation loss, which always picked epoch 1.
  They are now selected by the AWR-weighted metric.
- **Noise:** the same model differs by up to 0.1 held-out land between seed sets (training land
  about ±0.04). From now on, installable changes are measured on two seed sets (384 games). The
  default over both sets: land 0.80 (train) and about 0.83 (held-out).
- **Per-map weakness:**
  - Bergruft: Beowulf is ahead at 20k GF, even at 50k, and far behind at 100k. Its late military
    expansion stalls: guardhouses 1.8 vs. 8.8, watchtowers 5.1 vs. 8.2, and more than twice the
    catapults.
  - Yy: behind from the start.

## 2026-11-30 · Feasibility check before granting build tokens

- AIJH's position search is split into `findPositionByRules`, AIJH's rules only, and the
  `chooseBuildingPosition` decision point. AIJH stays bit-identical; `check_aijh_identity.py`
  passed again.
- `--beowulf-feasibility-check on`: before granting a token, Beowulf asks AIJH's rules whether the
  type can be placed around any anchor its jobs would use. An infeasible type passes its slot to
  the next-ranked one without using up a build draw. Economy tokens are now mostly spent (Bergruft:
  quarry 27 of 33).
- **Result on two seed sets: mixed.** The training-map score is +0.05 (0.38 vs. 0.33 averaged), but
  held-out land drops (0.76 vs. 0.83 averaged) and training land is unchanged. **Off by default.**
- **New finding:** military tokens still often expire although AIJH found a spot. Probably the
  model's spot is far from the job's anchor, so AIJH's road connection fails. This is linked to the
  late-expansion stall (backlog).

## 2026-11-30 · AWR with Beowulf's own games

- Exploration games on the 6 training maps only, 288 in total:
  - Beowulf vs. AIJH at temperature 0.5;
  - Beowulf vs. Beowulf at temperature 1.0.

  Together with the 576 AIJH games they make the AWR data (864 replays). Fine-tuned bo_v5 for
  15 epochs, land-weighted Φ, model selected by the weighted loss (epoch 8).
- Consistent on both seed sets: worse on the training maps (land 0.74 / 0.74 vs. 0.80 / 0.80, score
  0.27 / 0.28 vs. 0.32 / 0.35), slightly better held-out (0.87 / 0.89 vs. 0.80 / 0.86). Overall about
  0.775 vs. 0.81 land, so **not installed**.
- The offline methods (IL, AWR) plateau at about 0.8 land. Next: the expiring military tokens
  (late-expansion stall), then porting PPO.
- The progress page is now served live (`jobs.py serve` → http://localhost:8765, refreshed every
  minute while jobs run, "Running now" panel with progress and ETA).

## 2026-11-30 · Military placement fallback

- Diagnosis over 8 games: for military buildings, the location model often has **no candidate**
  where AIJH found a valid spot (barracks 44 of 157, guardhouse 30 of 100, watchtower 17 of 66). In
  those cases nothing is built.
- `--beowulf-nocandidate-fallback on` uses AIJH's spot in those cases. On two seed sets: land
  0.76 / 0.81 and 0.79 / 0.79 vs. 0.80 / 0.80 and 0.80 / 0.86, and more outright losses (16 / 17 vs.
  8 / 10). **Off by default.**
- So far, none of the rule tweaks around the models (refund, feasibility check, no-candidate fallback,
  type embedding, AWR) moved Beowulf beyond about 0.8 land. Only the two data/feature fixes did.
  Learning from outcomes (PPO, self-play) is the next lever.

## 2026-11-30 · PPO ported onto the AIJH-based Beowulf

- **Design: C++ plays, Python learns.** The old `PpoPlayer` bridge paused at every decision. That
  doesn't work anymore, because the placement decision happens inside AIJH's job execution.
  - Beowulf has a **training mode**, `Beowulf::setTrainingMode(sampling, listener)`:
    - `ModelBuildOrder` samples up to 5 classes per decision from softmax(scores) over the allowed
      types plus "nothing", stopping at "nothing";
    - `ModelPlacement` samples the spot from softmax(scores) over the non-pending candidates;
    - every decision is reported as a `beowulf::DecisionRecord`.
  - `s25py.GameEnvironment.run_episode(settings, bo.bin, bl.bin, sampling)` plays a whole game with
    such a Beowulf at AIJH level Hard, and records each decision with the economy metrics at that GF.
  - The worker (`common/ppo.py:_collect_beowulf_episode_task`) exports the current policies as
    `.bin` and runs the episode. Afterwards it recomputes log-probs and values with the same
    networks and computes the shaped rewards.
  - The learner (GAE, PPO update, KL anchor) is unchanged. The old bridge remains available as
    `--actor ppoplayer`.
- **Consistency:** in the warm-up iterations the approximate KL between the C++ sampling policy and
  the PyTorch recomputation is 0.00000.
- **Speed:** a 100k-GF episode takes about 20 s, so one iteration with 32 games on 16 workers takes
  about 30 s.
- **Running:** a single-map run on Bergruft, 100 iterations × 32 games, from bo_v5 + bl_v4.
  Settings: land-weighted Φ, lr 1e-4, KL coefficient 0.005, λ 0.995 (game time), evaluation every
  10 iterations.
- Also new:
  - `eval_protocol.sh --long`: 8 games per map at 400k GF.
  - The progress page is served by `analysis/serve_dashboard.py`: regenerated on request, reloads
    every 15 s, also reachable on the LAN (see jobs.py serve).

### 2026-11-30: PPO run v1 got worse (no bug in the update)
- **Bergruft v1** (100 iterations × 32 games):
  - Runtime land ratio fell 0.73 → 0.42 (evaluation every 10 iterations).
  - The training return fell too: 20-iteration means went −1.0 → −4.9, and country went 2394 → 1603.
  - The trend is −0.047 per iteration, against an iteration-to-iteration std of 1.8.
- **Synthetic check of `ppo_update`:** a reward on one BuildOrder action raises its probability
  from 2 % to 100 % within 3 updates, so the signs and the loss are correct.
- **Diagnosis:** the signal per decision is too weak (about 2200 BuildOrder decisions per game,
  90 % NoOp, only 32 games per iteration). With KL 0.005 the policy drifts randomly away from the
  imitation optimum.
- **Next:** two runs of 60 iterations with KL 0.1, λ 0.95 and lr 3e-5:
  - v3 with `--freeze-buildorder` (train only where to build);
  - v2 training both models.
- Dashboard: the score and land tiles show "training / held-out" side by side; the jobs table and
  jobs tile are gone.
- **v3 result, BuildLocation only** (60 iterations, KL 0.1, λ 0.95, lr 3e-5):
  - Runtime land ratio by evaluation (every 10 iterations): 0.73 (init), 0.67, 0.62, 0.75, 0.68,
    0.67, 0.70.
  - The run is stable (kl_ref ≤ 0.008), but there's no improvement; the mean after init is 0.68.
  - Fixed: a frozen BuildOrder plus a minibatch without BuildLocation steps made `backward()` fail.
- **v2 result, both models** (60 iterations, KL 0.1, λ 0.95, lr 3e-5):
  - Runtime land ratio on Bergruft by evaluation: 0.73 (init), 0.77, **0.88**, **0.88**, 0.84,
    0.79, 0.74.
  - This is the first PPO run that beats its own init.
  - Beowulf builds more: about 290 building sites in the evaluation games, against 209 at init.
  - After iteration 30 it overshoots: kl_ref rises to 0.37, military drops (253 → 156), and the
    final result is back at 0.74.
  - Next: frozen protocol (both seed sets) for iteration 20 and iteration 30, as job `eval-ppo2`.

### 2026-11-30: PPO checkpoint installed (ppo2_i30)
Frozen protocol on both seed sets (5000 and 9000), 384 games per model:

| Model | Train score | Train land | Held-out score | Held-out land |
|---|---|---|---|---|
| v5c (previously installed) | 0.33 | 0.80 | 0.43 | 0.83 |
| PPO v2, iteration 20 | **0.44** | **0.92** | 0.39 | 0.78 |
| PPO v2, iteration 30 | 0.41 | 0.86 | **0.46** | **0.93** |

- **Iteration 30** is better on both splits and is now installed (BuildOrder + BuildLocation `.bin`).
- **Gains:** Bergruft (the PPO training map; land 0.72 → 0.86), STEFFEN5 (0.77 → 1.09) and Eigen2
  (0.77 → 1.02).
- **Losses:** Vulkan2 (score 0.44 → 0.27) and Suempfe (land 0.90 → 0.83).
- **Next:** PPO on all 6 training maps, starting from ppo2_i30, with the same settings.

### 2026-12-02: Multi-map PPO (6 training maps, from ppo2_i30)
- 60 iterations × 36 games; the run was interrupted once by a shutdown and resumed from its
  checkpoint.
- Runtime land ratio across all 6 maps (48 games per evaluation): 0.82 (init), 0.87, 0.82, 0.84,
  0.85, 0.88, 0.90. It rises slowly; there's no overshoot as in v2.
- Next: frozen protocol for iteration 60, on both seed sets (job `eval-ppomm`).
- **Result** (frozen protocol, both seed sets, 384 games per model):

  | Model | Train score | Train land | Held-out score | Held-out land |
  |---|---|---|---|---|
  | ppo2_i30 (previously installed) | 0.41 | 0.86 | 0.46 | 0.93 |
  | ppomm_i60 | **0.48** | **0.95** | **0.50** | **0.98** |

  - No seed set is worse: train 0.42/0.53, held-out 0.52/0.48.
  - **Installed.** Beowulf is now roughly on par with AIJH at 100k GF; the held-out CI is
    0.40–0.60.
  - Strongest maps: STEFFEN5 (land 1.55), Suempfe (1.06), DUELL (0.99). Weakest: Bergruft (0.79)
    and Yy (0.81).
  - Military is still at about 0.8 of AIJH's.
- **Next:** a second multi-map PPO round from ppomm_i60, since the curve was still rising.

### 2026-12-02: Multi-map PPO round 2 (from ppomm_i60): plateau
- Land ratio across the 6 maps, by evaluation: 0.90 (init), 0.84, 0.81, 0.89, 0.85, 0.92, 0.88.
  That's within the noise, so nothing was installed and no protocol test was run.
- With the same reward and the same opponent, PPO has stopped improving. The next levers are the
  military weakness (about 0.7 of AIJH) and different opponents (self-play league).

### 2026-12-02: Military gap analysis, long games, and PPO at 250k GF
- **Military placement is not the cause.** About 80 % of AIJH's military "spots" aren't buildable:
  another military building is too close, and AIJH's own job fails there too. 360 of the 367
  valid AIJH spots are in Beowulf's candidate list, so the old "no_candidate" statistic was
  misleading.
- **The cause is that PPO learned a shortcut that only pays off at 100k GF.** Mean counts at game
  end, over 384 games:

  | Model | Guardhouses | Fortresses | Mills | Bread | Generals |
  |---|---|---|---|---|---|
  | v5c | 3.3 | 4.1 | 4.6 | 32 | 19.7 |
  | ppo2_i30 | 16.0 | 1.7 | 3.3 | 27 | 15.8 |
  | ppomm_i60 | 17.1 | 1.6 | 0.7 | 5 | 15.4 |
  | AIJH | ~7 | ~5.4 | ~4.2 | ~56 | ~21 |

  - Iron ore piles up: 30 against 15 for AIJH.
- **Long games** (400k GF, 64 games), v5c → ppomm_i60:
  - score 0.30 → 0.34; land 0.52 → 0.48; military 0.67 → 0.46;
  - outright wins for Beowulf 2 → 9, for AIJH 21 → 24.
  - So it is more decisive in both directions, but no better overall.
- **Next:** PPO on 6 maps at 250k GF from ppo2_i30. Metric weights are country 2 and military 2
  (country was 3, military 1), 24 games per iteration.

### 2026-12-02: AI computing time per game frame
`beowulf-battle` now prints `TIMING` lines: the time per AI player and for the game logic per GF
(mean, max, and the number of frames over 1, 5 and 20 ms). Results on DUELL, 100k GF:

| Match | Mean per GF | Max per GF | GFs > 20 ms |
|---|---|---|---|
| AIJH vs AIJH | 0.008–0.018 ms | 5–18 ms | 0 |
| Beowulf vs AIJH (Beowulf) | 0.023 ms | 20 ms | 0 |
| Beowulf vs Beowulf | 0.05–0.07 ms | 56–80 ms | 49–94 |

- On average this is negligible: < 0.1 % of a 50 ms GF.
- The spikes come from `ModelPlacement::select`, about 11 ms per placement. Breakdown:
  - candidate search with a road check for each candidate: 59 %;
  - candidate features: 31 %;
  - network: 10 %.
- The BuildOrder network takes about 1 s per game in total.
- **Speed-up, without changing any decision** (8 games, one per protocol map, bit-for-bit
  identical to the originals). Three changes:
  - `BuildLocations::calculateForPlayer`: the road-segment and usable-point checks are cached
    per call. The search areas of about 18 centers per call overlap heavily.
  - `GameObserver`: per-node visibility and building facts and walkability are cached per
    observation.
  - The quarry feature (`availableStones`, which alone took 1.9 s of 2.4 s of feature time per
    game) uses stamps instead of a `std::set`.
- **Results** (old and new version running at the same time under the same load):

  | Map | AI time per game | Worst frame | Frames > 20 ms |
  |---|---|---|---|
  | DUELL | 18.0 → 12.3 s | 88 → 53 ms | 219 → 119 |
  | Bergruft | 9.9 → 7.8 s | 75 → 40 ms | 66 → 28 |

### 2026-12-02: input audit → feature set V6
- **PPO 250k GF** (`ppo-long250k`, 60 iterations, more military weight): no trend. Land vs. AIJH
  0.43 → 0.44, military 0.42 → 0.43 (24 eval games per 10 iterations; best snapshot iter 40 with
  0.50/0.49, within noise). Not evaluated with the protocol yet.
- **Input audit** on the training data (`.tmp/data/v5`, 250k BuildOrder decisions, 220k
  BuildLocation candidates):
  - Bugs: `distance_to_nearest_warehouse` is always 1 (`distanceToNearest` skips non-"usual"
    buildings), `territory_animals` is always 0 (animals are figures, not nodal objects).
  - BuildOrder: 44 of 196 inputs are constant (wine/leather/sea, other nations' shields);
    `gf_progress` saturates at 100k GF (36 % of samples); territory water/flag spots saturated in
    50–64 % (linear scaling); no soldier demand/supply inputs.
  - BuildLocation: farm/enemy-military/catapult distances saturated in 94–100 %; HQ distance
    divided by 1000 (≈0.04 ± 0.02); no input for the road connection or the spot size.
    `available_resources` is the only strong signal (chosen vs. mean z = +0.78).
- **V6** (commit 39d70c35c): model files (format version 2) carry their observation layout, so
  V5 models keep exactly the same inputs (3 protocol games replayed bit-for-bit). V6 fixes the bugs,
  scales distances/counts logarithmically, extends time to 400k GF and adds: missing troops,
  possible recruits, visible enemy military buildings, idle buildings/mines (BuildOrder, 199
  inputs); distance to the nearest own flag, wasted spot size, has-consumer flag, global enemy and
  own military distances (BuildLocation, 82 global + 18 per candidate).
- `jobs.py` now caps each job's memory (default 10G, systemd scope): an analysis script had pushed
  WSL into the OOM killer.
- **Running:** `f6-il` – V6 datasets from the same 576 AIJH replays, IL with the bo_v5/bl_v4
  hyperparameters, then the protocol on both seed sets. Baseline: `v5c` (bo_v5 + bl_v4).
- **Result `f6-il`** (35 min; protocol on both seed sets, 384 games per variant):

  | variant | train score | held-out | land train / held-out | military train / held-out |
  | --- | --- | --- | --- | --- |
  | IL v5 (`v5c`: bo_v5 + bl_v4) | 0.34 | 0.43 | 0.80 / 0.83 | 0.83 / 0.79 |
  | **IL v6 (`f6il`: bo_f6 + bl_f6)** | **0.37** | **0.45** | **0.83 / 0.92** | **0.94 / 0.78** |
  | installed PPO on v5 (`ppomm_i60`) | 0.48 | 0.50 | 0.95 / 0.99 | 0.82 / 0.80 |

  Offline the location model gains most (val top-1 0.298 → 0.336, top-3 0.50 → 0.55); the
  BuildOrder model a little (build top-1 0.402 → 0.414). V6 is better than V5 at the same training,
  on both seed sets, but IL alone doesn't reach the PPO-trained model. Not installed. Next: PPO from
  the V6 IL models.

### 2026-12-03: feature set V7
- **V7** (commit 80259e8ed) adds to V6: goods produced in the last 5 min (14 statistic categories),
  land/military trends (own and strongest enemy), time since the last site of each type (a
  `BuildHistory` from `BuildingSiteAdded` notes, identical in game and extraction); per candidate
  the building quality taken from the spots within radius 2 (`BQCalculatorPreview`) and the
  distance to the suppliers of the input wares. V5/V6 games replay bit-for-bit.
- **Result `f7-il`** (same replays and hyperparameters, 2 seed sets):

  | variant | BO build top-1 | BL top-1 / top-3 | train score | held-out | land train / held-out | military |
  | --- | --- | --- | --- | --- | --- | --- |
  | IL v6 | 0.414 | 0.336 / 0.549 | 0.37 | 0.45 | 0.83 / 0.92 | 0.94 / 0.78 |
  | IL v7 | 0.441 | 0.356 / 0.569 | 0.36 | 0.38 | 0.80 / 0.92 | 0.86 / 0.82 |

  Imitates AIJH clearly better but doesn't play better. Suspects: the build memory (at runtime it
  reflects Beowulf's own, different history, so imitation errors compound) and noise in the
  held-out score (96 games). Running `f67-mix` (bo_f6+bl_f7, bo_f7+bl_f6) to separate the halves.
- **Mixed halves** (`f67-mix`; pooled over both seed sets, 288 train / 96 held-out games):

  | variant | train score | held-out | land train / held-out | military |
  | --- | --- | --- | --- | --- |
  | v6 + v6 | 0.37 | 0.45 | 0.82 / 0.91 | 0.93 / 0.78 |
  | BO v6 + BL v7 | 0.34 | 0.35 | 0.79 / 0.87 | 0.88 / 0.75 |
  | BO v7 + BL v6 | 0.38 | 0.40 | 0.83 / 0.85 | 0.90 / 0.80 |
  | v7 + v7 | 0.35 | 0.38 | 0.79 / 0.92 | 0.86 / 0.82 |

  The V7 *placement* inputs are what costs strength (better AIJH imitation, worse play); the V7
  BuildOrder inputs are neutral within noise, so the build-memory compounding suspicion isn't
  confirmed. All IL variants are within ~0.07 of each other (held-out CI ≈ ±0.1); IL alone doesn't
  separate them well.

### 2026-12-03: PPO on BO v7 + BL v6
- `train_ppo.py` takes the input layout from the initial models (commit c21d3d41b), so BuildOrder and
  BuildLocation can use different feature sets.
- `ppo-f7`: multi-map PPO with the ppomm settings, straight from the IL models (bo_f7 + bl_f6),
  60 iterations in 40 min. In-run eval (48 games): land 0.81 → 0.95 at iteration 40, then back to
  0.85; military 0.84 → 0.66.
- Protocol (pooled over both seed sets):

  | variant | train score | held-out | land train / held-out | military |
  | --- | --- | --- | --- | --- |
  | installed `ppomm_i60` (v5) | 0.48 | 0.50 | 0.95 / 0.99 | 0.82 / 0.80 |
  | `ppof7` iteration 30 | 0.42 | 0.47 | 0.89 / 1.05 | 0.77 / 0.89 |
  | `ppof7` iteration 40 | 0.38 | 0.36 | 0.85 / 0.79 | 0.69 / 0.70 |

  Not installed. Iteration 30 differs a lot between the seed sets (held-out 0.56 vs 0.38); the
  in-run eval picked the wrong checkpoint (iteration 40). The richer inputs haven't turned into a
  stronger policy, and PPO again trades military for land.

### 2026-12-03: relative military in the PPO reward
- **Diagnosis:** PPO cuts the weapons/food chain for guardhouses. Share of build decisions, first 5
  vs. last 20 iterations of `ppo-f7`: coal mine 8.3 → 4.2 %, iron mine 4.1 → 2.1 %, well 3.8 →
  0.8 %, farm 4.6 → 2.9 %, guardhouse 5.2 → 13.9 %. Phi only has the *absolute* military, so
  as long as nobody fights in 100k GF, land pays more than soldiers.
- **Change** (commit b81fdb45d): `--relative-military-coef`: Phi += coef · log((own + 10) /
  (opponent + 10)) of the military metric, clipped to ±2. s25py records the opponent's metrics with
  every step.
- **`ppo-f7mil`** (coef 5, otherwise like `ppo-f7`), protocol pooled over both seed sets:

  | variant | train score | held-out | land train / held-out | military train / held-out |
  | --- | --- | --- | --- | --- |
  | installed `ppomm_i60` | 0.48 | 0.50 | 0.95 / 0.98 | 0.82 / 0.80 |
  | `ppof7` it 30 (no term) | 0.42 | 0.47 | 0.89 / 1.05 | 0.77 / 0.88 |
  | `ppof7mil` it 30 | 0.44 | 0.49 | 0.92 / 0.98 | 0.89 / 0.94 |
  | `ppof7mil` it 45 | 0.42 | 0.57 | 0.89 / 1.17 | 0.80 / 1.13 |
  | `ppof7mil` it 60 | 0.49 | 0.47 | 0.97 / 1.06 | 0.81 / 1.02 |

  The military holds up better than without the term and the held-out maps improve; on the
  training maps it's on par with the installed model. Score differences are within noise. The
  real test for the military is the 400k long-game protocol.
- **Long protocol** (64 games at 400k GF, 8 per map):

  | variant | score | land | military | decisive wins / losses |
  | --- | --- | --- | --- | --- |
  | v5c (IL) | 0.30 | 0.52 | 0.67 | 2 / 21 |
  | installed `ppomm_i60` | 0.34 | 0.48 | 0.46 | 9 / 24 |
  | `ppof7mil` it 45 | 0.22 | 0.44 | 0.48 | 7 / 31 |
  | `ppof7mil` it 60 | 0.31 | 0.52 | 0.62 | 10 / 26 |

  It 60 keeps clearly more military in long games (0.46 → 0.62) and a bit more land, but AIJH still
  wins about 40 % of the long games outright; score and losses are unchanged within noise. It 45's
  strong held-out 100k result doesn't carry over.
- **Installed `ppof7mil` iteration 60** (BuildOrder V7, BuildLocation V6) as the bundled models
  (copy in `.tmp/models/ppof7mil_i60`). In 100k games on par with the previous model on the
  training maps and better on the held-out maps (land 1.06, military 1.02); in 400k games clearly
  more military (0.62 vs. 0.46). New tests: V6/V7 observation sizes and ranges, and that the bundled
  models' layout matches the observer.
- **PPO at 250k GF with the relative military term** (from `ppof7mil_i60`, 60 iterations, not
  installed). Pooled over both seed sets:

  | variant | 100k train score / land | 100k held-out score / land | 400k score / land / military | decisive W / L |
  | --- | --- | --- | --- | --- |
  | installed `ppof7mil_i60` | 0.49 / 0.97 | 0.47 / 1.06 | 0.31 / 0.52 / 0.62 | 10 / 26 |
  | `ppo250mil` it 30 | 0.41 / 0.90 | 0.40 / 0.89 | 0.19 / 0.32 / 0.33 | 4 / 30 |
  | `ppo250mil` it 60 | 0.43 / 0.92 | 0.50 / 1.06 | 0.30 / 0.41 / 0.44 | 5 / 22 |

  Training on longer games does not teach defence; the long games get worse on land and military.
  Next: look at concrete 400k defeats to find which rule-based part loses them.
- **Why the long games are lost: no beer.** In 18 of 26 decisive 400k defeats of the installed
  model Beowulf never brews beer (ties: 5 of 28), so it stops recruiting soldiers (military at 100k
  GF 59 vs. AIJH's 196) and is conquered from ~110k GF on. PPO (`actor=beowulf`) has always trained
  with SupplyGuard and ExpansionGuard off, like the runtime, and never learned the beer chain itself.
  (A first note blamed a train/runtime guard mismatch; that was wrong: only the legacy `PpoPlayer`
  actor applies the guards, and it is not used.) Counter-test, installed model with both guards on
  (two seed sets pooled):

  | variant | 100k train score / land | 100k held-out score / land | 400k score / land / military | decisive W / L |
  | --- | --- | --- | --- | --- |
  | `ppof7mil_i60`, guards off (installed) | 0.49 / 0.97 | 0.47 / 1.06 | 0.31 / 0.52 / 0.62 | 10 / 26 |
  | `ppof7mil_i60`, guards on | 0.51 / 1.04 | 0.59 / 1.40 | 0.47 / 0.83 / 1.02 | 15 / 12 |

  Best configuration so far; first time Beowulf wins more long games outright than it loses.
  Replay of a beerless defeat: `.tmp/noteworthy/20261204-long-loss-no-beer`.
- **Where the beer chain breaks.** Replaying beerless defeats to 100k GF: Beowulf has built no
  well, brewery, mill or bakery (AIJH: 1 brewery, 6–12 wells, several mills and bakeries). PPO
  pushes these types down (well 3.0 → 0.6 % of builds, mill/bakery 1.2/1.6 → 0.1 %); the reward
  already contains `produced_beer`, but the chain needs several rare decisions before it pays off.
  Sampling the type at runtime (`--beowulf-temperature 1`) doesn't help: 400k score 0.30, land
  0.43, decisive W/L 8/28, 15 of 28 losses still without beer.
- **Teacher PPO (DAgger with the SupplyGuard as the expert).** `run_episode` can enable the guards
  (`GameSettings.supplyGuard/expansionGuard`); in training mode each forced build is reported as a
  teacher decision (`DecisionRecord::teacher`, `RecordedStep.teacher`) with the observation and mask
  of a regular decision. `train_ppo.py --teacher-guard-prob START END --teacher-anneal-iters N
  --bc-coef C` turns the guard on per episode with a decaying probability and adds
  `C · CE(policy, forced type)` on a buffer of teacher steps to the policy loss. Evaluation never uses
  the guard; with guards off the battle binary plays bit-identical games. Smoke test: ~75 teacher
  steps per 40k-GF episode, initial imitation loss 9.2 (the policy gave the guard's choices ~1e-4).
- **Teacher run 1 failed** (bc 0.5): 100k score 0.07 / 0.10 (train / held-out, iteration 40), land
  ~0.37; 400k decisive W/L 0/46. The teacher only ever says "build X", so the imitation loss taught
  the policy to never pass: builds per episode rose from 286 to 9522 (Farm 25 %), the economy
  drowned in sites. Fix: the imitation softmax excludes the noOp class (it shapes only *which* type
  to build), bc 0.1. A 6-iteration smoke test with the guard always on keeps the noOp rate at
  0.80–0.85. Rerun: job `ppo-teacher2`.
- **Teacher run 2 failed too** (imitation over types only, bc 0.1): 100k score 0.09 / 0.19 (iteration
  40), land ~0.43; 400k decisive W/L 2/39 (it 40) and 1/44 (it 60). The noOp rate held better, but
  military buildings fell from 31 % to 1 % of builds (farms 44 %), so Beowulf stopped expanding. The
  guard fires about 270 times per episode, as often as the policy builds; imitating it pushes the
  economy chain *into* the single type decision and crowds out expansion. With guards at runtime the
  forced builds come *on top* of the policy's choices — that is why the guards help and imitation
  doesn't. The teacher approach in this form is abandoned.
- **Learned supply decision (`ModelSupply`).** A second learned decision, made every 250 GF *in
  addition* to the BuildOrder decision: "which building of the food/beer/iron/weapons/coin chain is
  missing, if any?" (noOp + 11 supply types, BuildOrder model format and observation). Runtime:
  argmax, only with `--beowulf-supply-model` (otherwise Beowulf is unchanged). In training mode every
  decision is reported (`DecisionRecord::Kind::Supply`, `RecordedStep.kind == 2`) with the
  SupplyGuard rule's choice in that state as `teacherAction`. `train_supply.py` trains it by DAgger:
  each round plays the installed models in runtime decoding with the previous round's supply model,
  labels every decision point with the rule, and retrains on all rounds. Job `supply-dagger`: 3 rounds
  × 48 games at 100k GF, then the protocol (guards off) with the final supply model.
- **Supply v1** (`supply-dagger`, 3 DAgger rounds): agreement with the rule only 0.40 in its own
  states. Protocol (guards off, installed BO/BL + supply net), two seed sets pooled: 100k score
  0.49 / 0.58 (train / held-out), land 0.99 / 1.22; 400k score 0.39, land 0.53, military 0.80,
  decisive W/L 6/22 (installed: 0.31 / 0.52 / 0.62, 10/26; guards on: 0.47 / 0.83 / 1.02, 15/12).
  8 of 22 losses still without beer.
- **Supply v2:** the rule's retry timers were invisible to the net; `ModelSupply` now appends one
  input per supply type (time since its last grant / 500 GF, capped at 1). 5 DAgger rounds:
  agreement 0.85, games with beer 0.88 (none: 0.71). Protocol running (job `supply-dagger2`).
- **Supply v2 protocol:** 100k score 0.45 / 0.57 (train / held-out), land 0.95 / 1.22, military
  0.92 / 1.23; 400k score 0.34, land 0.57, military 0.70, decisive W/L 11/18 (7 of the 18 losses
  without beer). Better than the installed model (10/26) and v1 (6/22), still clearly behind guards
  on (15/12, land 0.83). Guards on removes the Eigen2 (5 → 0) and Bergruft (7 → 2) defeats; the
  "guards on" run had *both* guards, so the long tests are now repeated with each guard alone
  (job `eval-guards-split`).
- **Guards split (long tests):** SupplyGuard only 0.38 / land 0.59 / W/L 10/17; ExpansionGuard
  only 0.33 / 0.55 / 10/22; both 0.47 / 0.83 / 15/12; supply v2 + ExpansionGuard 0.45 / 0.73 /
  12/15. The learned supply decision (v2: 0.34 / 0.57 / 11/18) matches the SupplyGuard it imitates;
  the rest of the gap is the ExpansionGuard, which only matters together with the supply chain.
- **Supply v3:** the learned decision also covers the expansion phase (no military building yet):
  it may then only choose Barracks/Guardhouse, labelled by the ExpansionGuard rule, with two more
  timer inputs. The guard's blocking of watchtowers/fortresses before the first military building
  is kept as a mask whenever a supply model is loaded. 5 DAgger rounds, agreement 0.84. Protocol
  running (job `supply-dagger3`).
- **Supply v3 protocol** (installed BO/BL + learned supply decision, no guards, two seed sets
  pooled): 100k score 0.49 / 0.59 (train / held-out), land 1.03 / 1.42, military 0.95 / 1.36 — the
  same as both guards on (0.51 / 0.59, land 1.04 / 1.40, military 0.95 / 1.35). 400k score 0.41,
  land 0.72, military 0.83, decisive W/L 9/18 (both guards: 0.47 / 0.83 / 1.02, 15/12; CIs overlap).
  The rule-based guards are replaced by a learned decision at 100k; in long games a gap remains.
- **PPO with the learned supply decision (Phase B).** `train_ppo.py --init-supply PREFIX` trains the
  supply net as a third policy: the worker exports it per episode, its sampled decisions are PPO
  steps (kind 2, same shaped reward stream, value input = the BuildOrder global without the timer
  inputs), with its own KL-to-reference term; it is checkpointed and exported as `supply_model`.
  The first-minibatch logp sanity check passes with supply steps; resume works. Run: job
  `ppo-supply` from the installed models + supply v3, same settings as `ppof7mil`.
- **PPO with the supply decision did not help** (job `ppo-supply`, from installed BO/BL + supply v3):
  100k score 0.50 / 0.52 (it 30) and 0.49 / 0.46 (it 60) (train / held-out), land 1.01 / 1.03 and
  0.96 / 0.89; 400k score 0.36 / W/L 4/25 (it 30) and 0.34 / land 0.62 / W/L 9/20 (it 60).
  Supply v3 without PPO: 0.49 / 0.59, land 1.03 / 1.42, 400k 0.41 / 0.72 / 9/18. The in-run
  evaluation (training maps, 100k) improved slightly (land 2573 → 2694 vs. ~2850), but as in the
  earlier runs this does not carry over to the held-out maps or long games. Not installed.
- **Installed the learned supply decision (supply v3) as the third bundled model**
  (`libs/s25main/ai/beowulf/supply_model.bin`, 0.2 MB, loaded by default in the lobby and
  `beowulf-battle`; BuildOrder/BuildLocation unchanged = `ppof7mil` iteration 60). Protocol: 100k
  score 0.49 / 0.59 (train / held-out), land 1.03 / 1.42; 400k score 0.41, land 0.72, decisive W/L
  9/18 (before: 0.49 / 0.47, 0.97 / 1.06; 0.31, 0.52, 10/26). `--beowulf-supply-model off` restores
  the previous behaviour; `benchmark.py` records `bundled`, and `make_replay.py` replays older
  benchmarks with `off`. `run_episode` (training) uses a supply model only when one is given.
  Verified bit for bit: the default reproduces a `supply3` protocol game, `off` reproduces a game of
  the previously installed model. New test `SupplyModelBuildsCheapMilitaryFirst`, bundled-model
  layout test extended; the integration suite passes.
- **Why PPO stops improving — diagnosis.**
  - The learner is correct: a synthetic update with a positive advantage for one action raises its
    probability (0.024 → 0.031). The falling "mean return" in metrics.csv is an artefact of the
    potential shaping (r = γΦ' − Φ with Φ < 0 pays a time bonus); PPO does improve its own objective
    in training rollouts (f7mil_mm: final Φ −14.9 → −8.8, land 2033 → 2488), but a second round
    from a PPO model plateaus even there (ppo-supply: Φ −7.9 → −8.3, land 2531 → 2509).
  - **Training and deployment decode differently.** PPO trains the stochastic policy (types and
    locations sampled at T = 1); the game uses the deterministic decoding (build iff U < 1 − p(noOp),
    argmax type, argmax location). Same seeds, 128 games on 8 maps, land Beowulf / AIJH:
    IL init sampled 0.67, deterministic 0.88; after PPO (f7mil it 60) sampled 0.92, deterministic
    0.96. Most of what PPO learns is to make the noisy sampled policy behave like its deterministic
    decoding, which the game already had; only part of it reaches the deployed policy, and once the
    two are close (second round) there is little left to gain.
  - Bug (fixed): in runtime-mode episodes the economy-metrics tracker was only updated at the end
    and saw just the last statistic steps, so Φ of the in-run "runtime" evaluations was wrong
    (~−70 for both players; land/military were right). It is now updated every 500 GF; sampled
    episodes are bit-identical (Suempfe check), runtime Φ is now plausible (−13.7 instead of −73).
- **PPO on the deployed policy (factorized low-temperature sampling, job `ppo-tau03`).**
  Training-mode sampling with `--policy-temperature 0.3`: build with the model's unmasked build
  probability (as at runtime), type / location / supply from softmax(scores / 0.3), each type at
  most once per decision; the learner uses the same log-probabilities (first-minibatch ratio check
  passes). Sampled training games now look like runtime games (sites per iteration 200–235 vs. 229
  in the runtime eval). Run from `ppof7mil` it 60 + supply v3, 60 iterations, otherwise like
  `ppo-supply`. Protocol (100k train / held-out score, land; 400k score, land, decisive W/L):

  | variant | 100k train | 100k held-out | 400k |
  |---|---|---|---|
  | supply3 (installed) | 0.49, 1.03 | 0.59, 1.42 | 0.41, 0.72, 9/18 |
  | ppo-supply it 30 (T = 1) | 0.50, 1.01 | 0.52, 1.03 | 0.36, 0.54, 4/25 |
  | ppo-supply it 60 (T = 1) | 0.49, 0.96 | 0.46, 0.89 | 0.34, 0.62, 9/20 |
  | **ppo-tau03 it 30** | 0.52, 1.03 | 0.55, 1.17 | **0.45, 0.84, 18/18** |
  | ppo-tau03 it 60 | 0.46, 0.94 | 0.59, 1.37 | 0.38, 0.58, 10/20 |

  First PPO run that does not make long games worse: it 30 has the best 400k result so far (as many
  decisive wins as losses, land 0.84), with 100k on par. Not significant (CIs overlap), and it 60
  falls back again, so the gain is fragile (drift after ~30 iterations; in-run eval Φ diff
  −6.2 → −4.6 at it 20, then −7 to −8.5). Replay: `20261204-ppot-i30-long-win` (win at GF 272785).
- **ppo-tau03 it 30 not confirmed (job `confirm-tau03`).** 128 more 400k games on new seeds (7000,
  8000) for it 30 and the installed supply3: score 0.41 vs 0.38, land 0.62 vs 0.62, decisive W/L
  21/36 vs 24/29. Pooled over 192 games: 0.43 [0.36, 0.50] vs 0.39 [0.32, 0.46], land 0.69 vs 0.66,
  W/L 39/54 vs 33/47: no significant difference. The neighbouring checkpoints are worse on the
  original seeds (it 20 0.34, it 25 0.36, it 35 0.33, it 60 0.38; it 30 0.45), so the first it 30
  result was seed luck. Not installed; supply3 stays. Conclusion: matching the training sampling
  to the deployed decoding was necessary (PPO no longer degrades the policy), but PPO on 100k
  shaped rewards still doesn't move the long-game result, where Beowulf loses land
  (land ≈ 0.65 at 400k vs. ≈ 1.0–1.4 at 100k).
- **Evaluations in one shared game pool (`analysis/eval_batch.sh`, `analysis/run_pool.py`).** The
  protocol played map by map: 8 (long) or 24 games, then waited for the slowest. Measured on the
  `confirm-tau03` job (448 long games, 69 min): on average only 3.6 of 24 cores were busy, the
  slowest game of a map took twice the median. `eval_batch.sh` takes several `eval_protocol.sh`
  calls (one per line, optional `BENCH_SEED=...`) and plays all their games in one pool, longest
  first; `eval_protocol.sh` with `EVAL_POOL_FILE` only queues its games. Same commands and seeds:
  8 games of a pooled test batch are bit-identical to the earlier `supply3` / `s9_supply3` results.
  Expected ~4-5x faster long evaluations at the same worker count.
- **Supply v4: DAgger rounds up to 400k GF (job `supply-dagger4`).** v3's five 100k rounds plus four
  rounds of 400k games (BO/BL = `ppof7mil` it 60). The v3 net agreed with the SupplyGuard rule in
  only 62 % of late-game states (round 5), v4 in 92 % (eval round 9, beer in 81 % of episodes).
  Protocol vs. supply3 (installed), 100k both seed sets, 400k three seed sets (5000/7000/8000):

  | | 100k train | 100k held-out | 400k (192 games) |
  |---|---|---|---|
  | supply3 | 0.49 [0.44, 0.55], land 1.03 | 0.59 [0.49, 0.69], land 1.42 | 0.39 [0.32, 0.46], land 0.66, W/L 33/47 |
  | supply4 | 0.51 [0.45, 0.56], land 1.04 | **0.69 [0.59, 0.77]**, land 1.43 | 0.44 [0.37, 0.51], land 0.69, W/L 35/52 |

  First variant whose held-out score CI excludes 0.5 (target criterion; only 2 held-out maps, 96
  games). Better or equal everywhere, but no single difference is significant; Bergruft stays the
  weak map (0.21 / 0.04), long games are still lost on land (0.69).
- **Supply v4 installed** as the bundled `supply_model.bin`. The default reproduces a `supply4`
  protocol game bit for bit. `benchmark_args.json` now records the bundled model's hash, and
  `make_replay.py` restores older bundled versions from git (older "bundled" benchmarks = supply v3;
  checked by replaying a `long_s7_supply3` game). In real expansion-phase decisions v4 follows the
  guard rule in 98 % (v3 90 %), and late in 400k games, after losing all military buildings, v3 built
  barracks in 79 % of decisions where the rule says 3 %. In the artificial integration-test world v4
  waits instead of building, so the test now checks the actual guarantee (only barracks/guardhouse
  or nothing before the first military building, no watchtower/fortress).
- **Lean PPO rollout workers.** The C++ sampler records the log-probability of every sampled decision
  (`DecisionRecord::logProb`, `RecordedStep.log_prob`); the learner exports the policies once per
  iteration (`ppo.export_policy_files`) and computes all values batched on the GPU
  (`ppo.fill_values`). The beowulf-actor worker (`common/rollout.py`) no longer imports torch, and
  "spawn" no longer re-imports the learner script in the workers. Worker memory 650 MB → 52 MB
  (30k-GF smoke test, same episodes as before); the first-minibatch ratio check confirms that the
  C++ log-probabilities match the learner's. `train_supply.py` uses the same workers.
- **PPO on 400k games (job `ppo-long400k`), not adopted.** From `ppof7mil_i60` BO/BL + supply v4
  (fixed), 6 train maps, 44 episodes of 400k GF per iteration, tau 0.3, 50 iterations (lean workers:
  22 in parallel). Protocol (100k both seed sets, 400k three seed sets):

  | | 100k train | 100k held-out | 400k (192 games) |
  |---|---|---|---|
  | supply4 (init) | 0.51 [0.45, 0.56], land 1.04 | 0.69 [0.59, 0.77], land 1.43 | 0.44 [0.37, 0.51], land 0.69, W/L 35/52 |
  | it25 | 0.47 [0.41, 0.53], land 1.04 | 0.61 [0.51, 0.71], land 1.39 | 0.44 [0.37, 0.51], land 0.65, W/L 25/57 |
  | it50 | 0.50 [0.45, 0.56], land 1.01 | 0.56 [0.46, 0.66], land 1.25 | 0.41 [0.34, 0.48], land 0.60, W/L 28/56 |

  Worse than its init everywhere, also in its own training signal: mean return falls from -0.7
  (it1) to about -5..-10, training wins 12 -> 2-6 of 44, noOp rate 0.85 -> 0.91-0.94, BO entropy
  0.34 -> 0.18-0.25. So the update itself makes the policy worse on the objective it optimizes;
  this is not (only) a reward-vs-score mismatch. Same pattern as every PPO run since `ppof7mil`.
- **Early watchtower/fortress mask measured (job `early-mil-mask`), kept.** `--beowulf-early-military-mask
  off` lifts only the mask (no watchtower/fortress before the first military building); new
  `eval_protocol.sh --small` mode with the four smallest 2-player land maps (TueranTuer 32x48,
  Iceland1 48x48, ZIMA 96x32, Feuertaufe 64x64), 100k, both seed sets:

  | | 100k train | 100k held-out | 400k (192 games) | small maps (192 games) |
  |---|---|---|---|---|
  | mask on (supply4) | 0.51 [0.45, 0.56], land 1.04 | **0.69** [0.59, 0.77], land 1.43 | 0.44, land 0.69, W/L 35/52 | 0.22 [0.17, 0.28], land 0.45 |
  | mask off | 0.46 [0.40, 0.52], land 0.98 | 0.57 [0.47, 0.67], land 1.18 | 0.43, land 0.66, W/L 34/55 | 0.26 [0.20, 0.32], land 0.54 |

  Off is worse on the protocol (held-out -0.12, land 1.43 -> 1.18) and only slightly, not
  significantly, better on the tiny maps, so the mask stays. Bigger finding: **Beowulf is weak on
  small maps regardless of the mask** (Feuertaufe 0.06, ZIMA 0.15, TueranTuer 0.23, Iceland1 0.44);
  on Feuertaufe AIJH destroys it at 37-50k GF in most games. Replay:
  `.tmp/noteworthy/20261204-small-map-rush-loss`.

## 2026-12-06 · Small maps: attacks on a full HQ

- **AIJH mirror on the four small maps is balanced** (0.48 [0.41, 0.55]), so Beowulf's 0.22 is its
  own weakness. Two failure modes, found with a new `military_series` in the battle result JSON
  (military buildings, their troops, soldiers in storehouses, buildings lost):
  1. **TueranTuer / Iceland1: Beowulf burns its HQ soldiers on the enemy HQ.** Losing all storehouses
     means surrender (AIJH's testDefeat). Beowulf's HQ is empty at ~10k GF, AIJH's keeps 8-15; then
     AIJH takes Beowulf's HQ (19 of 24 TueranTuer games lost at 12-19k GF while ahead on land).
     AIJH's `tryToAttack` compares soldier strength only for military-building targets, so an HQ
     with ~50 defenders is attacked as well; Beowulf expands faster towards the enemy, gets into
     range first and loses the war of attrition.
  2. **Feuertaufe / ZIMA: military build tokens expire.** Same number of military buildings as AIJH,
     half the troops (14 vs. 28 at 30k GF), 3x the buildings lost. Guardhouse tokens: 51 granted, 13
     built, 25 times the location model had no candidate where AIJH's search found a spot; fortress
     14 granted, 1.7 built. `--beowulf-nocandidate-fallback on`: Feuertaufe 0.04 -> 0.25 (24 games),
     but it lost more games on the protocol maps on 2026-11-30.
- **Fix for 1, on by default:** virtual hook `AIPlayerJH::isAttackWorthwhile` (default = AIJH's own
  rule; AIJH games bit-identical, 48/48 checked), Beowulf additionally requires more strength than an
  occupied storehouse's soldiers (`--beowulf-warehouse-attack-check`, default on):

  | | 100k train | 100k held-out | 400k (192) | small maps (192) |
  |---|---|---|---|---|
  | before (supply4) | 0.51, land 1.04 | 0.69, land 1.43 | 0.44, land 0.69, W/L 35/52 | 0.22 [0.17, 0.28], land 0.45 |
  | warehouse check | 0.51, land 1.05 | 0.69, land 1.42 | 0.44, land 0.69, W/L 35/52 | **0.39 [0.32, 0.46]**, land 0.56 |

  Per small map: TueranTuer 0.23 -> 0.73, Iceland1 0.44 -> 0.60, Feuertaufe 0.06 and ZIMA 0.15
  unchanged. Benchmarks record the value; `make_replay.py` replays older ones with the check off
  (checked on both variants). Replay: `.tmp/noteworthy/20261206-tueran-win-hq-check` (the seed
  Beowulf lost at 16.2k GF before, now won at 13.8k).

## 2026-12-06 · Small maps part 2: V8 input "free military spots" + small-map training — not adopted
- New BO feature version V8 (259 inputs): log-normalized count of free military spots per size
  (hut/house/castle) from `BuildLocations` over the own territory. Build-order IL retrained on the
  v4 replays + 192 new replays of four further small maps (DICKEGRE, Bergschlumpf, AUG, PikeAndPoke;
  not in the small eval set), then PPO 60 iterations on the 6 train + 4 small eval maps (job `f8small`,
  same recipe as ppof7mil, supply4 model, warehouse check on).

  | | 100k train | 100k held-out | 400k (192) | small maps (192) |
  |---|---|---|---|---|
  | baseline (supply4 + warehouse check) | 0.51, land 1.04 | 0.69, land 1.43 | 0.44, land 0.69, W/L 35/52 | 0.39, land 0.56 |
  | f8s it30 | 0.43, land 0.89 | 0.57, land 1.31 | 0.48, land 0.86, W/L 41/44 | 0.33, land 0.57 |
  | f8s it60 | 0.45, land 0.88 | 0.55, land 1.24 | 0.42, land 0.69, W/L 33/60 | 0.39, land 0.68 |

  Per small map (it60 vs. baseline): Feuertaufe 0.06 -> 0.23, ZIMA 0.15 -> 0.17, Iceland1 0.60 -> 0.42,
  TueranTuer 0.73 -> 0.75. The two target maps improve (Feuertaufe land 0.12 -> 0.40), but the protocol
  maps lose 0.06-0.14, so overall worse. Not installed. The feature stays available (V8, tested);
  feature effect and retraining effect are not separated (no V7 control with the same small-map data).

## 2026-12-07 · PPO audit: credit assignment, lambda, frozen build probability
- **Audit** (`analysis/ppo_audit.py`, job `audit100k`): 120 sampled 100k episodes of the init policy
  (ppof7mil_i60 + supply4), value nets fitted on half, advantages on the other half. Advantage of
  BuildOrder *build* vs. *noOp*, paired within (episode, 5k-GF window), in units of the normalized
  advantage:

  | value net | lambda 0.95 | 0.99 | 0.998 | 1.0 (Monte Carlo) |
  |---|---|---|---|---|
  | MC-fitted | -0.051 (t -1.4) | +0.019 | +0.028 | +0.021 (t +1.2) |

  lambda 0.95 minus lambda 1, paired by episode: -0.071 (t -2.3). So the default lambda 0.95 (≈1000 GF
  credit horizon) systematically credits noOp over building, and the whole build-vs-noOp signal of 60
  episodes is at t ≈ 1: one iteration of 40-44 episodes carries almost no information about the timing
  decision. The value context (V(s, type) vs. V(s, none)) cancels in the BuildOrder advantage (zero-GF
  lambda factor 1), so it is not a bias source.
- **A/B** (job `audit-ab`, 100k, 6 train maps, 60 iterations from the same init, iteration 60 on the
  protocol): `--freeze-build-prob 10` (new) trains only the type conditional on building and the
  location; the build probability stays at the init's.

  | | 100k train | 100k held-out | 400k (192) | small (192) | train-time Phi it1-10 -> it51-60 |
  |---|---|---|---|---|---|
  | init (supply4) | 0.51, land 1.04 | **0.69**, land 1.43 | 0.44, W/L 35/52 | 0.39 | |
  | lambda 0.95 (control) | 0.52, land 1.09 | 0.58, land 1.20 | 0.45, W/L 34/61 | 0.43 | -5.1 -> -6.4 |
  | lambda 0.998 | 0.48 | 0.60 | 0.35, W/L 30/53 | 0.33 | -5.4 -> -6.1 |
  | lambda 0.998 + frozen build prob | 0.49 | 0.54 | 0.42, W/L 32/57 | 0.32 | -5.7 -> -4.4 |
  | same, 160 episodes/iteration | 0.53, land 1.06 | 0.56, land 1.18 | 0.44, W/L 40/60 | 0.39 | **-5.0 -> -3.3**, wins 2.1% -> 3.7% |

  First PPO run that improves its own objective: frozen build probability + 4x batch. But it does
  not carry over to the protocol: train maps unchanged, held-out drops like in every PPO variant
  (0.69 -> 0.54-0.60), 400k and small maps unchanged. Nothing installed. Conclusions: (1) the timing
  decision must not be trained with this signal (frozen build prob, or a far bigger batch); (2) the
  remaining gap is shaped Phi vs. score plus overfitting to the 6 train maps -- next PPO attempts
  need a reward closer to the score (land ratio / win) and held-out maps for checkpoint selection.

## 2026-12-07 · PPO with a score-like reward: first PPO gain on the protocol (land3ns)
- New `train_ppo.py --timeout-land-reward SCALE`: a game that hits --max-gf ends with terminal reward
  tanh(SCALE * log(own land / opponent land)) x --terminal-coef instead of the value bootstrap (the
  benchmark scores a timeout by the land lead); `--shaping-scale` weights the Phi shaping. eval.csv
  now has the benchmark-like `score`; held-out maps (Eigen2/Suempfe, 16 games each) every 10 iterations.
- Job `landreward`: init ppof7mil_i60 + supply4, 100k, 6 train maps, lambda 0.998,
  `--freeze-build-prob 10`, 160 episodes/iteration, 60 iterations, `--timeout-land-reward 3`;
  land3 = shaping 0.2, land3ns = no shaping. Best held-out checkpoint was iteration 60 for both.

  | | 100k train | 100k held-out | 400k (192) | small (192) |
  |---|---|---|---|---|
  | init (supply4) | 0.51 [0.45, 0.56], land 1.04 | 0.69 [0.59, 0.77], land 1.43 | 0.44, land 0.69, W/L 35/52 | 0.39, land 0.56 |
  | Phi reward (audit lam998fzb) | 0.53, land 1.06 | 0.56, land 1.18 | 0.44, W/L 40/60 | 0.39 |
  | land3 (shaping 0.2) | 0.56 [0.50, 0.61], land 1.11 | 0.65, land 1.55 | 0.43, W/L 35/50 | 0.38 |
  | **land3ns (no shaping)** | **0.60 [0.54, 0.65]**, land 1.10 | 0.68 [0.58, 0.76], land 1.53 | 0.43, land 0.71, W/L 36/51 | **0.44**, land 0.67 |

  First PPO run that beats its init on the protocol: train +0.09 (CI now above 0.5), held-out kept
  (land 1.43 -> 1.53), small maps +0.05, 400k unchanged (trained on 100k only). The shaped Phi was the
  problem: the less of it, the better. Not installed yet. Replay: `.tmp/noteworthy/20261207-land3ns-suempfe-fast-win`
  (Suempfe, outright win at 51k GF; the init only led on land at the 100k timeout).

## 2026-12-07 · User replay review (land3ns Suempfe): water, early demolitions, board shortage
- **Barracks for water:** the engine's land statistic (`Country`) counts owned water nodes; the same
  holds for the location feature `military_land_gain`, the new land-lead PPO reward and the benchmark's
  timeout leader. Claiming a lake therefore looks like progress to model, reward and evaluation.
- **Early demolitions** (temporary instrumentation, 8 games, not committed): mostly sites AIJH's job
  system removes because no road connects them, and woodcutters/hunters/quarries (one iron mine at
  7.5k GF) without resources. Strongly map-dependent: Suempfe 38 (Beowulf) vs. 5 (AIJH) before 25k GF,
  Yy 18 vs. 4, Bergruft 37 vs. 71. Over the whole games Beowulf demolishes 82 inland military buildings,
  AIJH 28.
- **Board shortage:** Beowulf runs 14 open sites at 5-10k GF vs. AIJH's 8-9 with the same board
  output; AIJH caps military sites at military buildings + 3, Beowulf's build decision has no cap.
- All three are in the backlog (progress.json), ranked: water/usable land, site budget, demolitions.

## 2026-12-08 · Water as land: usable-land count, feature and reward measured — default stays off
- `GameObserver::isUsableLand/countUsableLand` (a node with walkable terrain around it); result JSONs
  and the s25py episode record carry `usable_land` per player; dashboard `usable_land_ratio`.
  `--beowulf-usable-land-gain on` makes the location feature military_land_gain ignore water;
  `train_ppo.py --timeout-land-metric usable` (default) rewards the usable-land lead.
- Measured (job `usable`; "land" = engine statistic with water, "usable" = without):

  | | 100k train | 100k held-out | 400k (192) | small (192) |
  |---|---|---|---|---|
  | supply4 (feature as trained) | 0.51, land 1.04 | 0.69, land 1.43 | 0.44, land 0.69 | 0.39 |
  | supply4, usable-land feature on | 0.50, usable 0.99 | 0.53, usable 1.24 | 0.37, usable 0.55 | 0.34 |
  | land3ns it60 (feature as trained) | **0.60**, land 1.10 | 0.68, land 1.53 | 0.43, land 0.71 | **0.44** |
  | land3ns it60, feature on | 0.54, usable 1.07 | 0.57, usable 1.26 | 0.41, usable 0.59 | 0.40 |
  | usl3 it20 (PPO: usable reward + feature) | 0.54, usable 1.10 | 0.70, usable 1.53 | 0.41, usable 0.64 | 0.33 |
  | usl3 it60 | 0.54, usable 1.06 | 0.59, usable 1.29 | 0.42, usable 0.69 | 0.38 |

  Findings: (1) in aggregate Beowulf does not own more water than AIJH: usable-land ratio ≈ land
  ratio (e.g. supply4u 0.99 vs. 1.00, land3nsu 1.07 vs. 1.07) -- water grabbing is a per-game visual
  problem, not a scoring trick. (2) Switching the feature on for models trained with water counted
  costs 0.06-0.16 (distribution shift of the location model); 60 PPO iterations don't recover it.
  So the default stays **off** (all current models; old games replay identically, checked on the
  Suempfe replay game). A usable-land model needs IL data regenerated with the feature on, then PPO.

## 2026-12-08 · Human replays from GitHub issues: not usable for training
- 28 replays (26 unique) the user collected from RTTR GitHub issue attachments (.tmp/human/raw,
  sources in Fundstellen.csv). `replay-data-extraction` got `--stop-at-desync` (keep the data up to the
  last verified checksum; replays of other game versions all desync at some point) and
  `--players human|ai|all`; human players are labeled "human" in the dataset metadata.
- Result: bug-report replays, not games. Recorded with 15 different game versions; 17 desync within
  the first 12k GF. The ones that stay in sync long (up to 2.6M GF) have almost no build commands at all
  (late savegame states, mostly 4-8 players on custom maps). Usable human build decisions in total:
  ~180, all from the first 4-11k GF (Alex ~110 in PR test games, Tobbel 43, tim 23); 0.1% of the IL
  data. Not used for training. Small hint: in the same games the human opened fewer sites early
  (Alex 20-27 builds by ~5k GF vs. 26-43 per hard AIJH).
- Useful human data would be fresh 1v1 games vs. AIJH (hard) on the protocol train maps, recorded with
  a client whose game logic matches this branch (the upstream nightly 20261201 that plays our converted
  replays), complete games of normal length. Also cleaner for provenance than third-party issue files.

## 2026-12-08 · Site cap (rule as mask) on land3ns: 400k gets better
- `--beowulf-max-open-sites N`: no new site while N own sites are open (incl. ordered), the model still
  picks among the allowed types; `--beowulf-military-site-rule` (AIJH's military sites <= military
  buildings + 3) never bound in a test game. On land3ns it60 (job `sitecap`):

  | | 100k train | 100k held-out | 400k (192) | small (192) |
  |---|---|---|---|---|
  | no cap | 0.60, land 1.10 | 0.68, land 1.53 | 0.43, land 0.71, W/L 36/51 | **0.44**, land 0.67 |
  | cap 8 | 0.60, land **1.29** | 0.67, land **1.64** | **0.53** [0.46, 0.60], land 0.86, W/L **55/44** | 0.36, land 0.56 |
  | cap 10 | 0.60, land 1.22 | 0.64, land 1.40 | 0.48, land 0.77, W/L 36/44 | 0.33 |
  | cap 12 | 0.58, land 1.20 | 0.69, land 1.54 | 0.44, land 0.71, W/L 41/49 | 0.39 |

  Cap 8: much more land on the protocol maps and the first 400k result above 0.5 with more decisive
  wins than losses, but the small maps lose 0.08. Follow-up (job `sitecap2`): cap 8 / cap 6 with the
  military types exempt (`--beowulf-open-sites-exempt-military`), cap 6.
- Follow-up `sitecap2` (land3ns it60):

  | | 100k train | 100k held-out | 400k (192) | small (192) |
  |---|---|---|---|---|
  | cap 8, military exempt | 0.37, land 0.83 | 0.39 | 0.24, W/L 10/119 | 0.45 |
  | cap 6 | **0.63** [0.57, 0.68], land 1.29 | 0.62, land 1.37 | **0.57** [0.50, 0.64], land 0.90, W/L 44/42 | 0.36 |
  | cap 6, military exempt | 0.37 | 0.31 | 0.14, W/L 8/125 | 0.40 |

  Exempting military types is a disaster (military sites flood, the economy starves): the cap works
  *because* it limits military sites. Cap 6 is the best so far on train and 400k; held-out and small
  maps pay. Next (`sitecap3`): cap grows with boards in storage (`--beowulf-boards-per-extra-site`).
- Follow-up `sitecap3` (land3ns it60, cap grows by 1 per K boards in storage):

  | | 100k train | 100k held-out | 400k (192) | small (192) |
  |---|---|---|---|---|
  | cap 6 + 1 per 5 boards | 0.60, land 1.23 | 0.62, land 1.43 | 0.46, land 0.76, W/L 48/39 | 0.43 |
  | cap 6 + 1 per 10 boards | 0.59, land 1.19 | 0.65, land 1.42 | 0.50, land 0.75, W/L 47/51 | 0.40 |
  | cap 4 + 1 per 5 boards | 0.53, land 1.14 | 0.66, land 1.35 | 0.41, W/L 41/50 | 0.41 |

  The board-dependent cap lands between "no cap" and "fixed cap": it gives back part of the small-map
  loss but also most of the 400k gain. Averaged over the four columns all variants are within
  0.53-0.55, so the cap mainly *moves* strength from small maps to long games; no variant is better
  everywhere. Fixed cap 6 / cap 8 remain the best for long games (400k 0.57 / 0.53), the uncapped
  land3ns for small maps. Not installed as default (user decision).

## 2026-12-07 · Learned attacks, stage 1: imitation of AIJH's rule (base: land3ns it60 + site cap 6)
- User decision: site cap 6 is the base for the attack work (not installed as default).
- New `beowulf::ModelAttack`: at AIJH's attack cadence (100 GF) Beowulf chooses among "wait" and the
  allowed targets (rules only mask: attackable, visible, near the border, available attackers, no
  occupied warehouse with less strength). CandidateScorer in the BuildLocation model format over
  [BuildOrder global || 20 target features]. AIJH's `tryToAttack` became a virtual hook (AIJH unchanged).
  Without a model Beowulf keeps AIJH's rule. `--beowulf-attack-model`, s25py `attackModel`/`recordAttacks`.
- `train_attack.py` (job `attack-il1`): 192 episodes x 200k GF on the 6 train maps, 70k decisions (6.6 %
  attacks); validation agreement attack/wait 1.000, chosen target always one the rule would pick.
- Protocol (job `atkil1`), same base with the IL attack model vs. the rule:

  | | 100k train | 100k held-out | 400k (192) | small (192) |
  |---|---|---|---|---|
  | cap 6, rule attacks | 0.63, land 1.29 | 0.62, land 1.37 | 0.57 [0.50, 0.64], W/L 44/42 | 0.36 |
  | cap 6, IL attack model | 0.63, land 1.28 | 0.62, land 1.19 | 0.52 [0.45, 0.59], W/L 49/47 | 0.35 |

  Equivalent within the CIs (differences: deterministic target choice instead of random, all frontier
  buildings searched). Good init for stage 2: PPO on the attack decision (coarser cadence, soldier count).

## 2026-12-07 · Learned attacks, stage 2: attack-only PPO (job `ppo-atk1`, running)
- `train_ppo.py --init-attack PREFIX --attack-only --max-open-sites 6`: rollouts play BuildOrder/
  BuildLocation/supply in their runtime decoding (as in real games) and sample only the attack decision
  (s25py `attackSampling`); PPO head for kind-3 steps (CandidateScorer, wait + targets). ~130 attack
  decisions and ~28 attacks per 200k-GF episode, i.e. a much denser credit signal than BuildOrder's.
- Init `il1s10`: IL with label smoothing 0.1 (`train_attack.py --label-smoothing`): same argmax as il1
  (agreement 1.000), sampling entropy 0.25 instead of 0.03, so PPO can explore.
- Recipe: 6 train maps, 192 episodes x 200k GF per iteration, 60 iterations, gamma 0.9999 / lambda 0.9995
  per 50 GF, terminal reward only (win/loss, timeout land lead tanh(3 log ratio)), T = 1, lr 1e-4,
  kl 0.02 to the init. Held-out eval (Eigen2/Suempfe) at init: 0.53.
- Result `ppo-atk1` (60 iterations): the policy did not move. KL to the init 0.003, ~28 attacks per
  episode throughout, in-run held-out eval 0.53 at every checkpoint (0.59 at it50 is noise). On 16k
  recorded states the runtime argmax of it60 attacks in exactly the same states as the init and differs
  only in 0.7 % of decisions (another worthwhile target). Not benchmarked. Cause: terminal-only reward
  after 200k GF credits ~28 attacks per game with mostly noise.
- Next (`ppo-atk2`): dense shaping for the attack decisions only through relative potentials
  (`--relative-land-coef 3`, new: 3 log(own land / opponent land), plus relative military 1; all
  absolute metric weights 0), shorter credit (gamma 0.9995, lambda 0.99 per 50 GF), lr 3e-4, ent 0.003.
- Result `ppo-atk2` (40 iterations, dense relative land/military shaping): the sampled policy moved
  (KL to init 0.019, entropy 0.27 -> 0.17, value net explains 87 % of the return variance), but only
  towards the rule: p(attack | no worthwhile target) 0.063 -> 0.031, p(wait | worthwhile target) 0.050 ->
  0.064, unworthwhile targets stay ~0. The runtime argmax is unchanged (same attack/wait in every
  recorded state, other target in 0.7 %); in-run held-out eval 0.53-0.59 = noise. Not benchmarked.
- Conclusion: within this action space ("attack target X with all available soldiers now, or wait")
  AIJH's rule is a local optimum that PPO confirms instead of beating. New tactics need actions the rule
  cannot express: how many soldiers (keep defenders, probe vs. all-in), concentrating troops before a
  mass attack, target priority by land/economy value, not only per-target strength.
