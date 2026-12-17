"""Dynamic Quest Reward Composer — mem20dynamicquestrewardcomposerz.

The quest-design layer that sits *above* ``reward_shaper.py``. The shaper
answers an RL question (how to add a potential-based shaping term F to a
per-step reward without changing the optimal policy, Ng et al. 1999). This
module answers a game-design question: given a difficulty, a player level, a
time budget and a quest type, what bundle of XP, currency and loot should the
quest pay so that its expected value (EV) is fair for the effort, its variance
matches the quest's role, and no farming loop can inflate the economy?

Design patterns implemented (see ``mem20gamez/docs/QUEST-REWARD-COMPOSER-SPEC.md``):

* Quest typology — grind (low variance), hero/narrative (high variance),
  challenge (skill-gated), event (currency-heavy, time-boxed). Each type has
  its own EV multiplier, reward split and coefficient-of-variation cap.
* Target EV as a function of time, difficulty and level::

      target_ev = base_ev_per_minute * time_budget
                  * level_scale(level) * difficulty_multiplier(D)
                  * type_ev_multiplier

  then clamped by an anti-inflation EV/minute cap.
* Loot tables with EV = sum(p_i * v_i) and explicit variance control: entry
  values are solved to hit the loot EV budget exactly, then compressed toward
  their mean until the quest CV is under the type cap (compression preserves
  EV, so fairness and variance are controlled independently).
* Constraint-driven generation / solvability — currency is the slack variable
  that absorbs rounding so total EV equals the target; ``validate_quest``
  checks every constraint and ``compose_quest`` refuses to emit a quest that
  violates one.
* Pity / dry-streak protection — soft-pity probability ramp plus hard-pity
  guarantee, with exact expected-pulls and consolidated-rate math.
* Duplicate conversion — an already-owned drop converts to currency at a
  fixed rate instead of being worthless.
* Dynamic difficulty adjustment (DDA) — a bounded, rate-limited, deadbanded
  controller that nudges difficulty D toward a target success rate, plus
  ``difficulty_parameters(D)`` deriving every gameplay knob from the one
  scalar D through its own curve (no knob can reach zero).
* Anti-farming — EV/minute inflation cap plus diminishing returns on repeats.
* Monte Carlo validation — ``simulate`` rolls a quest many times with a seeded
  RNG and reports mean/percentiles/dry-streaks against the analytic EV.
* Deterministic seeded generation — identical inputs (including seed) always
  compose the identical quest; the quest id is a hash of the inputs.

Stdlib only. No numpy, no torch: quest composition must run anywhere the game
runs, including inside a reward callback.
"""

from __future__ import annotations

import hashlib
import math
import random
from dataclasses import dataclass, field, replace
from enum import Enum

__all__ = [
    "ComposerConfig",
    "DDAAdjuster",
    "FairnessReport",
    "LootEntry",
    "LootTable",
    "PityTracker",
    "QuestSpec",
    "QuestType",
    "Rarity",
    "RewardRoll",
    "compose_quest",
    "convert_duplicate",
    "difficulty_multiplier",
    "difficulty_parameters",
    "farming_multiplier",
    "level_scale",
    "roll_rewards",
    "simulate",
    "target_expected_value",
    "validate_quest",
]


class QuestType(Enum):
    """Quest typology. The type sets the reward *shape*, not just its size."""

    GRIND = "grind"          # repeatable, low variance, steady drip
    HERO = "hero"            # narrative set-piece, high variance, jackpot tail
    CHALLENGE = "challenge"  # skill-gated, mid variance, loot-forward
    EVENT = "event"          # time-boxed, currency-heavy

    @classmethod
    def coerce(cls, value: QuestType | str) -> QuestType:
        if isinstance(value, cls):
            return value
        try:
            return cls(str(value).strip().lower())
        except ValueError:
            valid = ", ".join(sorted(t.value for t in cls))
            raise ValueError(f"unknown quest_type {value!r}; valid: {valid}") from None


class Rarity(Enum):
    COMMON = "common"
    UNCOMMON = "uncommon"
    RARE = "rare"
    EPIC = "epic"
    LEGENDARY = "legendary"

    @property
    def tier(self) -> int:
        return list(Rarity).index(self)


