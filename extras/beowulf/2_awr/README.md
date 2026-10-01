# Step 2: Advantage-Weighted Regression (planned)

Bridge between imitation and reinforcement learning: reuse the step-1 training loops, but weight
each sample by how well the deciding player's economy developed *after* the decision.

Win/loss is too sparse for this (Beowulf currently wins 0/20 against AIJH, so every sample would
get the same outcome). Instead, the outcome is measured with dense economic metrics that are
already tracked by the game's statistics (`GamePlayer::GetStatistic` / `StatisticType`,
`GamePlayer::IncreaseMerchandiseStatistic`) or by `GameObserver`.

## Metrics

Per player, sampled every `BuildOrderDecisionIntervalGf`:

| Group | Metric | Source | Kind |
| --- | --- | --- | --- |
| Land | territory size | `StatisticType::Country` | level |
| Building material | produced wood, boards, stones | merchandise stat 0, 1, 2 | cumulative |
| Food | produced fish/bread/meat, water, beer | merchandise stat 3, 4, 5 | cumulative |
| Mining | mined coal, iron ore, gold ore | merchandise stat 6, 7, 8 | cumulative |
| Refining | produced iron, coins | merchandise stat 9, 10 | cumulative |
| Tools / weapons | produced tools, weapons | merchandise stat 11, 12 | cumulative |
| Military | weighted soldier count | `StatisticType::Military` | level |
| Efficiency | average productivity | `StatisticType::Productivity` | level |
| Backlog | open building sites | `BuildingRegister::GetBuildingSites().size()` | level (penalty) |
| Potential | raw resources in territory | `GameObserver::FillPlayerTerritory` | level |

Notes:
- The merchandise statistics count *produced* goods per statistic step and are reset afterwards,
  so replay-sim has to accumulate them into running totals.
- "Raw resources in territory" is a state, not a yield: mining lowers it. Only use it with a small
  weight (it mostly mirrors land growth), otherwise it penalizes mining.
- Produced wood is a raw input that's immediately consumed by sawmills to make boards (the actual
  building material); it's a weaker economy signal than boards/stones. Give it a low or zero
  weight `w_k` relative to produced boards/stones so the weighting doesn't reward stockpiling raw
  logs over finished building material.
- The building-site backlog targets the over-building problem directly: many open sites mean
  boards/stones and builders are spread too thin.
- Any single metric can be gamed (e.g. "boards produced" alone rewards building sawmills over
  and over), so always use a balanced combination.

## Return and advantage

For decision `t` of player `p` at game frame `gf_t`:

```
m_k(t)  = metric k, z-normalized per GF bucket using the AIJH reference replays
Phi(t)  = sum_k w_k * m_k(t)                      (cumulative metrics: log(1 + x) before normalizing)
R_t     = Phi(t + H) - Phi(t)                     (H = horizon, e.g. 5000-10000 GF;
                                                   buildings take ~1-3k GF to finish and produce)
A_t     = R_t - b(t)                              (baseline: mean R per GF bucket; later a small
                                                   value net V(obs) fitted on the same data)
w_t     = min(exp(A_t / beta), w_max)             (beta ~ std(A), w_max ~ 20)
```

Training minimizes the IL cross-entropy weighted by `w_t` (NoOp samples included, so "build
nothing" is rewarded when it is followed by good development). Since `R_t` is a difference of
`Phi`, the per-step rewards telescope over a game: the implicit objective is a high `Phi` late in
the game, and short-term spikes do not pay off.

Credit assignment is noisy: `R_t` reflects all decisions inside the horizon. AWR tolerates that,
but it needs a lot of samples, so keep the horizon moderate.

## Data

AWR needs samples whose *decisions* differ, not only the random seed:
- the existing AIJH-vs-AIJH replays (reference distribution, also used for normalization),
- Beowulf vs. AIJH replays (`analysis/benchmark.py --keep-replays`),
- Beowulf with sampling instead of argmax (new option: softmax temperature for the build order),
  so that similar states lead to different decisions.

## Implementation plan

1. **replay-sim: metrics time series.** New `MetricsRecorder`, called from `OnGFStart` every
   `BuildOrderDecisionIntervalGf`. It records the raw metric vector per player (merchandise
   accumulated into running totals). The dataset `.npz` gets `metrics[T, P, M]` and
   `metrics_gf[T]`, plus a per-sample `decision_step`/`player` index. Weights, horizon and
   normalization are applied in Python, so changing them does not require re-running replay-sim.
2. **`common/returns.py`**: metric normalization, `Phi`, `R_t`, baseline, advantages and weights.
   CLI options `--metric-weights`, `--horizon-gf`, `--beta`, `--max-weight`.
3. **`common/dataset.py`**: optional per-sample `sample_weight` (default 1.0 = plain IL).
4. **`1_il/train_*.py`**: `--weight-by awr` switches to the weighted cross-entropy; optionally
   `--init-from .tmp/out/<model>.npz` to fine-tune from the IL model. Report plain and weighted val
   top-1.
5. **Beowulf exploration**: optional temperature for `BuildOrderModel::RankBuildingTypes`
   (sampling instead of sorting), configurable via `beowulf-battle`.
6. **Evaluation (replaces win rate for now)**: `beowulf-battle --stats-interval <gf>` writes the
   metric time series into `--result-json`. `analysis/benchmark.py` reports `Phi` and each
   metric at fixed GFs (e.g. 20k / 50k / 100k), relative to AIJH in the same game. Success
   criterion: Beowulf's `Phi` at 50k GF gets closer to AIJH's with every iteration.
7. **`2_awr/train_awr.sh`**: iterate: generate Beowulf replays with the current model → datasets
   with metrics → AWR training → benchmark.
