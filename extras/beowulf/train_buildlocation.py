#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.9"
# dependencies = [
#     "numpy>=1.23",
#     "torch>=2.0",
#     "plotext>=5.2.8,<6",
# ]
# ///
import argparse
import os
import random
import sys
from pathlib import Path

import numpy as np
import torch
from torch.utils.data import DataLoader

# Scripts live in subfolders; make the shared `common` package importable when run directly.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from common.dataset import BuildLocationDataset, collate, discover_npz, read_feature_version, read_schema
from common.export import export_model, load_model
from common.model import CandidateScorer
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
        acc_caption = ("  top1/top3 = Top-1 / Top-3 accuracy (as in image-classification benchmarks, e.g.\n"
                        "  ImageNet): fraction of decisions where the human/AIJH-chosen location is the\n"
                        "  model's single highest-scored (top-1) or among its 3 highest-scored (top-3)\n"
                        "  candidates; train/val = computed on the training/validation split, see AGENTS.md")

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


def build_loaders(args):
    awr_config = awr_config_from_args(args) if args.weight_by == "awr" else None
    norm_stats = fit_normalization(discover_npz(args.data_dir)) if awr_config else None

    train_files, val_files = split_files(discover_npz(args.data_dir), args.val_frac, args.seed)
    if val_files:
        train_ds = BuildLocationDataset(train_files, awr_config, norm_stats)
        val_ds = BuildLocationDataset(val_files, awr_config, norm_stats)
    else:
        full = BuildLocationDataset(train_files, awr_config, norm_stats)
        n_val = max(1, int(round(len(full) * args.val_frac)))
        gen = torch.Generator().manual_seed(args.seed)
        train_ds, val_ds = torch.utils.data.random_split(full, [len(full) - n_val, n_val], generator=gen)
    if awr_config:
        w = train_ds.weights if hasattr(train_ds, "weights") else full.weights[train_ds.indices]
        print(f"AWR weights (train split): min {w.min():.3f} mean {w.mean():.3f} max {w.max():.3f}")
    train_loader = DataLoader(train_ds, batch_size=args.batch_size, shuffle=True, collate_fn=collate)
    val_loader = DataLoader(val_ds, batch_size=args.batch_size, shuffle=False, collate_fn=collate)
    return train_loader, val_loader


def print_model_summary(model: CandidateScorer, g_dim: int, c_dim: int):
    """Print the network architecture (layer-by-layer, à la `torchsummary`/`print(model)`) plus
    the input feature breakdown and parameter counts, so you can see what you're about to train
    before waiting through any epochs."""
    embed_dim = model.embed.embedding_dim if model.use_embed else 0
    in_dim = g_dim + c_dim + embed_dim
    total_params = sum(p.numel() for p in model.parameters())
    trainable_params = sum(p.numel() for p in model.parameters() if p.requires_grad)

    print("Model architecture (CandidateScorer, a permutation-invariant MLP scorer):")
    print(f"  input features: global G={g_dim} + candidate F={c_dim}"
          + (f" + building_embed E={embed_dim}" if model.use_embed else "")
          + f"  =>  D={in_dim}")
    print(model)
    print(f"  parameters: {total_params:,} total, {trainable_params:,} trainable")
    print()


def topk_accuracy(scores, chosen, k):
    k = min(k, scores.shape[1])
    topk = scores.topk(k, dim=1).indices
    return (topk == chosen.unsqueeze(1)).any(dim=1).float().mean().item()


def run_epoch(model, loader, device, optimizer=None):
    """Returns (loss, top1, top3, weighted_loss, weighted_top1). The weighted variants equal the
    plain ones when every sample has weight 1.0 (--weight-by none)."""
    train = optimizer is not None
    model.train(train)
    ce = torch.nn.CrossEntropyLoss(reduction="none")
    total = acc1 = acc3 = n = 0.0
    w_total = w_acc1 = w_sum = 0.0
    for batch in loader:
        g = batch["global"].to(device)
        cand = batch["candidates"].to(device)
        mask = batch["mask"].to(device)
        bt = batch["building_type"].to(device)
        chosen = batch["chosen"].to(device)
        weight = batch["weight"].to(device)
        with torch.set_grad_enabled(train):
            scores = model(g, cand, mask, bt)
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
    return total / n, acc1 / n, acc3 / n, w_total / max(w_sum, 1e-8), w_acc1 / max(w_sum, 1e-8)