@dataclass(frozen=True)
class _TypeProfile:
    """Per-type design constants: EV weight, reward split, variance cap, loot shape."""

    ev_multiplier: float
    xp_share: float        # fraction of target EV paid as XP (valued at xp_value each)
    currency_share: float  # nominal fraction paid as currency (slack variable, see compose)
    loot_share: float      # fraction of target EV carried by the loot table
    max_cv: float          # cap on quest coefficient of variation (std / EV)
    probabilities: tuple[float, ...]
    value_ratios: tuple[float, ...]  # relative entry values before EV solving
    rarities: tuple[Rarity, ...]


_PROFILES: dict[QuestType, _TypeProfile] = {
    QuestType.GRIND: _TypeProfile(
        ev_multiplier=0.90, xp_share=0.45, currency_share=0.35, loot_share=0.20,
        max_cv=0.45,
        probabilities=(0.72, 0.23, 0.05),
        value_ratios=(0.7, 1.6, 3.5),
        rarities=(Rarity.COMMON, Rarity.UNCOMMON, Rarity.RARE),
    ),
    QuestType.HERO: _TypeProfile(
        ev_multiplier=1.25, xp_share=0.30, currency_share=0.20, loot_share=0.50,
        max_cv=1.10,
        probabilities=(0.55, 0.28, 0.13, 0.04),
        value_ratios=(0.35, 1.0, 3.2, 14.0),
        rarities=(Rarity.COMMON, Rarity.UNCOMMON, Rarity.RARE, Rarity.LEGENDARY),
    ),
    QuestType.CHALLENGE: _TypeProfile(
        ev_multiplier=1.15, xp_share=0.35, currency_share=0.25, loot_share=0.40,
        max_cv=0.80,
        probabilities=(0.45, 0.32, 0.18, 0.05),
        value_ratios=(0.4, 1.1, 3.0, 9.0),
        rarities=(Rarity.COMMON, Rarity.UNCOMMON, Rarity.RARE, Rarity.EPIC),
    ),
    QuestType.EVENT: _TypeProfile(
        ev_multiplier=1.00, xp_share=0.20, currency_share=0.50, loot_share=0.30,
        max_cv=0.70,
        probabilities=(0.50, 0.32, 0.15, 0.03),
        value_ratios=(0.4, 1.2, 3.5, 10.0),
        rarities=(Rarity.COMMON, Rarity.UNCOMMON, Rarity.RARE, Rarity.EPIC),
    ),
}


@dataclass(frozen=True)
class ComposerConfig:
    """Economy-wide knobs. Defaults are a sane starting economy, not gospel."""

    base_ev_per_minute: float = 10.0     # value units per minute at D=~0.42, level 1
    xp_value: float = 0.5                # value units one XP is worth in EV terms
    max_ev_per_minute: float = 22.0      # anti-inflation cap (scales with level)
    duplicate_conversion_rate: float = 0.25
    max_jackpot_probability: float = 0.10  # rarest entry may not be more likely than this
    ev_tolerance: float = 0.02           # |EV - target| / target allowed by validation
    level_growth: float = 1.07           # per-level EV growth factor
    max_level_scale: float = 100.0

    def __post_init__(self) -> None:
        for name in ("base_ev_per_minute", "xp_value", "max_ev_per_minute"):
            if not math.isfinite(getattr(self, name)) or getattr(self, name) <= 0:
                raise ValueError(f"{name} must be a positive finite number")
        if not 0.0 <= self.duplicate_conversion_rate <= 1.0:
            raise ValueError("duplicate_conversion_rate must be in [0, 1]")
        if not 0.0 < self.max_jackpot_probability <= 1.0:
            raise ValueError("max_jackpot_probability must be in (0, 1]")
        if self.level_growth < 1.0:
            raise ValueError("level_growth must be >= 1.0")


DEFAULT_CONFIG = ComposerConfig()


# --------------------------------------------------------------------------
# Difficulty / level curves — one scalar D in [0, 1] drives everything.
# --------------------------------------------------------------------------

