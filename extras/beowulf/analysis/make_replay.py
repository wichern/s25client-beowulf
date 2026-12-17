#!/usr/bin/env python3
"""Recreate a game of a frozen-protocol benchmark with a replay, for watching it in the game client.

Benchmark games are deterministic (fixed seeds), so instead of storing replays of every game, a game
is replayed on demand with the same arguments plus --replay:

    ./analysis/make_replay.py --variant v4_beowulf --map Suempfe --game 5 --name first-win \\
        --note "Beowulf conquers AIJH's HQ at ~70k GF"
    ./analysis/make_replay.py --variant v4_beowulf --best          # biggest Beowulf lead of the variant

Writes .tmp/noteworthy/<date>-<name>/{game.replay, result.json, NOTES.md} and prints the one-line
command to watch it (tools/view_replay.sh). It checks that the recreated game ends exactly like the
benchmark game (same GF, land and winner), i.e. that the replay shows the game that was measured.
The binary must be the one the benchmark ran with (same commit and models).
"""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from datetime import date
from pathlib import Path

BEOWULF_DIR = Path(__file__).resolve().parents[1]
TMP = BEOWULF_DIR / ".tmp"


# Benchmarks that recorded "bundled" without the model's hash ran with supply v3, bundled in this commit.
SUPPLY_V3_COMMIT = "56f19f1a1"
SUPPLY_MODEL_GIT_PATH = "libs/s25main/ai/beowulf/supply_model.bin"


def bundled_supply_model(sha):
    """The supply model a benchmark ran with as "bundled": None (no flag) if it is the current bundled
    file, else that version extracted from git into .tmp/bundled_models/."""
    import hashlib
    import subprocess
    repo = BEOWULF_DIR.parents[1]
    current = repo / SUPPLY_MODEL_GIT_PATH
    digest = lambda data: hashlib.sha256(data).hexdigest()[:16]
    if sha is not None and current.exists() and digest(current.read_bytes()) == sha:
        return None
    commits = [SUPPLY_V3_COMMIT] if sha is None else subprocess.run(
        ["git", "-C", str(repo), "log", "--format=%h", "--", SUPPLY_MODEL_GIT_PATH],
        capture_output=True, text=True, check=True).stdout.split()
    for commit in commits:
        data = subprocess.run(["git", "-C", str(repo), "show", f"{commit}:{SUPPLY_MODEL_GIT_PATH}"],
                              capture_output=True, check=True).stdout
        if sha is None or digest(data) == sha:
            out = TMP / "bundled_models" / f"supply_model_{digest(data)}.bin"
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_bytes(data)
            return str(out)
    raise SystemExit(f"error: bundled supply model {sha} not found in the git history of {SUPPLY_MODEL_GIT_PATH}")


