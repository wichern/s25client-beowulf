# Beowulf: attempts, findings and backlog (overview)

Condensed state as of 2026-12-08. The full chronological log with all numbers is
[`PROGRESS.md`](PROGRESS.md); the machine-readable plan and ranked backlog are in
[`progress.json`](progress.json) (dashboard: `jobs.py serve` → http://localhost:8765).

The later unified-construction and WIRLAND experiments are recorded in
[WIRLAND_FINDINGS.md](WIRLAND_FINDINGS.md).

## Goal and how it is measured

- **Goal:** an AI whose decisions are learned (ML is the core), that beats AIJH and that is mergeable
  upstream. End goal after that: fair play (only information a human has: fog of war, geologists).
- **Principle:** rules only *mask* (forbid nonsense), the network *chooses* among allowed actions.
- **Frozen protocol** (`analysis/eval_protocol.sh`, pooled with `analysis/eval_batch.sh`), always both seats:
  - *100k train:* 6 training maps, 24 games each, 100k GF; *100k held-out:* Eigen2, Suempfe.
  - *400k:* 8 games per map at 400k GF, three seed sets (192 games).
  - *small:* the four smallest 2-player land maps (TueranTuer, Iceland1, ZIMA, Feuertaufe), 192 games.
  - Score = win, or land lead at timeout. Target: held-out score > 0.5 with the 95 % CI above 0.5,
    and land ratio > 1. Installable changes are checked on two seed sets (noise ±0.1 held-out).

## Architecture today

Beowulf is its own lobby AI, built on AIJH (`beowulf::Beowulf : AIJH::AIPlayerJH`). AIJH's decision
points are virtual hooks; AIJH itself plays bit-identical (`analysis/check_aijh_identity.py`).

| Decision | Learned model | Status |
| --- | --- | --- |
| What to build (BuildOrder) | MLP over global features (V7), build tokens | bundled (`ppof7mil` it 60) |
| Where to build (BuildLocation) | permutation-invariant candidate scorer (V6) | bundled (`ppof7mil` it 60) |
| Missing supply chain building (Supply) | BuildOrder format, every 250 GF, replaces SupplyGuard/ExpansionGuard | bundled (supply v4) |
| Attack: which target or wait (ModelAttack) | candidate scorer, wait + up to 63 targets | optional (`--beowulf-attack-model`), equals the rule |
| Roads, economy settings, demolition, soldier count | AIJH's rules | not learned |

Masks on by default: expired-token cooldown (1000 GF), no watchtower/fortress before the first
military building, no attack on an occupied warehouse with less strength. Optional: site cap
(`--beowulf-max-open-sites`).

## Result path (key numbers)

| Stage | Model / change | 100k train | 100k held-out | 400k | small |
| --- | --- | --- | --- | --- | --- |
| Baseline | AIJH mirror (fairness check) | 0.49 | 0.52 | | 0.48 |
| Baseline | old `awr_v3`, guards off | 0.10 | 0.29 | | |
| Built on AIJH + bl_v4 | location features fixed | 0.32 | 0.40 | | |
| IL labels fixed | bo_v5 + cooldown | 0.32 | 0.44 | 0.30 | |
| First PPO gains | ppomm_i60 (6 maps) | 0.48 | 0.50 | 0.34 | |
| Relative military reward | ppof7mil it 60 | 0.49 | 0.47 | 0.31 | |
| Learned supply decision | supply v4 (**bundled default**) | 0.51 | **0.69** | 0.44 | 0.22 |
| Warehouse attack check | default on | 0.51 | 0.69 | 0.44 | 0.39 |
| Score-like PPO reward | land3ns it 60 | **0.60** | 0.68 | 0.43 | **0.44** |
| Site cap 6 (base for attack work) | land3ns + cap 6 | **0.63** | 0.62 | **0.57** | 0.36 |
| Learned attacks (IL) | + atk il1 | 0.63 | 0.62 | 0.52 | 0.35 |

So at 100k GF Beowulf is at least on par with AIJH (held-out 0.69 is the first CI above 0.5);
long games only reach parity with the site cap, and small maps remain the weak spot.

## What worked

1. **Fixing data and features beat every rule tweak.** Candidate filtering before the 1024 cap, the
   location feature bugs (quarry, fishery, granite), and BuildOrder labels from *accepted* build
   orders only (40 % of AIJH's orders are rejected military attempts) made the largest offline gains.
2. **Building Beowulf on AIJH's infrastructure** instead of its own roads/economy/attacks: the own
   infrastructure cost as much land as both models together.
3. **Replacing forcing rules by learned decisions:** the SupplyGuard imitated by DAgger (supply v2–v4)
   as an *extra* decision beside BuildOrder; the beer chain is the reason long games were lost.
4. **PPO only works when training matches deployment:** low-temperature factorized sampling
   (`--policy-temperature 0.3`), frozen build probability, 160 episodes per iteration, λ 0.998, and
   a reward close to the score (timeout land lead, no Φ shaping) → land3ns, the first PPO gain on the
   protocol.
5. **Rules as masks:** warehouse attack check (small maps 0.22 → 0.39), site cap 6 (400k 0.43 → 0.57).
6. **Infrastructure:** resumable jobs (`jobs/jobs.py`), pooled evaluation (4–5× faster), dashboard,
   noteworthy replays convertible for the upstream nightly.

## What did not work (and why)

| Attempt | Outcome | Lesson |
| --- | --- | --- |
| SupplyGuard/ExpansionGuard as forcing rules (run3) | worse than off at 100k | forcing builds costs land; later useful as teacher/extra decision |
| Refund, feasibility check, no-candidate fallback, type embedding | within noise or worse | tweaks around the models don't move the ~0.8 land plateau |
| AWR on AIJH data / own exploration games | noise / mixed | offline methods plateau at AIJH's level |
| PPO with Φ shaping (v1, run2, 250k, ppo-supply, 400k) | drifts or degrades | shaped Φ ≠ score; sampled policy ≠ deployed policy; build-vs-noOp signal at t ≈ 1 |
| Teacher PPO (guard as expert inside the type decision) | collapse (no-pass or no expansion) | the chain must be an extra decision, not pushed into the type choice |
| Feature sets V7 (placement), V8 (free military spots) | better imitation, not better play | imitation accuracy is not playing strength |
| Usable-land feature (no water) on existing models | −0.06 to −0.16 | needs IL data regenerated with the feature; water is not a scoring trick in aggregate |
| Human replays from GitHub issues | ~180 usable decisions | bug-report replays, wrong versions; own recorded games needed |
| Site cap variants (military exempt, board-dependent) | exempt = disaster; board cap in between | the cap works *because* it limits military sites; it shifts strength small → long |
| Attack PPO (atk1 terminal reward, atk2 dense relative shaping) | runtime argmax unchanged | with "target X with all soldiers, or wait", AIJH's rule is a local optimum |

## Open problems

- **Long games and small maps** pull in opposite directions (site cap).
- **PPO overfits the 6 training maps** and the gains are fragile; checkpoints must be selected on held-out maps.
- **No new tactics yet:** all learned decisions so far reproduce or refine AIJH's behaviour.
- Bergruft remains the weakest protocol map; Feuertaufe/ZIMA lose to early military pressure.

## Ranked backlog (from `progress.json`)

1. **Learned attacks, stage 3 (in progress):** richer action space — soldier count (e.g. 25/50/100 %,
   keep defenders), troop concentration/timing, target value by land/economy — then PPO again.
2. **Water counts as land:** regenerate IL data with usable-land feature, retrain BL, PPO with usable reward.
3. **Early demolitions:** road reachability and resource amount as candidate masks; fewer inland military buildings.
4. **PPO land3ns recipe on 200k/400k games**, held-out checkpoint selection, then decide installation.
5. **Self-play league** (older Beowulf versions + AIJH) and strategy fingerprints on the dashboard.
6. **Spatial input** (map patches, CNN/attention) and larger networks.
7. **Human style prior:** own 1v1 games vs. AIJH Hard as IL data, then RL with a KL to it.
8. **Fair information (required, later):** features only from what the player saw; scouting and geologists as decisions.
9. **Phase 5:** coin distribution, economy settings as learned decisions; ant colony optimization for roads.

Further open items, lower priority:
- Small maps part 2 (Feuertaufe/ZIMA): no free military spot left; type-first token flow vs. AIJH's spot-first choice.
- Inland military buildings: troop limits instead of AIJH's road cutting, later a learned garrison decision.
- Per-map weakness (Bergruft, Yy); candidate coverage of the 1024 cap; placement frame spikes (partly done).
- Engine crash: `GameObject` destroyed while in the kill list (seen once, not reproducible since the rebase).
- Models loaded from installed game data, versioned, with fallback; remove Beowulf's old infrastructure code.
- Multi-map generalization including sea maps (seafaring).
- Upstream topics: Lua `SetAI`, network compatibility of the new AI type, optional tools build, history cleanup.
- PPO rollouts: don't wait for the slowest game.

Done: site budget (cap 6 chosen as base for the attack work, not installed as default), and the PPO
diagnosis items (audit, deployed-policy sampling, lean workers, score-like reward).
User action pending: click through the lobby once (AIJH Hard → Beowulf → Dummy) and start a game.
Mergeability: no upstream PR yet by decision; branch is local-commit only until a push is requested.
