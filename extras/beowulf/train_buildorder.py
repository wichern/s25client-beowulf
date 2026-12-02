#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy>=1.23",
#     "torch>=2.0",
#     "plotext>=5.2.8,<6",
# ]
# ///
"""Train the Beowulf build-order model (imitation learning): "what building type to build
next", given the current global/economy state.

Unlike the build-location model (see train_buildlocation.py, CandidateScorer) this is a plain multi-class
classifier over building types (BuildOrderClassifier), since there is no variable-length
candidate set to rank -- just a global state vector and one label per decision.

Current datasets have one sample per player and decision interval (every 50 GF, like Beowulf)
with an extra NoOp label ("built nothing"), so the model also learns *when* to build. Since
~85% of the samples are NoOp, plain top-1 is dominated by it; the script additionally reports
`bld1` (top-1 among building types on samples where something was built, comparable to older
runs) and the predicted vs. actual NoOp rate, and keeps the epoch with the best val loss.
"""
import argparse
import os
import random
import sys
from pathlib import Path

import numpy as np
import torch

# Scripts live in subfolders; make the shared `common` package importable when run directly.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from common.dataset import (BuildOrderDataset, discover_npz, read_buildorder_classes, read_buildorder_schema,
                            read_feature_version)
from common.export import export_buildorder_model, load_buildorder_model
from common.model import BuildOrderClassifier
from common.returns import add_awr_cli_args, awr_config_from_args, fit_normalization
from common import train_checkpoint

try:
    import plotext as tplt

    _HAVE_PLOTEXT = True
except ImportError:
    _HAVE_PLOTEXT = False


class LivePlot:
    """Live ASCII line charts (via `plotext`) of the most important training metrics, redrawn
    in place in the terminal once per epoch: cross-entropy loss (train vs val) and top-1/top-3
    accuracy (train vs val). No files are written; the last frame simply stays on screen.

    When stdout isn't a real terminal (e.g. output redirected to a log file), redrawing in place
    doesn't make sense, so only a single final chart is printed once training ends.
    """

    def __init__(self, enabled: bool):
        self.enabled = enabled and _HAVE_PLOTEXT
        self.isatty = sys.stdout.isatty()
        self._prev_lines = 0
        self.history = {k: [] for k in ("epoch", "train_loss", "val_loss", "train_top1", "val_top1",
                                         "train_top3", "val_top3")}
        if enabled and not _HAVE_PLOTEXT:
            print("note: live plot disabled (plotext not installed)")

    def _render(self) -> str:
        h = self.history
        width = max(40, min(100, tplt.tw() - 2))

        tplt.clear_figure()
        tplt.plotsize(width, 14)
        tplt.plot(h["epoch"], h["train_loss"], label="train", color="cyan")
        tplt.plot(h["epoch"], h["val_loss"], label="val", color="orange")
        tplt.title("loss")
        tplt.xlabel("epoch")
        loss_chart = tplt.build()
        loss_caption = ("  loss = cross-entropy loss L (Bishop, PRML eq. 4.108; lower is better); "
                         "epoch = one full pass over the training set")

        tplt.clear_figure()
        tplt.plotsize(width, 14)
        tplt.plot(h["epoch"], h["train_top1"], label="train top1", color="cyan")
        tplt.plot(h["epoch"], h["val_top1"], label="val top1", color="orange")
        tplt.plot(h["epoch"], h["train_top3"], label="train top3", color="cyan+", marker="dot")
        tplt.plot(h["epoch"], h["val_top3"], label="val top3", color="orange+", marker="dot")
        tplt.title("top-1 / top-3 accuracy")
        tplt.xlabel("epoch")
        acc_chart = tplt.build()
        acc_caption = ("  top1/top3 = Top-1 / Top-3 accuracy: fraction of decisions where the\n"
                        "  human/AIJH-chosen building type is the model's single highest-scored\n"
                        "  (top-1) or among its 3 highest-scored (top-3) types; train/val = computed\n"
                        "  on the training/validation split, see AGENTS.md")

        return loss_chart + "\n" + loss_caption + "\n\n" + acc_chart + "\n" + acc_caption

    def erase(self):
        """Clear the previously drawn chart (if any) so new scrolling log lines can be printed
        above where the (redrawn) chart will reappear."""
        if not self.enabled or not self.isatty or not self._prev_lines:
            return
        sys.stdout.write(f"\x1b[{self._prev_lines}A\x1b[J")
        sys.stdout.flush()
        self._prev_lines = 0

    def update(self, epoch, tr, va):
        h = self.history
        h["epoch"].append(epoch)
        h["train_loss"].append(tr[0])
        h["val_loss"].append(va[0])
        h["train_top1"].append(tr[1])
        h["val_top1"].append(va[1])
        h["train_top3"].append(tr[2])
        h["val_top3"].append(va[2])
        if not self.enabled or not self.isatty:
            return
        frame = self._render()
        sys.stdout.write(frame + "\n")
        sys.stdout.flush()
        self._prev_lines = frame.count("\n") + 1

    def close(self):
        if not self.enabled or self.history["epoch"] == []:
            return
        if not self.isatty:
            # Non-interactive output (e.g. redirected to a file): print one final, plain
            # (color-code-free) chart instead of redrawing every epoch.
            print(tplt.uncolorize(self._render()))