def _check_difficulty(difficulty: float) -> float:
    if not math.isfinite(difficulty) or not 0.0 <= difficulty <= 1.0:
        raise ValueError(f"difficulty must be in [0, 1], got {difficulty!r}")
    return float(difficulty)


def level_scale(level: int, config: ComposerConfig = DEFAULT_CONFIG) -> float:
    """EV scale for a player level: geometric growth, capped."""
    if not isinstance(level, int) or isinstance(level, bool) or level < 1:
        raise ValueError(f"level must be a positive int, got {level!r}")
    return min(config.level_growth ** (level - 1), config.max_level_scale)


def difficulty_multiplier(difficulty: float) -> float:
    """Reward multiplier for difficulty D: 0.6 at D=0, 2.0 at D=1, convex.

    Convex (D**1.5) so the top of the difficulty range pays disproportionately
    — the players who can clear it are few, and the premium is what makes
    attempting it rational.
    """
    d = _check_difficulty(difficulty)
    return 0.6 + 1.4 * d ** 1.5


def difficulty_parameters(difficulty: float) -> dict[str, float]:
    """Derive every gameplay knob from the single scalar D.

    One level, many knobs, each through its own curve, each with a floor or
    ceiling so no knob can reach zero or blow up at the ends of the range.
    """
    d = _check_difficulty(difficulty)
    return {
        "enemy_hp_mult": 0.6 + 1.6 * d ** 1.3,        # 0.60 .. 2.20
        "enemy_damage_mult": 0.5 + 1.5 * d ** 1.2,    # 0.50 .. 2.00
        "spawn_rate_mult": 0.7 + 0.9 * d,             # 0.70 .. 1.60
        "reward_mult": difficulty_multiplier(d) / difficulty_multiplier(0.5),
        "time_limit_mult": 1.3 - 0.5 * d,             # 1.30 .. 0.80, never zero
        "assist_strength": max(0.0, 0.5 - d),         # help fades out by mid D
    }


def farming_multiplier(repeats_today: int) -> float:
    """Diminishing returns on repeating the same quest within a day.

    1.0 on the first run, decaying hyperbolically to a 0.2 floor — farming
    stays possible but stops being the optimal income strategy.
    """
    if repeats_today < 0:
        raise ValueError("repeats_today must be >= 0")
    return max(0.2, 1.0 / (1.0 + 0.25 * repeats_today))


def target_expected_value(
    difficulty: float,
    level: int,
    time_budget: float,
    quest_type: QuestType | str,
    config: ComposerConfig = DEFAULT_CONFIG,
) -> tuple[float, bool]:
    """Target EV for a quest, and whether the anti-inflation cap bound it.

    EV = base/min * minutes * level_scale * difficulty_mult * type_mult,
    clamped to ``max_ev_per_minute * minutes * level_scale`` so no combination
    of difficulty and type can mint value faster than the economy allows.
    """
    if not math.isfinite(time_budget) or time_budget <= 0:
        raise ValueError(f"time_budget (minutes) must be positive, got {time_budget!r}")
    qtype = QuestType.coerce(quest_type)
    scale = level_scale(level, config)
    raw = (
        config.base_ev_per_minute * time_budget * scale
        * difficulty_multiplier(difficulty) * _PROFILES[qtype].ev_multiplier
    )
    cap = config.max_ev_per_minute * time_budget * scale
    return (cap, True) if raw > cap else (raw, False)


# --------------------------------------------------------------------------
# Loot table
# --------------------------------------------------------------------------

@dataclass(frozen=True)
class LootEntry:
    item_id: str
    rarity: Rarity
    probability: float
    value: float  # currency-equivalent value units

    def __post_init__(self) -> None:
        if not 0.0 < self.probability <= 1.0:
            raise ValueError(f"probability must be in (0, 1], got {self.probability}")
        if not math.isfinite(self.value) or self.value < 0:
            raise ValueError(f"value must be finite and >= 0, got {self.value}")


