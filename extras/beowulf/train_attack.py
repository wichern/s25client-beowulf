#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy>=1.23",
#     "torch>=2.0",
# ]
# ///
"""Train Beowulf's learned attack decision (beowulf::ModelAttack) by imitating AIJH's attack rule.

At AIJH's attack cadence Beowulf decides "attack which enemy building now, or wait?". The candidates are
"wait" plus every allowed target (rules only mask, see ModelAttack.h); the network is a CandidateScorer
(BuildLocation model format, no type embedding) over [BuildOrder global || target features].

Stage 1 (this script): play episodes with the given BuildOrder/BuildLocation/supply models (runtime
decoding) where the rule attacks, record every attack decision with the rule's label, and fit the scorer
to the rule's choice distribution: an unoccupied HQ/harbor if there is one, otherwise uniform over the
worthwhile targets (the rule picks one of them at random), "wait" if none is worthwhile. This gives an
initial policy that plays like AIJH; reinforcement learning on top of it is the next stage.

Resumable: episodes whose data file exists are skipped; the model is retrained from all data.

    ./train_attack.py --init-buildorder .tmp/ppo/land3ns/iter_0060/buildorder_model \\
        --init-buildlocation .tmp/ppo/land3ns/iter_0060/buildlocation_model --max-open-sites 6 \\
        --out-dir .tmp/attack/il1
"""
from __future__ import annotations

import argparse
import json
import multiprocessing as mp
import os
import sys
import time
from pathlib import Path

import numpy as np
import torch

SCRIPT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(SCRIPT_DIR))

from common.export import export_model  # noqa: E402
from common.model import CandidateScorer  # noqa: E402

DEFAULT_MAPS = ["<RTTR_RTTR>/MAPS/OTHER/Bergruft.swd", "<RTTR_RTTR>/MAPS/OTHER/Yy.swd",
                "<RTTR_RTTR>/MAPS/OTHER/DUELL.SWD", "<RTTR_RTTR>/MAPS/OTHER/EISBERGE.SWD",
                "<RTTR_RTTR>/MAPS/OTHER/Vulkan2.swd", "<RTTR_RTTR>/MAPS/OTHER/STEFFEN5.SWD"]
CANDIDATE_DIM = 20  # beowulf::ModelAttack::CandidateDim
MAX_CANDIDATES = 64  # wait + ModelAttack::MaxTargets
# Candidate feature indices (ModelAttack.cpp, candidateFeatures)
F_MILITARY, F_NO_DEFENDERS, F_WORTHWHILE = 1, 14, 17


def parse_args():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--init-buildorder", required=True, help="BuildOrder model prefix (played, not trained)")
    ap.add_argument("--init-buildlocation", required=True, help="BuildLocation model prefix (played, not trained)")
    ap.add_argument("--supply-model", default="../../libs/s25main/ai/beowulf/supply_model.bin",
                    help="Supply model (.bin), default: the bundled one")
    ap.add_argument("--max-open-sites", type=int, default=0, help="Beowulf's site budget (0 = off)")
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--map", nargs="+", default=DEFAULT_MAPS)
    ap.add_argument("--seeds", type=int, default=16, help="Seeds per map and seat (default: 16)")
    ap.add_argument("--seed-base", type=int, default=21000)
    ap.add_argument("--max-gf", type=int, default=200000)
    ap.add_argument("--workers", type=int, default=12)
    ap.add_argument("--hidden", type=int, nargs="+", default=[128, 128])
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--batch", type=int, default=256)
    ap.add_argument("--label-smoothing", type=float, default=0.0,
                    help="Mix this much of a uniform distribution over all candidates into the rule's choice "
                         "distribution, so the initial policy keeps exploring alternatives for RL (default: 0)")
    ap.add_argument("--data-dir", default=None, help="Reuse the episodes of another run (default: <out-dir>/data)")
    ap.add_argument("--val-fraction", type=float, default=0.15, help="Episodes held out for validation")
    ap.add_argument("--build-dir", default="../../build_Release")
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    args = ap.parse_args()
    resolve = lambda p: str((SCRIPT_DIR / p).resolve()) if not os.path.isabs(p) else p  # noqa: E731
    for name in ("init_buildorder", "init_buildlocation", "supply_model", "out_dir", "build_dir"):
        setattr(args, name, resolve(getattr(args, name)))
    return args