def set_seed(seed: int):
    random.seed(seed)
    np.random.seed(seed)
    torch.manual_seed(seed)


def split_files(paths, val_frac, seed):
    paths = list(paths)
    random.Random(seed).shuffle(paths)
    if len(paths) == 1:
        return paths, []  # single file -> sample-level split
    n_val = max(1, int(round(len(paths) * val_frac)))
    return paths[n_val:], paths[:n_val]


class TensorBatches:
    """Mini-batches straight from two in-memory tensors. A DataLoader with per-sample collate is
    far too slow for the millions of samples a NoOp dataset has."""

    def __init__(self, x: torch.Tensor, y: torch.Tensor, w: torch.Tensor, batch_size: int, shuffle: bool):
        self.x, self.y, self.w, self.batch_size, self.shuffle = x, y, w, batch_size, shuffle

    def __len__(self):
        return (len(self.y) + self.batch_size - 1) // self.batch_size

    def __iter__(self):
        idx = torch.randperm(len(self.y)) if self.shuffle else torch.arange(len(self.y))
        for start in range(0, len(idx), self.batch_size):
            b = idx[start:start + self.batch_size]
            yield {"global": self.x[b], "chosen": self.y[b], "weight": self.w[b]}


def build_loaders(args):
    awr_config = awr_config_from_args(args) if args.weight_by == "awr" else None
    norm_stats = fit_normalization(discover_npz(args.data_dir)) if awr_config else None

    train_files, val_files = split_files(discover_npz(args.data_dir), args.val_frac, args.seed)
    if val_files:
        train_ds = BuildOrderDataset(train_files, awr_config, norm_stats)
        val_ds = BuildOrderDataset(val_files, awr_config, norm_stats)
        xtr, ytr, wtr = train_ds.globals, train_ds.chosen, train_ds.weights
        xva, yva, wva = val_ds.globals, val_ds.chosen, val_ds.weights
    else:
        full = BuildOrderDataset(train_files, awr_config, norm_stats)  # single file -> sample-level split
        perm = np.random.default_rng(args.seed).permutation(len(full))
        n_val = max(1, int(round(len(full) * args.val_frac)))
        va_idx, tr_idx = perm[:n_val], perm[n_val:]
        xtr, ytr, wtr = full.globals[tr_idx], full.chosen[tr_idx], full.weights[tr_idx]
        xva, yva, wva = full.globals[va_idx], full.chosen[va_idx], full.weights[va_idx]
    print(f"samples: {len(ytr):,} train, {len(yva):,} val")
    if awr_config:
        print(f"AWR weights (train split): min {wtr.min():.3f} mean {wtr.mean():.3f} "
              f"max {wtr.max():.3f}, beta={getattr(train_ds if val_files else full, 'awr_beta', None):.4g}")
    train_loader = TensorBatches(torch.from_numpy(xtr), torch.from_numpy(ytr), torch.from_numpy(wtr),
                                 args.batch_size, shuffle=True)
    val_loader = TensorBatches(torch.from_numpy(xva), torch.from_numpy(yva), torch.from_numpy(wva),
                               args.batch_size, shuffle=False)
    return train_loader, val_loader


