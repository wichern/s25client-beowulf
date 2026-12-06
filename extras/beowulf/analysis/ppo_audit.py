#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy>=1.23",
#     "torch>=2.0",
# ]
# ///
"""Audit of PPO's credit assignment: does the advantage of a decision point the right way?

    ./analysis/ppo_audit.py collect --out-dir DIR [train_ppo.py arguments ...]
    ./analysis/ppo_audit.py analyze --out-dir DIR [--hidden-value 256 256] [--device cuda]

`collect` plays `--episodes-per-iter` training episodes (sampling mode, like one PPO iteration) with the
--init-* policies and stores every decision compactly (value input, action, GF, shaped reward, ...) as
DIR/episodes/<seed>.npz. Resumable (existing episodes are skipped).

`analyze` splits the episodes in half by seed. On half A it fits two value nets: "ppo" like train_ppo.py
(value warm-up iterations on GAE(lambda) targets) and "mc" on Monte-Carlo returns (lambda = 1, unbiased
target for V^pi). On half B it computes the advantages for several lambdas and reports for BuildOrder
steps the mean (normalized) advantage of build vs. noOp, paired within (episode, GF window) so the common
episode outcome cancels, with its standard error across episodes. With lambda = 1 the advantage is an
unbiased estimate of Q(s, a) - V(s) (for any baseline); a different sign at lambda < 1 means the
truncated credit assignment (value bootstrap) pushes the policy the wrong way.
"""
from __future__ import annotations

import argparse
import json
import os
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))


def collect(out_dir: Path, rest: list) -> None:
    import torch
    sys.argv = ["train_ppo.py"] + rest
    import train_ppo as tp
    from common.ppo import (LAYOUT, NUM_BUILDORDER_CLASSES, RolloutPool, build_networks, export_policy_files,
                            layout_from_models, set_layout)
    from common.export import load_buildorder_model, load_model
    from common.returns import AWRConfig, fit_normalization, metric_weight_vector, parse_metric_weights
    from common.dataset import discover_npz
    args = tp.parse_args()
    ep_dir = out_dir / "episodes"
    ep_dir.mkdir(parents=True, exist_ok=True)
    norm_stats = fit_normalization(discover_npz(args.norm_data_dir))
    weight_vec = metric_weight_vector(AWRConfig(metric_weights=parse_metric_weights(args.metric_weights)))
    set_layout(**layout_from_models(args.init_buildorder, args.init_buildlocation))
    bo_net, bl_net, _ = build_networks(args.hidden_bo, args.hidden_bl, args.hidden_value)
    load_buildorder_model(bo_net, args.init_buildorder, LAYOUT.bo_global, NUM_BUILDORDER_CLASSES)
    load_model(bl_net, args.init_buildlocation, LAYOUT.bl_global, LAYOUT.cand)
    files = export_policy_files(str(out_dir / "policy"), bo_net, bl_net)
    with open(out_dir / "config.json", "w") as f:
        json.dump({**vars(args), "layout": LAYOUT.as_dict()}, f, indent=2)
    tasks = []
    for ep in range(args.episodes_per_iter):
        seed = args.seed * 1_000_000 + ep
        if (ep_dir / f"{seed}.npz").exists():
            continue
        t = tp.make_task(args, {"files": files}, norm_stats, weight_vec, seed, ep, tp.train_map(args, ep))
        tasks.append(t)
    print(f"{len(tasks)} episodes to play", flush=True)
    pool = RolloutPool(args.workers, args.build_dir, str(out_dir / "crashed_episodes.txt"))
    # In chunks, so a stop loses at most one chunk.
    index_of = {t["seed"]: t["episode_index"] for t in tasks}
    for start in range(0, len(tasks), args.workers):
        chunk = tasks[start:start + args.workers]
        for e in pool.run(chunk):
            save_episode(ep_dir / f"{e.seed}.npz", e, index_of.get(e.seed, -1))
        print(f"  {min(start + args.workers, len(tasks))}/{len(tasks)} episodes", flush=True)
    pool.close()


def save_episode(path: Path, e, ep_index: int) -> None:
    s = e.steps
    tmp = path.with_suffix(".tmp.npz")
    np.savez_compressed(
        tmp,
        kind=np.array([x.kind for x in s], np.int8),
        action=np.array([x.action for x in s], np.int16),
        gf=np.array([x.gf for x in s], np.int32),
        next_gf=np.array([x.next_gf for x in s], np.int32),
        reward=np.array([x.reward for x in s], np.float32),
        discount=np.array([x.discount for x in s], np.float32),
        logp=np.array([x.logp for x in s], np.float32),
        value_ctx=np.array([x.value_ctx for x in s], np.int16),
        value_global=np.stack([x.value_global for x in s]).astype(np.float16),
        bootstrap_global=(e.bootstrap_global.astype(np.float32) if e.bootstrap_global is not None
                          else np.zeros(0, np.float32)),
        won=np.array(e.won), lost=np.array(e.terminated and not e.won), map=np.array(e.map_path),
        seat=np.array(e.ppo_player_id), ep_index=np.array(ep_index))
    os.replace(tmp, path)