@dataclass(frozen=True)
class LootTable:
    """A probability distribution over loot entries; probabilities sum to 1."""

    entries: tuple[LootEntry, ...]

    def __post_init__(self) -> None:
        if not self.entries:
            raise ValueError("loot table needs at least one entry")
        total = sum(e.probability for e in self.entries)
        if abs(total - 1.0) > 1e-9:
            raise ValueError(f"loot probabilities must sum to 1, got {total}")

    def expected_value(self) -> float:
        """EV = sum(p_i * v_i)."""
        return sum(e.probability * e.value for e in self.entries)

    def variance(self) -> float:
        """Var = E[v^2] - E[v]^2."""
        ev = self.expected_value()
        return max(0.0, sum(e.probability * e.value ** 2 for e in self.entries) - ev ** 2)

    def std(self) -> float:
        return math.sqrt(self.variance())

    def coefficient_of_variation(self) -> float:
        ev = self.expected_value()
        return self.std() / ev if ev > 0 else 0.0

    @property
    def rarest(self) -> LootEntry:
        return max(self.entries, key=lambda e: (e.rarity.tier, e.value))

    def roll(self, rng: random.Random) -> LootEntry:
        draw = rng.random()
        cumulative = 0.0
        for entry in self.entries:
            cumulative += entry.probability
            if draw < cumulative:
                return entry
        return self.entries[-1]  # float dust at the top edge


def convert_duplicate(entry: LootEntry, config: ComposerConfig = DEFAULT_CONFIG) -> float:
    """Currency paid when a drop is already owned (never zero-value waste)."""
    return entry.value * config.duplicate_conversion_rate


# --------------------------------------------------------------------------
# Quest spec + composition
# --------------------------------------------------------------------------

@dataclass(frozen=True)
class QuestSpec:
    """A fully composed quest reward bundle with its design provenance."""

    quest_id: str
    quest_type: QuestType
    difficulty: float
    level: int
    time_budget: float          # minutes
    seed: int
    xp: int
    currency: float
    loot_table: LootTable
    target_ev: float
    xp_value: float = DEFAULT_CONFIG.xp_value
    capped: bool = False        # anti-inflation cap bound the target EV

    def expected_value(self) -> float:
        return self.xp * self.xp_value + self.currency + self.loot_table.expected_value()

    def variance(self) -> float:
        """Only the loot leg is random; XP and currency are guaranteed."""
        return self.loot_table.variance()

    def std(self) -> float:
        return math.sqrt(self.variance())

    def coefficient_of_variation(self) -> float:
        ev = self.expected_value()
        return self.std() / ev if ev > 0 else 0.0

    def ev_per_minute(self) -> float:
        return self.expected_value() / self.time_budget

    def to_dict(self) -> dict:
        return {
            "quest_id": self.quest_id,
            "quest_type": self.quest_type.value,
            "difficulty": self.difficulty,
            "level": self.level,
            "time_budget": self.time_budget,
            "seed": self.seed,
            "xp": self.xp,
            "currency": self.currency,
            "target_ev": self.target_ev,
            "expected_value": self.expected_value(),
            "variance": self.variance(),
            "coefficient_of_variation": self.coefficient_of_variation(),
            "ev_per_minute": self.ev_per_minute(),
            "capped": self.capped,
            "loot_table": [
                {
                    "item_id": e.item_id,
                    "rarity": e.rarity.value,
                    "probability": e.probability,
                    "value": e.value,
                }
                for e in self.loot_table.entries
            ],
        }


def _quest_id(qtype: QuestType, difficulty: float, level: int,
              time_budget: float, seed: int) -> str:
    canonical = f"{qtype.value}|{difficulty:.6f}|{level}|{time_budget:.6f}|{seed}"
    return "quest-" + hashlib.sha256(canonical.encode()).hexdigest()[:12]