def print_model_summary(model: BuildOrderClassifier, g_dim: int, num_building_types: int):
    """Print the network architecture (layer-by-layer, à la `torchsummary`/`print(model)`) plus
    the input feature breakdown and parameter counts, so you can see what you're about to train
    before waiting through any epochs."""
    total_params = sum(p.numel() for p in model.parameters())
    trainable_params = sum(p.numel() for p in model.parameters() if p.requires_grad)

    print("Model architecture (BuildOrderClassifier, a plain state -> building-type MLP classifier):")
    print(f"  input features: global G={g_dim}  =>  num_building_types={num_building_types}")
    print(model)
    print(f"  parameters: {total_params:,} total, {trainable_params:,} trainable")
    print()


def topk_accuracy(scores, chosen, k):
    k = min(k, scores.shape[1])
    topk = scores.topk(k, dim=1).indices
    return (topk == chosen.unsqueeze(1)).any(dim=1).float().mean().item()


def run_epoch(model, loader, device, optimizer=None, noop_label=None):
    """Returns (loss, top1, top3, bld1, pred_noop_rate, true_noop_rate, weighted_loss,
    weighted_top1). Without a NoOp class, bld1 == top1 and both NoOp rates are 0. The weighted
    variants equal the plain ones when every sample has weight 1.0 (--weight-by none)."""
    train = optimizer is not None
    model.train(train)
    ce = torch.nn.CrossEntropyLoss(reduction="none")
    total = acc1 = acc3 = n = 0.0
    w_total = w_acc1 = w_sum = 0.0
    bld_hits = bld_n = pred_noop = true_noop = 0.0
    for batch in loader:
        g = batch["global"].to(device, non_blocking=True)
        chosen = batch["chosen"].to(device, non_blocking=True)
        weight = batch["weight"].to(device, non_blocking=True)
        with torch.set_grad_enabled(train):
            scores = model(g)
            loss_per_sample = ce(scores, chosen)
            # Weighted mean is the actual training objective; with --weight-by none all weights
            # are 1.0 so this is identical to the plain mean.
            loss = (loss_per_sample * weight).sum() / weight.sum()
            if train:
                optimizer.zero_grad()
                loss.backward()
                optimizer.step()
        bs = chosen.shape[0]
        total += loss_per_sample.mean().item() * bs
        w_total += loss.item() * weight.sum().item()
        w_sum += weight.sum().item()
        acc1 += topk_accuracy(scores, chosen, 1) * bs
        acc3 += topk_accuracy(scores, chosen, 3) * bs
        with torch.no_grad():
            hits1 = (scores.topk(1, dim=1).indices.squeeze(1) == chosen).float()
            w_acc1 += (hits1 * weight).sum().item()
        n += bs
        with torch.no_grad():
            if noop_label is None:
                bld_hits += (scores.argmax(dim=1) == chosen).sum().item()
                bld_n += bs
            else:
                is_bld = chosen != noop_label
                bld_scores = scores[is_bld].clone()
                bld_scores[:, noop_label] = float("-inf")
                bld_hits += (bld_scores.argmax(dim=1) == chosen[is_bld]).sum().item()
                bld_n += is_bld.sum().item()
                pred_noop += (scores.argmax(dim=1) == noop_label).sum().item()
                true_noop += (~is_bld).sum().item()
    return (total / n, acc1 / n, acc3 / n, bld_hits / max(bld_n, 1), pred_noop / n, true_noop / n,
            w_total / max(w_sum, 1e-8), w_acc1 / max(w_sum, 1e-8))


