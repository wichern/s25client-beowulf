# Step 3: Reinforcement Learning (planned)

Fine-tune the step-1/2 policies (same MLPs) beyond what AIJH does, via self-play.

Sketch (see `extras/replay-sim/rl-discussion.md` for the full discussion):
- Policy = existing BuildOrder/BuildLocation networks, plus a value head.
- Reward = terminal win/loss + potential-based shaping `γΦ(s') − Φ(s)`
  (Φ = economy + territory + military strength).
- Loop: play games with the current policy (`ai-battle`, with exploration) → collect trajectories
  → PPO update → export `.bin` → repeat. Opponents: league of older checkpoints + AIJH.
- Roads/attacks stay rule-based for now.

Prerequisite: step 2 working, and a fast in-process way to get observations/actions/rewards out
of the engine (e.g. an extended `ai-battle` or Python bindings via `extras/s25py`).