def _build_loot_table(profile: _TypeProfile, loot_ev: float, quest_cv_cap: float,
                      total_ev: float, rng: random.Random) -> LootTable:
    """Solve entry values to hit ``loot_ev`` exactly, then control variance.

    Seeded jitter (±10%) makes same-type quests feel distinct; renormalising
    probabilities and rescaling values afterwards keeps EV exact regardless.
    Variance control compresses values toward the loot mean — a mean-preserving
    spread reduction — until the whole-quest CV fits the type cap.
    """
    probs = [p * rng.uniform(0.9, 1.1) for p in profile.probabilities]
    total_p = sum(probs)
    probs = [p / total_p for p in probs]
    ratios = [r * rng.uniform(0.9, 1.1) for r in profile.value_ratios]

    mean_ratio = sum(p * r for p, r in zip(probs, ratios))
    values = [loot_ev * r / mean_ratio for r in ratios]  # sum(p*v) == loot_ev

    def quest_cv(vals: list[float]) -> float:
        var = sum(p * v * v for p, v in zip(probs, vals)) - loot_ev ** 2
        return math.sqrt(max(0.0, var)) / total_ev if total_ev > 0 else 0.0

    for _ in range(200):  # each pass cuts loot std by 15%; EV is preserved
        if quest_cv(values) <= quest_cv_cap:
            break
        values = [loot_ev + 0.85 * (v - loot_ev) for v in values]

    entries = tuple(
        LootEntry(
            item_id=f"loot-{rarity.value}-{i}",
            rarity=rarity,
            probability=p,
            value=v,
        )
        for i, (rarity, p, v) in enumerate(zip(profile.rarities, probs, values))
    )
    return LootTable(entries=entries)


def compose_quest(
    difficulty: float | None,
    level: int,
    time_budget: float,
    quest_type: QuestType | str,
    seed: int,
    config: ComposerConfig = DEFAULT_CONFIG,
    dda: DDAAdjuster | None = None,
    repeats_today: int = 0,
) -> QuestSpec:
    """Compose a quest reward bundle deterministically from its design inputs.

    ``difficulty`` is D in [0, 1]; pass ``None`` with ``dda=`` to take the
    DDA controller's current difficulty instead. ``time_budget`` is minutes.
    ``repeats_today`` applies anti-farming diminishing returns to the target.
    Identical inputs (including ``seed``) always produce the identical quest.
    """
    if difficulty is None:
        if dda is None:
            raise ValueError("difficulty is None and no dda adjuster was given")
        difficulty = dda.difficulty
    difficulty = _check_difficulty(difficulty)
    qtype = QuestType.coerce(quest_type)
    profile = _PROFILES[qtype]

    target, capped = target_expected_value(difficulty, level, time_budget, qtype, config)
    target *= farming_multiplier(repeats_today)

    rng = random.Random(
        int(hashlib.sha256(
            f"compose|{qtype.value}|{difficulty:.6f}|{level}|{time_budget:.6f}|{seed}"
            .encode()
        ).hexdigest()[:16], 16)
    )

    loot_ev = profile.loot_share * target
    loot_table = _build_loot_table(profile, loot_ev, profile.max_cv, target, rng)

    xp = max(0, round(profile.xp_share * target / config.xp_value))
    # Currency is the slack variable: it absorbs XP rounding and any loot
    # float dust so total EV equals the target exactly (constraint solving,
    # not approximation). The nominal currency share is what remains.
    currency = target - xp * config.xp_value - loot_table.expected_value()
    if currency < 0:  # only possible if xp rounding overshot a tiny target
        xp = max(0, int((target - loot_table.expected_value()) / config.xp_value))
        currency = target - xp * config.xp_value - loot_table.expected_value()

    spec = QuestSpec(
        quest_id=_quest_id(qtype, difficulty, level, time_budget, seed),
        quest_type=qtype,
        difficulty=difficulty,
        level=level,
        time_budget=float(time_budget),
        seed=seed,
        xp=xp,
        currency=currency,
        loot_table=loot_table,
        target_ev=target,
        xp_value=config.xp_value,
        capped=capped,
    )
    violations = validate_quest(spec, config)
    if violations:  # generation is constraint-driven: never emit an unsolvable quest
        raise RuntimeError(f"composed quest violates constraints: {violations}")
    return spec