def _episode(task: dict) -> str:
    """Worker: play one episode with the rule attacking and save its attack decisions."""
    import common.rollout as ro
    s25py = ro.s25py if hasattr(ro, "s25py") else __import__("s25py")
    st = s25py.GameSettings()
    st.mapPath = task["map"]
    st.aiTypes = [s25py.AIType.Default, s25py.AIType.Default]
    st.ppoPlayerId = task["seat"]
    st.aiLevel = s25py.AILevel.Hard
    st.maxGameFrames = task["max_gf"]
    st.objective = s25py.GameObjective.TotalDomination
    st.randomSeed = task["seed"]
    st.saveReplay = False
    st.supplyModel = task["supply"]
    st.recordDecisions = True
    st.recordAttacks = True
    st.maxOpenSites = task["max_open_sites"]
    rec = ro._WORKER_ENV.run_episode(st, task["bo"], task["bl"], False)
    steps = [r for r in rec.steps if r.kind == 3]
    g = np.stack([np.asarray(r.global_, dtype=np.float32) for r in steps]) if steps else np.zeros((0, 1), np.float32)
    cand = np.zeros((len(steps), MAX_CANDIDATES, CANDIDATE_DIM), np.float32)
    ncand = np.zeros(len(steps), np.int32)
    for i, r in enumerate(steps):
        c = np.asarray(r.candidates, dtype=np.float32).reshape(r.numCandidates, r.candidateFeatureDim)
        cand[i, :len(c)] = c
        ncand[i] = len(c)
    tmp = task["out"] + ".tmp.npz"
    np.savez_compressed(tmp, global_=g, cand=cand, ncand=ncand,
                        label=np.asarray([r.teacher_action for r in steps], np.int32),
                        gf=np.asarray([r.gf for r in steps], np.int32),
                        won=rec.won, lost=rec.lost)
    os.replace(tmp, task["out"])
    return f"{os.path.basename(task['out'])}: {len(steps)} decisions, {int((ncand > 0).sum())} with targets"


def collect(args, data_dir: Path):
    import common.rollout as ro
    tasks = []
    for mi, map_path in enumerate(args.map):
        for seat in (0, 1):
            for s in range(args.seeds):
                out = data_dir / f"{Path(map_path).stem}_{seat}_{s:03d}.npz"
                if out.exists():
                    continue
                tasks.append(dict(map=map_path, seat=seat, seed=args.seed_base + 1000 * mi + s, max_gf=args.max_gf,
                                  supply=args.supply_model, max_open_sites=args.max_open_sites,
                                  bo=args.init_buildorder + ".bin", bl=args.init_buildlocation + ".bin",
                                  out=str(out)))
    if not tasks:
        return
    print(f"collecting {len(tasks)} episodes with {args.workers} workers", flush=True)
    ctx = mp.get_context("spawn")
    t0 = time.time()
    with ctx.Pool(args.workers, initializer=ro._worker_init, initargs=(args.build_dir,)) as pool:
        for i, msg in enumerate(pool.imap_unordered(_episode, tasks)):
            print(f"[{i + 1}/{len(tasks)}, {time.time() - t0:.0f}s] {msg}", flush=True)


def soft_targets(cand: np.ndarray, ncand: np.ndarray, label: np.ndarray, smoothing: float = 0.0) -> np.ndarray:
    """The rule's choice distribution per decision (see module docstring)."""
    t = np.zeros(cand.shape[:2], np.float32)
    for i in range(len(label)):
        if label[i] <= 0:
            t[i, 0] = 1.0
            continue
        c = cand[i, :ncand[i]]
        chosen = c[label[i]]
        if chosen[F_MILITARY] == 0 and chosen[F_NO_DEFENDERS] == 1:
            t[i, label[i]] = 1.0  # unoccupied HQ/harbor: always first
            continue
        worth = np.where(c[:, F_WORTHWHILE] > 0.5)[0]
        if len(worth) == 0:
            t[i, label[i]] = 1.0
        else:
            t[i, worth] = 1.0 / len(worth)
    if smoothing > 0:
        valid = np.arange(t.shape[1])[None, :] < ncand[:, None]
        t = (1 - smoothing) * t + smoothing * valid / ncand[:, None]
    return t