def load_games(map_dir: Path):
    for p in sorted(map_dir.glob("*-vs-*.json")):
        try:
            g = json.loads(p.read_text())
        except ValueError:
            continue
        if "players" in g:
            yield p, g


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--variant", required=True, help="frozen-protocol variant (.tmp/eval/<variant>)")
    ap.add_argument("--map", help="map name as in .tmp/eval/<variant>/<map>")
    ap.add_argument("--game", type=int, help="game index within the map (the NNNN in the file name)")
    ap.add_argument("--best", action="store_true", help="pick the game with the biggest land lead of AI A")
    ap.add_argument("--name", default=None, help="entry name (default: <variant>-<map>-<game>)")
    ap.add_argument("--note", default="", help="why the game is noteworthy (goes into NOTES.md)")
    args = ap.parse_args()

    vdir = TMP / "eval" / args.variant
    candidates = []
    for mdir in sorted(d for d in vdir.iterdir() if d.is_dir()):
        if args.map and mdir.name != args.map:
            continue
        bargs = json.loads((mdir / "benchmark_args.json").read_text())
        for path, g in load_games(mdir):
            idx = int(path.stem.split("_")[-2])
            if args.game is not None and idx != args.game:
                continue
            candidates.append((mdir, bargs, path, g, idx))
    if not candidates:
        sys.exit("no matching game")
    if args.best:
        def lead(c):
            _, bargs, _, g, idx = c
            a = next(p for p in g["players"] if p["ai"] == bargs["ai_a"] or (bargs["ai_a"] == bargs["ai_b"] and p["id"] == idx % 2))
            b = next(p for p in g["players"] if p["id"] != a["id"])
            return (g.get("finished") and g.get("winner") == a["id"], a["stats"]["country"] / max(b["stats"]["country"], 1))
        candidates.sort(key=lead, reverse=True)
    mdir, bargs, path, game, idx = candidates[0]

    # Same command as benchmark.py's play() for this game, plus --replay.
    seats = [bargs["ai_a"], bargs["ai_b"]] if idx % 2 == 0 else [bargs["ai_b"], bargs["ai_a"]]
    seed = bargs["seed_start"] + idx
    name = args.name or f"{args.variant}-{mdir.name}-{idx:04d}"
    out = TMP / "noteworthy" / f"{date.today():%Y%m%d}-{name}"
    out.mkdir(parents=True, exist_ok=True)
    battle = Path(bargs.get("beowulf_battle") or BEOWULF_DIR / "../../build_Release/bin/beowulf-battle").resolve()
    cmd = [str(battle), "--map", bargs["map"], "--objective", bargs["objective"], "--maxGF", str(bargs["max_gf"]),
           "--result-json", str(out / "result.json"), "--random_init", str(seed), "--random_ai_init", str(seed),
           "--replay", str(out / "game.replay")]
    for ai in seats:
        cmd += ["--ai", ai]
    flag_args = {"beowulf_temperature": "--beowulf-temperature", "beowulf_decision_interval": "--beowulf-decision-interval",
                 "beowulf_buildorder": "--beowulf-buildorder", "beowulf_buildlocation": "--beowulf-buildlocation",
                 "beowulf_buildlocation_scope": "--beowulf-buildlocation-scope",
                 "beowulf_token_cooldown": "--beowulf-token-cooldown",
                 "beowulf_feasibility_check": "--beowulf-feasibility-check",
                 "beowulf_nocandidate_fallback": "--beowulf-nocandidate-fallback",
                 "beowulf_expansion_guard": "--beowulf-expansion-guard", "beowulf_supply_guard": "--beowulf-supply-guard",
                 "beowulf_buildorder_model": "--beowulf-buildorder-model",
                 "beowulf_buildlocation_model": "--beowulf-buildlocation-model",
                 "beowulf_supply_model": "--beowulf-supply-model",
                 "beowulf_attack_model": "--beowulf-attack-model",
                 "beowulf_early_military_mask": "--beowulf-early-military-mask",
                 "beowulf_warehouse_attack_check": "--beowulf-warehouse-attack-check",
                 "beowulf_usable_land_gain": "--beowulf-usable-land-gain",
                 "beowulf_max_open_sites": "--beowulf-max-open-sites",
                 "beowulf_military_site_rule": "--beowulf-military-site-rule",
                 "beowulf_open_sites_exempt_military": "--beowulf-open-sites-exempt-military",
                 "beowulf_boards_per_extra_site": "--beowulf-boards-per-extra-site"}
    # The warehouse attack check is on by default since 2026-12-06; older benchmarks played without it.
    if bargs.get("beowulf_warehouse_attack_check") in (None, "None"):
        bargs = dict(bargs, beowulf_warehouse_attack_check="off")
    # The usable-land gain feature (no water) exists since 2026-12-07 (default off); older benchmarks: off.
    if bargs.get("beowulf_usable_land_gain") in (None, "None"):
        bargs = dict(bargs, beowulf_usable_land_gain="off")
    if bargs.get("beowulf_unified_construction"):
        cmd.append("--beowulf-unified-construction")
        bargs = dict(bargs, beowulf_supply_model=None)
    else:
        # Older benchmarks used the split policies unless explicitly marked unified.
        cmd.append("--beowulf-split-construction")
        if bargs.get("beowulf_supply_model") in (None, "None"):
            bargs = dict(bargs, beowulf_supply_model="off")
        elif bargs.get("beowulf_supply_model") == "bundled":
            bargs = dict(bargs, beowulf_supply_model=bundled_supply_model(bargs.get("bundled_supply_model_sha")))
    for key, flag in flag_args.items():
        if bargs.get(key) not in (None, "None"):
            cmd += [flag, str(bargs[key])]
    if bargs.get("stats_interval"):
        cmd += ["--stats-interval", str(bargs["stats_interval"])]
    subprocess.run(cmd, cwd=battle.parent, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)

    new = json.loads((out / "result.json").read_text())
    same = (new["gf"] == game["gf"] and new.get("winner") == game.get("winner")
            and [p["stats"]["country"] for p in new["players"]] == [p["stats"]["country"] for p in game["players"]])

    players = "\n".join(f"- Player {p['id']}: **{p['ai']}**, land at the end "
                        f"{p['stats']['country']}, military {p['stats']['military']}" for p in new["players"])
    outcome = (f"player {new['winner']} won at GF {new['gf']}" if new.get("finished")
               else f"time limit at GF {new['gf']}, player {new.get('leader')} leads on land")
    (out / "NOTES.md").write_text(
        f"# {name}\n\n{args.note or '(no note)'}\n\n"
        f"Variant `{args.variant}`, map {mdir.name}, game {idx}, seed {seed}: {outcome}.\n\n## Players\n\n{players}\n\n"
        f"## Reproduction\n\n```\n{' '.join(cmd)}\n```\n\n"
        f"Identical to the benchmark game: {same}. In the replay the players are named \"Beowulf N\" / \"AIJH N\"\n"
        f"(N = player id).\n")
    print(f"{out}\n  {outcome}; identical to the benchmark game: {same}")
    print(f"  watch: {BEOWULF_DIR / 'tools/view_replay.sh'} {out.name}")
    return 0 if same else 1


if __name__ == "__main__":
    sys.exit(main())