def validate_quest(spec: QuestSpec,
                   config: ComposerConfig = DEFAULT_CONFIG) -> tuple[str, ...]:
    """Check a quest against every design constraint; empty tuple = solvable."""
    violations: list[str] = []
    profile = _PROFILES[spec.quest_type]
    if not 0.0 <= spec.difficulty <= 1.0:
        violations.append(f"difficulty {spec.difficulty} outside [0, 1]")
    if spec.level < 1:
        violations.append(f"level {spec.level} < 1")
    if spec.time_budget <= 0:
        violations.append(f"time_budget {spec.time_budget} <= 0")
    if spec.xp < 0 or spec.currency < 0:
        violations.append("negative guaranteed reward")
    ev = spec.expected_value()
    if spec.target_ev > 0 and abs(ev - spec.target_ev) / spec.target_ev > config.ev_tolerance:
        violations.append(
            f"EV {ev:.4f} deviates from target {spec.target_ev:.4f} "
            f"by more than {config.ev_tolerance:.0%}"
        )
    if spec.coefficient_of_variation() > profile.max_cv + 1e-9:
        violations.append(
            f"CV {spec.coefficient_of_variation():.3f} exceeds "
            f"{spec.quest_type.value} cap {profile.max_cv}"
        )
    cap_per_min = config.max_ev_per_minute * level_scale(spec.level, config)
    if spec.time_budget > 0 and spec.ev_per_minute() > cap_per_min + 1e-9:
        violations.append(
            f"EV/minute {spec.ev_per_minute():.3f} exceeds inflation cap {cap_per_min:.3f}"
        )
    rarest = spec.loot_table.rarest
    if rarest.probability > config.max_jackpot_probability:
        violations.append(
            f"jackpot probability {rarest.probability:.3f} exceeds "
            f"{config.max_jackpot_probability}"
        )
    return tuple(violations)


# --------------------------------------------------------------------------
# Pity / dry-streak protection
# --------------------------------------------------------------------------

@dataclass
class PityTracker:
    """Soft + hard pity for a chase drop.

    ``counter`` counts consecutive failures since the last success. The success
    probability on the next attempt is flat at ``base_rate`` until
    ``soft_start``, then ramps by ``ramp`` per failure, and is a guarantee
    (1.0) at ``hard_pity`` attempts. The ramp caps the bad-luck tail without
    paying the jackpot out to everyone: the *consolidated* rate (1 / expected
    attempts) ends up well above the base rate, which is the rate players
    actually feel and the one pricing must use.
    """

    base_rate: float = 0.02
    soft_start: int = 40
    ramp: float = 0.02
    hard_pity: int = 80
    counter: int = 0

    def __post_init__(self) -> None:
        if not 0.0 < self.base_rate < 1.0:
            raise ValueError("base_rate must be in (0, 1)")
        if self.soft_start < 0 or self.hard_pity < 1 or self.soft_start >= self.hard_pity:
            raise ValueError("need 0 <= soft_start < hard_pity")
        if self.ramp < 0:
            raise ValueError("ramp must be >= 0")
        if not 0 <= self.counter < self.hard_pity:
            raise ValueError("counter must be in [0, hard_pity)")

    def probability(self, counter: int | None = None) -> float:
        """Success probability on the next attempt given the failure counter."""
        c = self.counter if counter is None else counter
        if c + 1 >= self.hard_pity:
            return 1.0
        if c >= self.soft_start:
            return min(1.0, self.base_rate + self.ramp * (c - self.soft_start + 1))
        return self.base_rate

    def record(self, success: bool) -> None:
        self.counter = 0 if success else min(self.counter + 1, self.hard_pity - 1)

    def roll(self, rng: random.Random) -> bool:
        """Attempt the chase drop; updates the counter. True = success."""
        success = rng.random() < self.probability()
        self.record(success)
        return success

    def expected_attempts(self) -> float:
        """Exact expected attempts to success from a fresh counter.

        Survival form: E = sum over attempts of P(still empty before it).
        """
        survival = 1.0
        total = 0.0
        for c in range(self.hard_pity):
            total += survival
            survival *= 1.0 - self.probability(c)
        return total

    def consolidated_rate(self) -> float:
        """Long-run success rate including pity — the rate players feel."""
        return 1.0 / self.expected_attempts()

    def clone(self) -> PityTracker:
        return replace(self)


# --------------------------------------------------------------------------
# Dynamic difficulty adjustment
# --------------------------------------------------------------------------