def main():
    ap = argparse.ArgumentParser(description="Train the Beowulf build-location model (imitation learning).")
    ap.add_argument("--data-dir", required=True, help="Directory with replay-data-extraction *.npz/*.json datasets")
    ap.add_argument("--out", default=".tmp/out/buildlocation_model",
                    help="Output prefix for exported model (.npz/.json) (default: .tmp/out/buildlocation_model, "
                         "relative to the cwd this script is run from, e.g. extras/beowulf/)")
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--batch-size", type=int, default=64)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--hidden", type=int, nargs="+", default=[128, 128])
    ap.add_argument("--val-frac", type=float, default=0.2)
    ap.add_argument("--num-building-types", type=int, default=40)
    ap.add_argument("--building-embed", type=int, default=0, help="Building-type embedding dim (0 disables)")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    ap.add_argument("--no-plot", action="store_true",
                     help="Disable the live training-curve plot (loss/top1/top3 per epoch)")
    ap.add_argument("--init-from", default=None,
                    help="Load an existing <prefix>.npz's weights before training (e.g. to "
                         "fine-tune a chapter-1 IL model with --weight-by awr). Architecture "
                         "(--hidden, --building-embed) must match the saved model.")
    ap.add_argument("--resume", action="store_true",
                    help="Continue from <out>.ckpt.pt (written after every epoch) if it exists")
    add_awr_cli_args(ap)
    args = ap.parse_args()

    set_seed(args.seed)
    device = torch.device("cuda" if args.device == "gpu" else args.device)

    g_dim, c_dim = read_schema(args.data_dir)
    feature_version = read_feature_version(args.data_dir)
    train_loader, val_loader = build_loaders(args)

    model = CandidateScorer(g_dim, c_dim, tuple(args.hidden),
                            args.num_building_types, args.building_embed).to(device)
    if args.init_from:
        load_model(model, args.init_from, g_dim, c_dim)
        print(f"initialized weights from {args.init_from}.npz")
    opt = torch.optim.Adam(model.parameters(), lr=args.lr)
    print_model_summary(model, g_dim, c_dim)

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    best = -1.0
    best_epoch = 0
    epoch = 0
    start_epoch = 1
    if args.resume:
        restored = train_checkpoint.load(args.out, model, opt)
        if restored:
            epoch, best, best_epoch = restored
            start_epoch = epoch + 1
            print(f"resumed from {train_checkpoint.checkpoint_path(args.out)} after epoch {epoch} "
                  f"(best: epoch {best_epoch}, val top1 {best:.3f})")
    plot = LivePlot(enabled=not args.no_plot)
    interrupted = False
    try:
        for epoch in range(start_epoch, args.epochs + 1):
            tr = run_epoch(model, train_loader, device, opt)
            va = run_epoch(model, val_loader, device, None)
            plot.erase()
            awr_info = f" | val w_loss {va[3]:.4f} w_top1 {va[4]:.3f}" if args.weight_by == "awr" else ""
            print(f"epoch {epoch:3d} | train loss {tr[0]:.4f} top1 {tr[1]:.3f} top3 {tr[2]:.3f} "
                  f"| val loss {va[0]:.4f} top1 {va[1]:.3f} top3 {va[2]:.3f}{awr_info}")
            # With AWR select by the AWR-weighted validation top-1 (see train_buildorder.py).
            selection = va[4] if args.weight_by == "awr" else va[1]
            if selection > best:
                best, best_epoch = selection, epoch
                export_model(model, args.out, g_dim, c_dim, extra_meta={
                    "num_building_types": args.num_building_types,
                    "val_top1": va[1], "val_top3": va[2], "epoch": epoch, "weight_by": args.weight_by},
                    feature_version=feature_version)
                print(f"  saved best -> {args.out}.npz/.json/.bin (val top1 {va[1]:.3f})")
            train_checkpoint.save(args.out, model, opt, epoch, best, best_epoch, vars(args))
            plot.update(epoch, tr, va)
    except KeyboardInterrupt:
        interrupted = True
        print(f"\ninterrupted by user, stopping after epoch {epoch} "
              f"(best model so far: epoch {best_epoch}, val top1 {best:.3f})")
    finally:
        plot.close()

    status = "interrupted" if interrupted else "done"
    print(f"{status}. best val top1 = {best:.3f} (epoch {best_epoch}) -> {args.out}.npz/.json/.bin")
    if interrupted:
        sys.exit(130)  # not done: jobs.py must not record an interrupted run as finished


if __name__ == "__main__":
    main()
