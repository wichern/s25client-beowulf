import argparse
import os
import random

import numpy as np
import torch
from torch.utils.data import DataLoader

from dataset import BuildLocationDataset, collate, discover_npz, read_schema
from export import export_model
from model import CandidateScorer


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
    train_files, val_files = split_files(discover_npz(args.data_dir), args.val_frac, args.seed)
    if val_files:
        train_ds, val_ds = BuildLocationDataset(train_files), BuildLocationDataset(val_files)
    else:
        full = BuildLocationDataset(train_files)
        n_val = max(1, int(round(len(full) * args.val_frac)))
        gen = torch.Generator().manual_seed(args.seed)
        train_ds, val_ds = torch.utils.data.random_split(full, [len(full) - n_val, n_val], generator=gen)
    train_loader = DataLoader(train_ds, batch_size=args.batch_size, shuffle=True, collate_fn=collate)
    val_loader = DataLoader(val_ds, batch_size=args.batch_size, shuffle=False, collate_fn=collate)
    return train_loader, val_loader


def topk_accuracy(scores, chosen, k):
    k = min(k, scores.shape[1])
    topk = scores.topk(k, dim=1).indices
    return (topk == chosen.unsqueeze(1)).any(dim=1).float().mean().item()


def run_epoch(model, loader, device, optimizer=None):
    train = optimizer is not None
    model.train(train)
    ce = torch.nn.CrossEntropyLoss()
    total = acc1 = acc3 = n = 0.0
    for batch in loader:
        g = batch["global"].to(device)
        cand = batch["candidates"].to(device)
        mask = batch["mask"].to(device)
        bt = batch["building_type"].to(device)
        chosen = batch["chosen"].to(device)
        with torch.set_grad_enabled(train):
            scores = model(g, cand, mask, bt)
            loss = ce(scores, chosen)
            if train:
                optimizer.zero_grad()
                loss.backward()
                optimizer.step()
        bs = chosen.shape[0]
        total += loss.item() * bs
        acc1 += topk_accuracy(scores, chosen, 1) * bs
        acc3 += topk_accuracy(scores, chosen, 3) * bs
        n += bs
    return total / n, acc1 / n, acc3 / n


def main():
    ap = argparse.ArgumentParser(description="Train the Beowulf build-location model (imitation learning).")
    ap.add_argument("--data-dir", required=True, help="Directory with replay-sim *.npz/*.json datasets")
    ap.add_argument("--out", default="out/model", help="Output prefix for exported model (.npz/.json)")
    ap.add_argument("--epochs", type=int, default=30)
    ap.add_argument("--batch-size", type=int, default=64)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--hidden", type=int, nargs="+", default=[128, 128])
    ap.add_argument("--val-frac", type=float, default=0.2)
    ap.add_argument("--num-building-types", type=int, default=40)
    ap.add_argument("--building-embed", type=int, default=0, help="Building-type embedding dim (0 disables)")
    ap.add_argument("--seed", type=int, default=0)
    ap.add_argument("--device", default="cuda" if torch.cuda.is_available() else "cpu")
    args = ap.parse_args()

    set_seed(args.seed)
    device = torch.device(args.device)

    g_dim, c_dim = read_schema(args.data_dir)
    train_loader, val_loader = build_loaders(args)

    model = CandidateScorer(g_dim, c_dim, tuple(args.hidden),
                            args.num_building_types, args.building_embed).to(device)
    opt = torch.optim.Adam(model.parameters(), lr=args.lr)

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    best = -1.0
    for epoch in range(1, args.epochs + 1):
        tr = run_epoch(model, train_loader, device, opt)
        va = run_epoch(model, val_loader, device, None)
        print(f"epoch {epoch:3d} | train loss {tr[0]:.4f} top1 {tr[1]:.3f} top3 {tr[2]:.3f} "
              f"| val loss {va[0]:.4f} top1 {va[1]:.3f} top3 {va[2]:.3f}")
        if va[1] > best:
            best = va[1]
            export_model(model, args.out, g_dim, c_dim, extra_meta={
                "num_building_types": args.num_building_types,
                "val_top1": va[1], "val_top3": va[2], "epoch": epoch})
            print(f"  saved best -> {args.out}.npz/.json/.bin (val top1 {va[1]:.3f})")

    print(f"done. best val top1 = {best:.3f}")


if __name__ == "__main__":
    main()