@dataclass
class DDAAdjuster:
    """Bounded DDA controller: a thermostat for difficulty, not a rubber band.

    Tracks an EMA of player success, compares it to ``target_success`` (the
    flow channel: challenged but coping), and nudges D by at most ``max_step``
    per update, ignoring errors inside the ``deadband`` so it never oscillates
    or lurches. D is clamped to [min_difficulty, max_difficulty] — adaptation
    can never make the game trivial or impossible, and a visible rubber band
    is exactly what the bounds and rate limit prevent.
    """

    difficulty: float = 0.5
    min_difficulty: float = 0.05
    max_difficulty: float = 0.95
    target_success: float = 0.65
    max_step: float = 0.05
    deadband: float = 0.03
    ema_alpha: float = 0.2
    _ema: float = field(default=0.65, repr=False)
    updates: int = field(default=0, repr=False)

    def __post_init__(self) -> None:
        if not 0.0 <= self.min_difficulty < self.max_difficulty <= 1.0:
            raise ValueError("need 0 <= min_difficulty < max_difficulty <= 1")
        if not self.min_difficulty <= self.difficulty <= self.max_difficulty:
            raise ValueError("initial difficulty outside [min_difficulty, max_difficulty]")
        if not 0.0 < self.target_success < 1.0:
            raise ValueError("target_success must be in (0, 1)")
        if self.max_step <= 0 or self.deadband < 0 or not 0.0 < self.ema_alpha <= 1.0:
            raise ValueError("max_step > 0, deadband >= 0, ema_alpha in (0, 1] required")
        self._ema = self.target_success

    @property
    def performance_ema(self) -> float:
        return self._ema

    def update(self, success: bool) -> float:
        """Record one quest outcome; returns the (possibly unchanged) D."""
        return self.update_performance(1.0 if success else 0.0)

    def update_performance(self, score: float) -> float:
        """Record a graded performance score in [0, 1]; returns the new D."""
        if not 0.0 <= score <= 1.0:
            raise ValueError(f"performance score must be in [0, 1], got {score}")
        self._ema = self.ema_alpha * score + (1.0 - self.ema_alpha) * self._ema
        self.updates += 1
        error = self._ema - self.target_success
        if abs(error) <= self.deadband:
            return self.difficulty
        step = max(-self.max_step, min(self.max_step, 0.5 * error))
        self.difficulty = max(
            self.min_difficulty, min(self.max_difficulty, self.difficulty + step)
        )
        return self.difficulty

    def parameters(self) -> dict[str, float]:
        return difficulty_parameters(self.difficulty)


# --------------------------------------------------------------------------
# Rolling rewards + Monte Carlo fairness validation
# --------------------------------------------------------------------------

@dataclass(frozen=True)
class RewardRoll:
    xp: int
    currency: float            # guaranteed currency + any duplicate conversion
    loot: LootEntry
    total_value: float         # xp*xp_value + currency + (loot value if kept)
    was_pity: bool = False     # loot was upgraded by the pity guarantee
    was_duplicate: bool = False
    converted_currency: float = 0.0


def roll_rewards(
    spec: QuestSpec,
    rng: random.Random,
    pity: PityTracker | None = None,
    owned_item_ids: frozenset[str] | set[str] = frozenset(),
    config: ComposerConfig = DEFAULT_CONFIG,
) -> RewardRoll:
    """Roll one completion of a quest.

    With a ``pity`` tracker, a pity success upgrades a sub-rare roll to the
    rarest entry (dry-streak protection); the tracker records rare-or-better
    outcomes. An already-owned drop converts to currency at the config rate.
    """
    loot = spec.loot_table.roll(rng)
    was_pity = False
    if pity is not None:
        natural_rare = loot.rarity.tier >= Rarity.RARE.tier
        if natural_rare:
            pity.record(True)
        elif pity.roll(rng):
            loot = spec.loot_table.rarest
            was_pity = True
    was_duplicate = loot.item_id in owned_item_ids
    converted = convert_duplicate(loot, config) if was_duplicate else 0.0
    currency = spec.currency + converted
    total = spec.xp * spec.xp_value + currency + (0.0 if was_duplicate else loot.value)
    return RewardRoll(
        xp=spec.xp, currency=currency, loot=loot, total_value=total,
        was_pity=was_pity, was_duplicate=was_duplicate,
        converted_currency=converted,
    )


