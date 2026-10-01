# beowulf

Trains the ML parts of the **Beowulf** AI (`libs/s25main/ai/beowulf`): *what* to build next
(BuildOrder) and *where* (BuildLocation). Details for deep dives and agents: [`AGENTS.md`](AGENTS.md).

## Approach

| Step | Idea | Status |
| --- | --- | --- |
| `1_il/` Imitation Learning | Copy the rule-based AIJH from self-play replays | ✅ works end-to-end, ❌ 0/20 vs. AIJH, but economy close to AIJH until ~50k GF |
| `2_awr/` Advantage-Weighted Regression | Same training, but weight samples by game outcome | 📝 planned |
| `3_rl/` Reinforcement Learning | Fine-tune via self-play (PPO) beyond AIJH | 📝 planned |

Shared: `data/` (replays → datasets), `common/` (dataset, model, export), `analysis/` (benchmark,
hyperparameter sweep, debugging).

Scope for now: **one map (Bergruft, 1v1), objective conquer.** Scale up only once the pipeline
is reliable and measurable.

## Quick start (run from this directory)

```bash
cmake --build ../../build_Release --target beowulf-battle replay-sim
./data/generate_replays.py --count 100          # -> .tmp/replays/Bergruft_p2_gf500000_conquer_*.replay
./1_il/retrain.sh                               # datasets -> train both models -> install into engine
../../build_Release/bin/beowulf-battle --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \
    --ai beowulf --ai aijh --objective conquer --maxGF 50000
```

How strong is it? (Beowulf vs. AIJH, alternating seats, win rate + mean end stats)

```bash
./analysis/benchmark.py --count 20 --max-gf 200000 --out-dir .tmp/benchmarks/<name>
```

Which hyperparameters? (trains a grid in parallel, ranks by validation, prints benchmark commands)

```bash
./analysis/sweep.py buildorder --data-dir .tmp/build_order_dataset --name <name> \
    --hidden "128 128" "256 256" --lr 1e-3 3e-4
```

Why did the model decide X?

```bash
./analysis/sensitivity_analysis.py buildorder --model .tmp/out/buildorder_model \
    --dataset .tmp/build_order_dataset/<replay>.npz --sample 0
```

## Finding performance bottlenecks with `perf`

See [`performance-improvement.md`](performance-improvement.md) for concrete findings from
past profiling runs and a prioritized improvement plan — this chapter only covers *how*
to reproduce a profile.

`replay-sim` and `beowulf-battle` are headless CLI binaries, which makes them easy to profile with
Linux `perf` — no GUI/audio overhead to filter out. Always profile `build_Release`
(`CMAKE_BUILD_TYPE=RelWithDebInfo`): it's optimized like a real run but keeps debug symbols, so
`perf` can resolve function names. The plain `build/` dir also has `RTTR_Assert` checks active,
which skews timings.

```bash
cmake --build ../../build_Release --target replay-sim   # or beowulf-battle
```

### Quick hotspot list

```bash
cd ../../build_Release/bin
perf record -g -o /tmp/perf.data -- \
    ./replay-sim --replay ../../extras/beowulf/.tmp/replays/Bergruft_p2_gf500000_conquer_0000.replay
perf report -i /tmp/perf.data --stdio -g none --percent-limit 1 | head -30
```

Example output (from a real `replay-sim` run), sorted by self time — this is what "extract
observations from a replay is slow" actually looks like at the function level:

```
6.64%  replay-sim  [.] beowulf::RoadBuilder::IsRoadPossible(Point<unsigned short> const&, Direction) const
6.33%  replay-sim  [.] GameWorldBase::IsRoadAvailable(bool, Point<unsigned short>) const
5.45%  replay-sim  [.] RoadPathFinder::FindPathImpl<...>(...)
4.00%  replay-sim  [.] World::GetNO(Point<unsigned short>) const
3.77%  replay-sim  [.] beowulf::FindPath<...>(...)
3.69%  replay-sim  [.] BQCalculator::operator()<...>(...)
2.76%  replay-sim  [.] beowulf::GameObserver::FillPlayerTerritory(beowulf::Observation&) const
```
(`RoadBuilder`/road-pathfinding and building-quality calculation dominate — expected, since
`GameObserver::BuildLocations` calls them for every build-location candidate.)

### Call graph / who calls the hot function

```bash
perf report -i /tmp/perf.data --stdio --percent-limit 1   # tree view with callers, as printed above
```

If the default (frame-pointer based) call graph shows a lot of unresolved `[unknown]` frames,
re-record with DWARF-based unwinding (slower to record, much more reliable with inlined/optimized
code):

```bash
perf record -g --call-graph dwarf -o /tmp/perf.data -- ./replay-sim --replay <file>.replay
```

### `beowulf-battle` (interactive AI-vs-AI games instead of replay extraction)

```bash
perf record -g -o /tmp/perf_battle.data -- \
    ./beowulf-battle --map "<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd" \
    --ai beowulf --ai aijh --objective conquer --maxGF 20000
perf report -i /tmp/perf_battle.data --stdio -g none --percent-limit 1 | head -30
```

### Coarse counters (no symbols needed)

For a quick sanity check before diving into `perf record` (e.g. "did my change actually reduce
CPU time, or context-switch/page-fault overhead instead"):

```bash
perf stat -e task-clock,context-switches,page-faults,cycles,instructions -- \
    ./replay-sim --replay <file>.replay
```

### Flamegraph (visual, easier to scan than the text tree)

```bash
git clone --depth 1 https://github.com/brendangregg/FlameGraph /tmp/FlameGraph
perf script -i /tmp/perf.data | /tmp/FlameGraph/stackcollapse-perf.pl | /tmp/FlameGraph/flamegraph.pl \
    > /tmp/replay-sim-profile.svg
```

Notes:
- `perf` needs either root or `/proc/sys/kernel/perf_event_paranoid <= 1` (some sandboxes set it to
  `-1`, fully open; a locked-down machine may need `sudo sysctl kernel.perf_event_paranoid=1`).
- Profile a replay/map that's representative of what's slow (e.g. late-game with many buildings),
  not just `testreplay.replay` — early-game GFs are cheap and dilute the hotspot percentages.

## Known issues / next

Details and numbers: [`AGENTS.md` → Status & open items](AGENTS.md#status--open-items).

- Beowulf keeps up with AIJH until ~20k GF, then expands too slowly (few military buildings and
  storehouses) — likely because it places at most one building per decision interval.
- No attack logic yet, so it can't win by conquest.
- Next: build rate, then AWR (`2_awr/README.md`).