def main():
    ap = argparse.ArgumentParser(description="Train the Beowulf build-order model (imitation learning).")
    ap.add_argument("--data-dir", required=True,
                    help="Directory with replay-data-extraction *.npz/*.json build-order datasets")
    ap.add_argument("--out", default=".tmp/out/buildorder_model",
                    help="Output prefix for exported model (.npz/.json/.bin) (default: .tmp/out/buildorder_model, "
                         "relative to the cwd this script is run from, e.g. extras/beowulf/)")
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--batch-size", type=int, default=512)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--hidden", type=int, nargs="+", default=[512, 512])
    ap.add_argument("--val-frac", type=float, default=0.2)
    ap.add_argument("--num-building-types", type=int, default=None,
                    help="Number of output classes (default: from dataset metadata, 41 = 40 BuildingTypes + NoOp)")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    ap.add_argument("--no-plot", action="store_true",
                     help="Disable the live training-curve plot (loss/top1/top3 per epoch)")
    ap.add_argument("--init-from", default=None,
                    help="Load an existing <prefix>.npz's weights before training (e.g. to "
                         "fine-tune a chapter-1 IL model with --weight-by awr). Architecture "
                         "(--hidden, --num-building-types) must match the saved model.")
    ap.add_argument("--resume", action="store_true",
                    help="Continue from <out>.ckpt.pt (written after every epoch) if it exists")
    add_awr_cli_args(ap)
    args = ap.parse_args()

    set_seed(args.seed)
    device = torch.device("cuda" if args.device == "gpu" else args.device)

    g_dim = read_buildorder_schema(args.data_dir)
    feature_version = read_feature_version(args.data_dir)
    num_classes, noop_label = read_buildorder_classes(args.data_dir)
    if args.num_building_types is None:
        args.num_building_types = num_classes
    elif args.num_building_types < num_classes:
        ap.error(f"--num-building-types {args.num_building_types} < {num_classes} classes in the dataset")
    print(f"classes: {args.num_building_types}" + (f" (NoOp label {noop_label})" if noop_label is not None
                                                  else " (legacy dataset without NoOp)"))
    train_loader, val_loader = build_loaders(args)

    model = BuildOrderClassifier(g_dim, args.num_building_types, tuple(args.hidden)).to(device)
    if args.init_from:
        load_buildorder_model(model, args.init_from, g_dim, args.num_building_types)
        print(f"initialized weights from {args.init_from}.npz")
    opt = torch.optim.Adam(model.parameters(), lr=args.lr)
    print_model_summary(model, g_dim, args.num_building_types)

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    best = float("inf")  # best (lowest) val loss
    best_epoch = 0
    epoch = 0
    start_epoch = 1
    if args.resume:
        restored = train_checkpoint.load(args.out, model, opt)
        if restored:
            epoch, best, best_epoch = restored
            start_epoch = epoch + 1
            print(f"resumed from {train_checkpoint.checkpoint_path(args.out)} after epoch {epoch} "
                  f"(best: epoch {best_epoch}, val loss {best:.4f})")
    plot = LivePlot(enabled=not args.no_plot)
    interrupted = False
    try:
        for epoch in range(start_epoch, args.epochs + 1):
            tr = run_epoch(model, train_loader, device, opt, noop_label)
            va = run_epoch(model, val_loader, device, None, noop_label)
            plot.erase()
            noop_info = f" noop {va[4]:.3f}/{va[5]:.3f}" if noop_label is not None else ""
            awr_info = f" | val w_loss {va[6]:.4f} w_top1 {va[7]:.3f}" if args.weight_by == "awr" else ""
            print(f"epoch {epoch:3d} | train loss {tr[0]:.4f} top1 {tr[1]:.3f} bld1 {tr[3]:.3f} "
                  f"| val loss {va[0]:.4f} top1 {va[1]:.3f} top3 {va[2]:.3f} bld1 {va[3]:.3f}{noop_info}{awr_info}")
            # With AWR the model deliberately moves away from plain imitation: select by the
            # AWR-weighted validation loss then, not the plain one (which would pick epoch 1).
            selection = va[6] if args.weight_by == "awr" else va[0]
            if selection < best:
                best, best_epoch = selection, epoch
                export_buildorder_model(model, args.out, g_dim, args.num_building_types, extra_meta={
                    "val_loss": va[0], "val_top1": va[1], "val_top3": va[2], "val_bld_top1": va[3],
                    "noop_label": noop_label, "epoch": epoch, "weight_by": args.weight_by},
                    feature_version=feature_version)
                print(f"  saved best -> {args.out}.npz/.json/.bin (val loss {va[0]:.4f}, bld1 {va[3]:.3f})")
            train_checkpoint.save(args.out, model, opt, epoch, best, best_epoch, vars(args))
            plot.update(epoch, tr, va)
    except KeyboardInterrupt:
        interrupted = True
        print(f"\ninterrupted by user, stopping after epoch {epoch} "
              f"(best model so far: epoch {best_epoch}, val loss {best:.4f})")
    finally:
        plot.close()

    status = "interrupted" if interrupted else "done"
    print(f"{status}. best val loss = {best:.4f} (epoch {best_epoch}) -> {args.out}.npz/.json/.bin")
    if interrupted:
        sys.exit(130)  # not done: jobs.py must not record an interrupted run as finished


if __name__ == "__main__":
    main()