@dataclass(frozen=True)
class FairnessReport:
    """Monte Carlo verdict on a quest: does realised pay match designed EV?"""

    quest_id: str
    trials: int
    seed: int
    analytic_ev: float
    mean: float
    std: float
    coefficient_of_variation: float
    p10: float
    p50: float
    p90: float
    p95: float
    minimum: float
    maximum: float
    mean_to_ev_ratio: float
    within_tolerance: bool
    jackpot_rate: float        # fraction of trials landing the rarest entry
    pity_hits: int
    duplicate_conversions: int
    max_dry_streak: int        # longest run without a rare-or-better drop

    def summary(self) -> str:
        return (
            f"{self.quest_id}: trials={self.trials} analytic EV={self.analytic_ev:.2f} "
            f"mean={self.mean:.2f} (ratio {self.mean_to_ev_ratio:.3f}, "
            f"{'FAIR' if self.within_tolerance else 'UNFAIR'}) "
            f"CV={self.coefficient_of_variation:.3f} p50={self.p50:.2f} "
            f"p95={self.p95:.2f} jackpot={self.jackpot_rate:.2%} "
            f"max dry streak={self.max_dry_streak}"
        )

    def to_dict(self) -> dict:
        return {k: getattr(self, k) for k in self.__dataclass_fields__}


def _percentile(sorted_values: list[float], q: float) -> float:
    if not sorted_values:
        return 0.0
    idx = min(len(sorted_values) - 1, max(0, math.ceil(q * len(sorted_values)) - 1))
    return sorted_values[idx]


def simulate(
    spec: QuestSpec,
    trials: int = 10_000,
    seed: int = 0,
    pity: PityTracker | None = None,
    owned_item_ids: frozenset[str] | set[str] = frozenset(),
    config: ComposerConfig = DEFAULT_CONFIG,
    tolerance: float = 0.05,
) -> FairnessReport:
    """Monte Carlo-validate a quest's fairness with a seeded RNG.

    Never evaluate a loot table by its average alone: the report carries the
    p90/p95 the unluckiest players actually experience, the jackpot rate, and
    the longest dry streak. ``within_tolerance`` compares the simulated mean
    to the analytic EV (note: pity and duplicate conversion legitimately move
    realised pay off the analytic EV — that is their purpose, and the report
    counts both so the shift is explained, not hidden).
    """
    if trials < 1:
        raise ValueError("trials must be >= 1")
    rng = random.Random(seed)
    tracker = pity.clone() if pity is not None else None
    rarest_id = spec.loot_table.rarest.item_id

    totals: list[float] = []
    jackpots = pity_hits = duplicates = 0
    dry = max_dry = 0
    for _ in range(trials):
        roll = roll_rewards(spec, rng, pity=tracker,
                            owned_item_ids=owned_item_ids, config=config)
        totals.append(roll.total_value)
        if roll.loot.item_id == rarest_id:
            jackpots += 1
        pity_hits += roll.was_pity
        duplicates += roll.was_duplicate
        if roll.loot.rarity.tier >= Rarity.RARE.tier:
            dry = 0
        else:
            dry += 1
            max_dry = max(max_dry, dry)

    totals.sort()
    mean = sum(totals) / trials
    var = sum((t - mean) ** 2 for t in totals) / trials
    std = math.sqrt(var)
    ev = spec.expected_value()
    ratio = mean / ev if ev > 0 else 0.0
    return FairnessReport(
        quest_id=spec.quest_id,
        trials=trials,
        seed=seed,
        analytic_ev=ev,
        mean=mean,
        std=std,
        coefficient_of_variation=std / mean if mean > 0 else 0.0,
        p10=_percentile(totals, 0.10),
        p50=_percentile(totals, 0.50),
        p90=_percentile(totals, 0.90),
        p95=_percentile(totals, 0.95),
        minimum=totals[0],
        maximum=totals[-1],
        mean_to_ev_ratio=ratio,
        within_tolerance=abs(ratio - 1.0) <= tolerance,
        jackpot_rate=jackpots / trials,
        pity_hits=pity_hits,
        duplicate_conversions=duplicates,
        max_dry_streak=max_dry,
    )
