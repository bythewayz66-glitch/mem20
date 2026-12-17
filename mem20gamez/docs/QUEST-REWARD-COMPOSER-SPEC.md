# Dynamic Quest Reward Composer — Spec

Component: **mem20dynamicquestrewardcomposerz** (one of the 555 name-only
components; built into its proper home Dec 17, 2026 on Jesse's order).
Home: `mem20gamez` — the AGS/ZCorpse game lane. Not mem20CP (creative), not
Reward Forge (real-money offerwall; nothing here touches it).

Implementation: `mem20gamez/mem20gamez/quest_reward_composer.py` (stdlib only)
Tests: `mem20gamez/tests/test_quest_reward_composer.py` (68 tests)

## Where it sits

`reward_shaper.py` is the RL layer: potential-based shaping
`F = γ·Φ(s′) − Φ(s)` (Ng et al. 1999) added to per-step rewards so an agent
learns faster without the optimal policy changing. The composer is the
**quest-design layer above it**: it decides what a quest pays a player (or an
agent playing a game) in the first place — XP, currency, and a loot table —
so the payout is fair for the effort, shaped for the quest's role, and cannot
inflate the economy. The composer references the shaper's layer; it does not
duplicate it. A composed quest's `total_value` can feed a shaper as the
terminal reward `r`.

## Inputs and output

```python
compose_quest(difficulty, level, time_budget, quest_type, seed) -> QuestSpec
```

- `difficulty` — D ∈ [0, 1], or `None` with `dda=` to take a DDA controller's
  current D.
- `level` — player level ≥ 1.
- `time_budget` — expected minutes to complete.
- `quest_type` — `grind | hero | challenge | event`.
- `seed` — deterministic generation: identical inputs always compose the
  identical quest (quest id is a SHA-256 hash of the canonical inputs).

`QuestSpec` carries `xp`, `currency`, a `LootTable` (entries with rarity,
probability, currency-equivalent value), `target_ev`, and provenance
(difficulty/level/time/seed/capped). It exposes `expected_value()`,
`variance()`, `std()`, `coefficient_of_variation()`, `ev_per_minute()`, and a
JSON-serialisable `to_dict()`.

## Quest typology

The type sets the reward *shape*, not just its size:

| Type | Role | EV mult | XP / currency / loot split | CV cap | Loot shape |
|---|---|---|---|---|---|
| grind | repeatable steady drip | 0.90 | 45 / 35 / 20 | 0.45 | 3 entries, rare ≈5%, mild ratios |
| hero | narrative set-piece | 1.25 | 30 / 20 / 50 | 1.10 | 4 entries, legendary ≈4% at 14× ratio |
| challenge | skill-gated | 1.15 | 35 / 25 / 40 | 0.80 | 4 entries, epic ≈5% |
| event | time-boxed | 1.00 | 20 / 50 / 30 | 0.70 | currency-heavy, epic ≈3% |

Measured at D=0.5, level 10, 15 min: grind CV 0.13 (steady), hero CV 0.94
(jackpot-driven; median payout well below mean — that is the point of a hero
quest, and why it must never be the grind).

## Target EV

```
target_ev = base_ev_per_minute (10) × time_budget
          × level_scale(level)            # 1.07^(level−1), capped at 100×
          × difficulty_multiplier(D)      # 0.6 + 1.4·D^1.5  (0.6 … 2.0, convex)
          × type_ev_multiplier
```

Convex difficulty pay: the top of the range pays disproportionately because
few players can clear it and the premium is what makes attempting it rational.

**Anti-inflation cap:** target EV is clamped to
`max_ev_per_minute (22) × time_budget × level_scale`. No combination of
difficulty and type can mint value faster than the economy allows; a capped
quest is flagged `capped=True` rather than silently short-paid. (D=1 hero
would pay 25/min uncapped; it pays 22.)

**Anti-farming:** `farming_multiplier(repeats_today) = max(0.2, 1/(1+0.25n))`
— first run full pay, fourth repeat half, floor 20%. Farming stays possible;
it stops being the optimal income strategy.

## Loot tables: EV and variance controlled independently

- Loot EV budget = `loot_share × target_ev`. Entry probabilities and value
  ratios come from the type template with seeded ±10% jitter (same-type quests
  feel distinct), then probabilities are renormalised and values rescaled so
  `EV = Σ pᵢ·vᵢ` hits the budget **exactly**, jitter notwithstanding.
- Variance: `Var = E[v²] − E[v]²`. If quest CV exceeds the type cap, entry
  values are compressed toward the loot mean (`v ← mean + 0.85·(v − mean)`,
  iterated). Compression is mean-preserving, so EV fairness and variance shape
  are controlled independently — the core trick of the composer.
- Only the loot leg is random; XP and currency are guaranteed, so quest
  variance = loot variance.
- Currency is the **slack variable**: after XP rounding and loot solving,
  currency absorbs the remainder so total EV equals the target to float
  precision. Constraint solving, not approximation.

## Constraint-driven generation / solvability

`validate_quest(spec)` checks: difficulty/level/time in range, no negative
guaranteed rewards, |EV − target| within 2%, CV under the type cap,
EV/minute under the inflation cap, jackpot (rarest-entry) probability ≤ 10%.
`compose_quest` runs it on every quest it emits and raises rather than emit
an unsolvable quest. Generation is therefore provably inside the design
constraints, not merely usually inside them.

## Pity / dry-streak protection

`PityTracker(base_rate=0.02, soft_start=40, ramp=0.02, hard_pity=80)`:

- Probability flat at `base_rate` until `soft_start` consecutive failures,
  then ramps +`ramp` per failure (soft pity), reaching a guarantee at
  `hard_pity` attempts (hard pity). This is the published gacha shape
  (e.g. 0.6% base, soft ramp from ~74, hard guarantee at 90 in HoYoverse
  titles) scaled to quest drops.
- `expected_attempts()` is exact via the survival sum
  `E = Σ P(still empty before attempt k)`; `consolidated_rate() = 1/E` is the
  rate players actually feel and the one pricing must use — with defaults,
  E ≈ 31.2 attempts and consolidated ≈ 3.21% against a 2% base rate. Pricing
  off `1/base_rate` (50) would overcharge by ~60%.
- In `roll_rewards`, a pity success upgrades a sub-rare roll to the rarest
  entry; natural rare-or-better drops reset the counter. Pity legitimately
  raises realised pay above analytic EV — `simulate` counts `pity_hits` so
  the shift is explained, not hidden.
- Design rule (from loot-math practice): set the pity threshold from the
  worst-case experience you are willing to sell, then price against the
  expected attempts *with pity in place*. Evaluate by p90/p95, not the mean.

## Duplicate conversion

An already-owned drop converts to currency at `duplicate_conversion_rate`
(default 25% of value) instead of being worthless. `roll_rewards` reports
`was_duplicate` and `converted_currency`; total value counts the conversion,
not the item.

## Dynamic difficulty adjustment (DDA)

`DDAAdjuster` is a bounded thermostat, not a rubber band:

- EMA of player success (α=0.2) vs `target_success=0.65` (flow channel:
  challenged but coping).
- Deadband ±0.03: on-target performance changes nothing (no oscillation).
- Rate limit: |ΔD| ≤ 0.05 per update (no lurching; a visible rubber band is
  what bounds + rate limit + deadband prevent).
- Hard bounds D ∈ [0.05, 0.95]: adaptation can never make the game trivial
  or impossible.
- `difficulty_parameters(D)` derives every knob from the one scalar through
  its own curve, each floored/ceilinged so none reaches zero:
  `enemy_hp_mult` 0.6–2.2, `enemy_damage_mult` 0.5–2.0, `spawn_rate_mult`
  0.7–1.6, `reward_mult` (normalised at D=0.5), `time_limit_mult` 1.3–0.8,
  `assist_strength` fading out by mid-D.

## Monte Carlo validation

`simulate(spec, trials=10_000, seed=0, pity=None, owned_item_ids=...)`
returns a `FairnessReport`: analytic EV, simulated mean/std/CV, p10/p50/p90/
p95, min/max, mean/EV ratio with a `within_tolerance` verdict, jackpot rate,
pity hits, duplicate conversions, and longest dry streak. Seeded and
deterministic. Reference run (hero, D=0.5, lvl 10, 15 min, 20k trials):
analytic EV 377.45, mean 377.25, ratio 0.999, jackpot 3.90% vs table 3.8%.

Never evaluate a loot table by its average alone: the report's p90/p95 are
what the unluckiest 10%/5% of players actually experience, and `max_dry_streak`
is the number pity exists to bound.

## Configuration

`ComposerConfig` holds the economy knobs: `base_ev_per_minute`,
`xp_value` (value units per XP, default 0.5), `max_ev_per_minute`,
`duplicate_conversion_rate`, `max_jackpot_probability`, `ev_tolerance`,
`level_growth`, `max_level_scale`. Defaults are a sane starting economy, not
gospel — tune per game (ZCorpse tuning is a design call for Jesse/AGS).

## Non-goals

- No real-money anything. Value units are in-game currency equivalents.
- No per-step RL reward shaping — that is `reward_shaper.py`, referenced
  above, not duplicated.
- No quest *content* generation (objectives, text, placement) — this composes
  the reward bundle only. Constraint-driven content/solvability of objectives
  is a separate component's job; here solvability means the reward constraints
  above.
- No persistence: `PityTracker`/`DDAAdjuster` state is the caller's to store
  per player.