# --- analyze ------------------------------------------------------------------------------------

def load_episodes(ep_dir: Path) -> list:
    eps = []
    for p in sorted(ep_dir.glob("*.npz")):
        if p.name.endswith(".tmp.npz"):
            continue
        with np.load(p) as d:
            e = {k: d[k] for k in d.files}
        e["seed"] = int(p.stem)
        eps.append(e)
    return eps


def gae(rew, val, disc, lams, boot):
    t = len(rew)
    adv = np.zeros(t, np.float64)
    nxt, g = boot, 0.0
    for i in range(t - 1, -1, -1):
        g = rew[i] + disc[i] * nxt - val[i] + disc[i] * lams[i] * g
        adv[i] = g
        nxt = val[i]
    return adv


def lam_factors(e, lam):
    return lam ** ((e["next_gf"] - e["gf"]) / 50.0)


def analyze(out_dir: Path, hidden: list, device: str, warmup_iters: int, epochs: int, ppo_lambda: float,
            lambdas: list, window_gf: int) -> None:
    import torch
    from common.ppo import NUM_BUILDORDER_CLASSES, VALUE_CONTEXT_DIM, value_forward
    from common.value_model import ValueMLP
    noop = NUM_BUILDORDER_CLASSES - 1
    eps = load_episodes(out_dir / "episodes")
    if len(eps) < 4:
        raise SystemExit("not enough episodes")
    rng = np.random.default_rng(0)
    order = rng.permutation(len(eps))
    half_a = [eps[i] for i in order[: len(eps) // 2]]
    half_b = [eps[i] for i in order[len(eps) // 2:]]
    dim = half_a[0]["value_global"].shape[1]
    dev = torch.device(device)

    def inputs(e):
        g = torch.from_numpy(e["value_global"].astype(np.float32))
        ctx = torch.zeros((len(g), VALUE_CONTEXT_DIM))
        c = e["value_ctx"].astype(np.int64)
        ctx[torch.arange(len(g)), torch.from_numpy(np.where(c < 0, 0, c + 1))] = 1.0
        return g, ctx

    def predict(net, e):
        with torch.no_grad():
            g, ctx = inputs(e)
            v = value_forward(net, g.to(dev), ctx.to(dev)).cpu().numpy().astype(np.float64)
            boot = 0.0
            if e["bootstrap_global"].size:
                bg = torch.from_numpy(e["bootstrap_global"]).unsqueeze(0).to(dev)
                bc = torch.zeros((1, VALUE_CONTEXT_DIM), device=dev)
                bc[0, 0] = 1.0
                boot = float(value_forward(net, bg, bc).item())
        return v, boot

    def fit(net, targets_fn, n_epochs):
        opt = torch.optim.Adam(net.parameters(), lr=3e-4)
        g_all, c_all, t_all = [], [], []
        for e in half_a:
            g, c = inputs(e)
            g_all.append(g)
            c_all.append(c)
            t_all.append(torch.from_numpy(targets_fn(e).astype(np.float32)))
        g_all, c_all, t_all = torch.cat(g_all), torch.cat(c_all), torch.cat(t_all)
        n = len(t_all)
        for _ in range(n_epochs):
            perm = torch.randperm(n)
            for s in range(0, n, 2048):
                idx = perm[s:s + 2048]
                pred = value_forward(net, g_all[idx].to(dev), c_all[idx].to(dev))
                loss = torch.nn.functional.mse_loss(pred, t_all[idx].to(dev))
                opt.zero_grad()
                loss.backward()
                torch.nn.utils.clip_grad_norm_(net.parameters(), 0.5)
                opt.step()
        return float(loss.item())

    def mc_returns(e):
        return gae(e["reward"].astype(np.float64), np.zeros(len(e["reward"])), e["discount"].astype(np.float64),
                   np.ones(len(e["reward"])), 0.0)

    torch.manual_seed(0)
    nets = {}
    mc_net = ValueMLP(dim, VALUE_CONTEXT_DIM, hidden).to(dev)
    print(f"fit mc value: loss {fit(mc_net, mc_returns, 3 * epochs):.3f}", flush=True)
    nets["mc"] = mc_net
    ppo_net = ValueMLP(dim, VALUE_CONTEXT_DIM, hidden).to(dev)
    for it in range(warmup_iters):
        def targets(e, net=ppo_net):
            v, boot = predict(net, e)
            return gae(e["reward"].astype(np.float64), v, e["discount"].astype(np.float64),
                       lam_factors(e, ppo_lambda), boot) + v
        print(f"fit ppo value, iteration {it + 1}: loss {fit(ppo_net, targets, epochs):.3f}", flush=True)
    nets["ppo"] = ppo_net

    print(f"\n{len(half_a)} episodes for fitting, {len(half_b)} for the audit "
          f"({sum(len(e['kind']) for e in half_b)} decisions)")
    kinds = half_b[0]["kind"]
    print("Advantage of BuildOrder build vs. noOp, paired within (episode, %d-GF window); "
          "normalized by the advantage std of all steps (as in ppo_update). '+' = building is credited." % window_gf)
    print(f"{'value':6s} {'lambda':>7s} {'build-noOp':>11s} {'se':>6s} {'t':>6s} {'BL mean':>8s} "
          f"{'early':>7s} {'mid':>7s} {'late':>7s}  adv std")
    for name, net in nets.items():
        pred = [predict(net, e) for e in half_b]
        per_lambda = {}
        for lam in lambdas:
            advs = [gae(e["reward"].astype(np.float64), v, e["discount"].astype(np.float64),
                        lam_factors(e, lam) if lam < 1 else np.ones(len(v)), boot)
                    for e, (v, boot) in zip(half_b, pred)]
            std = np.concatenate(advs).std() + 1e-8
            per_ep, per_phase, bl = [], {0: [], 1: [], 2: []}, []
            for e, a in zip(half_b, advs):
                a = a / std
                bo = e["kind"] == 0
                build = bo & (e["action"] != noop)
                nop = bo & (e["action"] == noop)
                bl.append(a[e["kind"] == 1].mean() if (e["kind"] == 1).any() else 0.0)
                win = e["gf"] // window_gf
                diffs, weights, phase_d = [], [], {0: [], 1: [], 2: []}
                max_gf = max(1, int(e["gf"].max()))
                for w in np.unique(win):
                    m = win == w
                    nb, nn_ = (build & m).sum(), (nop & m).sum()
                    if nb and nn_:
                        d = a[build & m].mean() - a[nop & m].mean()
                        diffs.append(d)
                        weights.append(min(nb, nn_))
                        phase_d[min(2, int(3 * w * window_gf / max_gf))].append(d)
                if diffs:
                    per_ep.append(np.average(diffs, weights=weights))
                    for k in phase_d:
                        if phase_d[k]:
                            per_phase[k].append(np.mean(phase_d[k]))
            per_ep = np.array(per_ep)
            per_lambda[lam] = per_ep
            se = per_ep.std(ddof=1) / np.sqrt(len(per_ep))
            ph = [np.mean(per_phase[k]) if per_phase[k] else float("nan") for k in range(3)]
            print(f"{name:6s} {lam:7.4f} {per_ep.mean():+11.4f} {se:6.4f} {per_ep.mean() / se:+6.2f} "
                  f"{np.mean(bl):+8.4f} {ph[0]:+7.3f} {ph[1]:+7.3f} {ph[2]:+7.3f}  {std:.3f}")
        ref = max(per_lambda)
        for lam, d in per_lambda.items():
            if lam != ref and len(d) == len(per_lambda[ref]):
                diff = d - per_lambda[ref]
                print(f"{name:6s} lambda {lam} minus lambda {ref}: {diff.mean():+.4f} "
                      f"(t {diff.mean() / (diff.std(ddof=1) / np.sqrt(len(diff)) + 1e-12):+.2f}, paired by episode)")
        # Value context bias: V(s, type) - V(s, none) at BuildOrder build steps (the zero-GF BO -> BL step).
        gaps = []
        for e, (v, _) in zip(half_b, pred):
            idx = np.nonzero((e["kind"][:-1] == 0) & (e["kind"][1:] == 1))[0]
            gaps.append(v[idx + 1] - v[idx])
        gaps = np.concatenate(gaps) if gaps else np.zeros(1)
        print(f"{name:6s} V(s, type) - V(s, none) at build decisions: mean {gaps.mean():+.4f} "
              f"(std {gaps.std():.3f}, n {len(gaps)})")
    wins = sum(int(e["won"]) for e in eps)
    losses = sum(int(e["lost"]) for e in eps)
    print(f"\nall {len(eps)} episodes: W/L {wins}/{losses}, decisions per episode "
          f"{np.mean([len(e['kind']) for e in eps]):.0f}, noOp rate "
          f"{np.mean([((e['kind'] == 0) & (e['action'] == noop)).sum() / max(1, (e['kind'] == 0).sum()) for e in eps]):.3f}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["collect", "analyze"])
    ap.add_argument("--out-dir", type=Path, required=True)
    ap.add_argument("--hidden-value", type=int, nargs="+", default=[256, 256])
    ap.add_argument("--device", default="cuda")
    ap.add_argument("--warmup-iters", type=int, default=3)
    ap.add_argument("--epochs", type=int, default=4)
    ap.add_argument("--ppo-lambda", type=float, default=0.95)
    ap.add_argument("--lambdas", type=float, nargs="+", default=[0.95, 0.99, 0.998, 1.0])
    ap.add_argument("--window-gf", type=int, default=5000)
    args, rest = ap.parse_known_args()
    if args.command == "collect":
        collect(args.out_dir.resolve(), rest)
    else:
        if rest:
            ap.error(f"unknown arguments {rest}")
        analyze(args.out_dir.resolve(), args.hidden_value, args.device, args.warmup_iters, args.epochs,
                args.ppo_lambda, args.lambdas, args.window_gf)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