def load_data(files):
    parts = [np.load(f) for f in files]
    parts = [p for p in parts if len(p["label"])]
    g = np.concatenate([p["global_"] for p in parts])
    cand = np.concatenate([p["cand"] for p in parts])
    ncand = np.concatenate([p["ncand"] for p in parts])
    label = np.concatenate([p["label"] for p in parts])
    return g, cand, ncand, label


def train(args, data_dir: Path):
    files = sorted(data_dir.glob("*.npz"))
    rng = np.random.default_rng(7)
    order = rng.permutation(len(files))
    n_val = max(1, int(len(files) * args.val_fraction))
    val_files = [files[i] for i in order[:n_val]]
    train_files = [files[i] for i in order[n_val:]]
    g, cand, ncand, label = load_data(train_files)
    vg, vcand, vncand, vlabel = load_data(val_files)
    print(f"train {len(label)} decisions ({(label > 0).mean():.1%} attack), val {len(vlabel)}", flush=True)

    dev = torch.device(args.device)
    to = lambda a: torch.from_numpy(a).to(dev)  # noqa: E731
    G, C, T = to(g), to(cand), to(soft_targets(cand, ncand, label, args.label_smoothing).astype(np.float32))
    M = to(np.arange(MAX_CANDIDATES)[None, :] < ncand[:, None])
    VG, VC, VT = to(vg), to(vcand), to(soft_targets(vcand, vncand, vlabel))
    VM = to(np.arange(MAX_CANDIDATES)[None, :] < vncand[:, None])

    model = CandidateScorer(g.shape[1], CANDIDATE_DIM, hidden=args.hidden).to(dev)
    opt = torch.optim.Adam(model.parameters(), lr=args.lr)

    def loss_fn(gb, cb, mb, tb):
        logp = torch.log_softmax(model(gb, cb, mb), dim=-1).masked_fill(~mb, 0.0)
        return -(tb * logp).sum(-1).mean()

    def evaluate():
        model.eval()
        with torch.no_grad():
            scores = model(VG, VC, VM)
            loss = loss_fn(VG, VC, VM, VT).item()
            pick = scores.argmax(-1)
            rule_attacks = VT[:, 0] < 0.5
            entropy = torch.distributions.Categorical(logits=scores).entropy().mean().item()
            model_attacks = pick > 0
            agree = (rule_attacks == model_attacks).float().mean().item()
            # an attack the rule would also make (a target with positive rule probability)
            ok_target = (VT.gather(1, pick[:, None]).squeeze(1) > 0)[model_attacks].float().mean().item() \
                if model_attacks.any() else float("nan")
        model.train()
        return loss, agree, ok_target, entropy

    n = len(label)
    for epoch in range(args.epochs):
        perm = torch.randperm(n, device=dev)
        total = 0.0
        for i in range(0, n, args.batch):
            idx = perm[i:i + args.batch]
            loss = loss_fn(G[idx], C[idx], M[idx], T[idx])
            opt.zero_grad()
            loss.backward()
            opt.step()
            total += loss.item() * len(idx)
        vloss, agree, ok_target, entropy = evaluate()
        print(f"epoch {epoch + 1}: train {total / n:.4f} val {vloss:.4f} attack/wait agreement {agree:.3f} "
              f"target ok {ok_target:.3f} entropy {entropy:.3f}", flush=True)

    out = Path(args.out_dir) / "attack_model"
    bo_meta = json.load(open(args.init_buildorder + ".json"))
    export_model(model.cpu(), str(out), g.shape[1], CANDIDATE_DIM,
                 extra_meta={"kind": "attack", "trained_with": args.init_buildorder,
                             "val_attack_wait_agreement": agree, "val_target_ok": ok_target,
                             "label_smoothing": args.label_smoothing, "val_entropy": entropy},
                 feature_version=int(bo_meta.get("feature_version", 5)))
    print(f"exported {out}.bin", flush=True)


def main():
    args = parse_args()
    data_dir = Path(args.data_dir) if args.data_dir else Path(args.out_dir) / "data"
    data_dir.mkdir(parents=True, exist_ok=True)
    Path(args.out_dir).mkdir(parents=True, exist_ok=True)
    collect(args, data_dir)
    train(args, data_dir)


if __name__ == "__main__":
    main()
