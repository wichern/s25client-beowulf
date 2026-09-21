from typing import Sequence

import torch
import torch.nn as nn


class CandidateScorer(nn.Module):
    """Permutation-invariant scorer over a variable number of build candidates.

    A shared MLP scores each candidate from [global || candidate (|| building_embed)].
    Padded candidates are masked to -inf before the softmax.
    """

    def __init__(self, global_dim: int, candidate_dim: int,
                 hidden: Sequence[int] = (128, 128),
                 num_building_types: int = 0, building_embed_dim: int = 0):
        super().__init__()
        self.use_embed = building_embed_dim > 0 and num_building_types > 0
        if self.use_embed:
            self.embed = nn.Embedding(num_building_types, building_embed_dim)
        in_dim = global_dim + candidate_dim + (building_embed_dim if self.use_embed else 0)

        layers, d = [], in_dim
        for h in hidden:
            layers += [nn.Linear(d, h), nn.ReLU()]
            d = h
        layers += [nn.Linear(d, 1)]
        self.mlp = nn.Sequential(*layers)

    def forward(self, global_feats, candidates, mask, building_type=None):
        # global_feats [B,G], candidates [B,C,F], mask [B,C]
        b, c, _ = candidates.shape
        g = global_feats.unsqueeze(1).expand(b, c, -1)
        x = torch.cat([g, candidates], dim=-1)
        if self.use_embed:
            e = self.embed(building_type).unsqueeze(1).expand(b, c, -1)
            x = torch.cat([x, e], dim=-1)
        scores = self.mlp(x).squeeze(-1)  # [B,C]
        return scores.masked_fill(~mask, float("-inf"))
