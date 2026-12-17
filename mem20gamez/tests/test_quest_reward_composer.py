"""Tests for mem20dynamicquestrewardcomposerz (quest_reward_composer).

Stdlib-only module: these tests must collect and pass without numpy/torch.
"""
from __future__ import annotations

import math
import random

import pytest

from mem20gamez.quest_reward_composer import (
    ComposerConfig,
    DDAAdjuster,
    LootEntry,
    LootTable,
    PityTracker,
    QuestType,
    Rarity,
    compose_quest,
    convert_duplicate,
    difficulty_multiplier,
    difficulty_parameters,
    farming_multiplier,
    level_scale,
    roll_rewards,
    simulate,
    target_expected_value,
    validate_quest,
)

ALL_TYPES = list(QuestType)


# ---------------------------------------------------------------- typology / EV

@pytest.mark.parametrize("qtype", ALL_TYPES)
def test_ev_equals_target_exactly(qtype):
    q = compose_quest(0.5, 10, 15, qtype, seed=42)
    assert q.expected_value() == pytest.approx(q.target_ev, rel=1e-9)
    assert validate_quest(q) == ()


@pytest.mark.parametrize("qtype", ALL_TYPES)
def test_loot_probabilities_sum_to_one(qtype):
    q = compose_quest(0.7, 5, 20, qtype, seed=3)
    assert sum(e.probability for e in q.loot_table.entries) == pytest.approx(1.0)


def test_grind_is_low_variance_hero_is_high_variance():
    grind = compose_quest(0.5, 10, 15, "grind", seed=42)
    hero = compose_quest(0.5, 10, 15, "hero", seed=42)
    assert grind.coefficient_of_variation() < 0.25
    assert hero.coefficient_of_variation() > 0.7
    assert hero.coefficient_of_variation() > 3 * grind.coefficient_of_variation()


@pytest.mark.parametrize("qtype", ALL_TYPES)
@pytest.mark.parametrize("difficulty", [0.0, 0.25, 0.5, 0.75, 1.0])
def test_cv_never_exceeds_type_cap(qtype, difficulty):
    q = compose_quest(difficulty, 20, 30, qtype, seed=99)
    assert validate_quest(q) == ()  # includes the CV-cap constraint


def test_target_ev_grows_with_time_difficulty_and_level():
    base, _ = target_expected_value(0.5, 10, 15, "grind")
    assert target_expected_value(0.5, 10, 30, "grind")[0] == pytest.approx(2 * base)
    assert target_expected_value(0.9, 10, 15, "grind")[0] > base
    assert target_expected_value(0.1, 10, 15, "grind")[0] < base
    assert target_expected_value(0.5, 20, 15, "grind")[0] > base


def test_difficulty_multiplier_endpoints_and_monotonic():
    assert difficulty_multiplier(0.0) == pytest.approx(0.6)
    assert difficulty_multiplier(1.0) == pytest.approx(2.0)
    vals = [difficulty_multiplier(d / 10) for d in range(11)]
    assert vals == sorted(vals)


def test_level_scale_geometric_and_capped():
    assert level_scale(1) == 1.0
    assert level_scale(11) == pytest.approx(1.07 ** 10)
    assert level_scale(500) == ComposerConfig().max_level_scale


def test_hero_pays_more_than_grind_same_inputs():
    hero = compose_quest(0.5, 10, 15, "hero", seed=1)
    grind = compose_quest(0.5, 10, 15, "grind", seed=1)
    assert hero.expected_value() > grind.expected_value()


def test_event_is_currency_heavy():
    event = compose_quest(0.5, 10, 15, "event", seed=1)
    assert event.currency / event.expected_value() > 0.4


# ---------------------------------------------------------------- determinism

def test_deterministic_seeded_generation():
    a = compose_quest(0.5, 10, 15, "hero", seed=42)
    b = compose_quest(0.5, 10, 15, "hero", seed=42)
    assert a == b
    assert a.quest_id == b.quest_id


def test_different_seed_different_quest_same_ev():
    a = compose_quest(0.5, 10, 15, "hero", seed=42)
    b = compose_quest(0.5, 10, 15, "hero", seed=43)
    assert a.quest_id != b.quest_id
    assert a.loot_table != b.loot_table
    assert a.expected_value() == pytest.approx(b.expected_value())


# ---------------------------------------------------------------- anti-farming / caps

def test_inflation_cap_binds_at_max_difficulty_hero():
    q = compose_quest(1.0, 1, 10, "hero", seed=1)
    assert q.capped is True
    assert q.ev_per_minute() == pytest.approx(ComposerConfig().max_ev_per_minute)


def test_inflation_cap_does_not_bind_normal_quest():
    q = compose_quest(0.5, 10, 15, "grind", seed=1)
    assert q.capped is False


def test_farming_multiplier_diminishing_with_floor():
    assert farming_multiplier(0) == 1.0
    assert farming_multiplier(4) == pytest.approx(0.5)
    assert farming_multiplier(10_000) == 0.2
    vals = [farming_multiplier(n) for n in range(20)]
    assert vals == sorted(vals, reverse=True)


def test_repeats_reduce_composed_ev():
    fresh = compose_quest(0.5, 10, 15, "grind", seed=1)
    farmed = compose_quest(0.5, 10, 15, "grind", seed=1, repeats_today=4)
    assert farmed.expected_value() == pytest.approx(0.5 * fresh.expected_value())


# ---------------------------------------------------------------- loot math

def test_loot_table_ev_and_variance_hand_computed():
    table = LootTable(entries=(
        LootEntry("a", Rarity.COMMON, 0.75, 100.0),
        LootEntry("b", Rarity.RARE, 0.25, 300.0),
    ))
    assert table.expected_value() == pytest.approx(150.0)
    # E[v^2] = .75*10000 + .25*90000 = 30000; var = 30000 - 22500
    assert table.variance() == pytest.approx(7500.0)
    assert table.std() == pytest.approx(math.sqrt(7500.0))


def test_loot_table_rejects_bad_probabilities():
    with pytest.raises(ValueError):
        LootTable(entries=(LootEntry("a", Rarity.COMMON, 0.5, 10.0),))


def test_duplicate_conversion():
    entry = LootEntry("a", Rarity.EPIC, 0.05, 400.0)
    assert convert_duplicate(entry) == pytest.approx(100.0)
    assert convert_duplicate(entry, ComposerConfig(duplicate_conversion_rate=0.5)) == 200.0


def test_roll_rewards_duplicate_converts_to_currency():
    q = compose_quest(0.5, 10, 15, "hero", seed=42)
    owned = frozenset(e.item_id for e in q.loot_table.entries)
    roll = roll_rewards(q, random.Random(0), owned_item_ids=owned)
    assert roll.was_duplicate is True
    assert roll.converted_currency == pytest.approx(0.25 * roll.loot.value)
    assert roll.total_value == pytest.approx(
        q.xp * q.xp_value + q.currency + roll.converted_currency
    )


def test_roll_rewards_total_value_consistent():
    q = compose_quest(0.5, 10, 15, "challenge", seed=7)
    rng = random.Random(5)
    for _ in range(200):
        roll = roll_rewards(q, rng)
        assert roll.total_value == pytest.approx(
            q.xp * q.xp_value + roll.currency + roll.loot.value
        )
        assert roll.xp == q.xp


# ---------------------------------------------------------------- pity

def test_pity_probability_flat_then_ramp_then_guarantee():
    p = PityTracker(base_rate=0.02, soft_start=40, ramp=0.02, hard_pity=80)
    assert p.probability(0) == 0.02
    assert p.probability(39) == 0.02
    assert p.probability(40) == pytest.approx(0.04)
    assert p.probability(60) > p.probability(50) > p.probability(40)
    assert p.probability(79) == 1.0  # hard pity on the 80th attempt


def test_pity_hard_guarantee_always_fires():
    p = PityTracker(base_rate=0.001, soft_start=5, ramp=0.0, hard_pity=10, counter=9)
    assert p.roll(random.Random(123)) is True
    assert p.counter == 0


def test_pity_counter_resets_on_success_and_climbs_on_failure():
    p = PityTracker()
    p.record(False)
    p.record(False)
    assert p.counter == 2
    p.record(True)
    assert p.counter == 0


def test_pity_consolidated_rate_exceeds_base_rate():
    p = PityTracker()
    assert p.expected_attempts() < 1.0 / p.base_rate  # pity shortens the chase
    assert p.consolidated_rate() > p.base_rate
    # No pity at all (hard pity effectively infinite, no ramp): E -> 1/p.
    bare = PityTracker(base_rate=0.02, soft_start=9999, ramp=0.0, hard_pity=10000)
    assert bare.expected_attempts() == pytest.approx(50.0, rel=0.01)


def test_pity_bounds_dry_streak_in_simulation():
    q = compose_quest(0.5, 10, 15, "grind", seed=42)  # rare only ~5%
    bare = simulate(q, trials=5000, seed=7)
    protected = simulate(q, trials=5000, seed=7,
                         pity=PityTracker(base_rate=0.0 + 1e-9, soft_start=20,
                                          ramp=0.05, hard_pity=30))
    assert protected.max_dry_streak <= 30
    assert protected.max_dry_streak < bare.max_dry_streak
    assert protected.pity_hits > 0


def test_pity_validation():
    with pytest.raises(ValueError):
        PityTracker(base_rate=0.0)
    with pytest.raises(ValueError):
        PityTracker(soft_start=80, hard_pity=80)


# ---------------------------------------------------------------- DDA

def test_dda_rises_on_wins_falls_on_losses():
    d = DDAAdjuster(difficulty=0.5)
    for _ in range(20):
        d.update(True)
    assert d.difficulty > 0.5
    for _ in range(40):
        d.update(False)
    assert d.difficulty < 0.5


def test_dda_is_bounded():
    d = DDAAdjuster(difficulty=0.5, min_difficulty=0.05, max_difficulty=0.95)
    for _ in range(500):
        d.update(True)
    assert d.difficulty == 0.95
    for _ in range(1000):
        d.update(False)
    assert d.difficulty == 0.05


def test_dda_step_is_rate_limited():
    d = DDAAdjuster(difficulty=0.5, max_step=0.05, ema_alpha=1.0)
    before = d.difficulty
    d.update(True)
    assert d.difficulty - before <= 0.05 + 1e-12


def test_dda_deadband_ignores_on_target_performance():
    d = DDAAdjuster(difficulty=0.5, target_success=0.65)
    for _ in range(50):
        d.update_performance(0.65)
    assert d.difficulty == 0.5


def test_dda_feeds_compose_quest():
    d = DDAAdjuster(difficulty=0.8)
    q = compose_quest(None, 10, 15, "challenge", seed=1, dda=d)
    assert q.difficulty == 0.8
    with pytest.raises(ValueError):
        compose_quest(None, 10, 15, "challenge", seed=1)


def test_difficulty_parameters_no_knob_reaches_zero():
    for d in (0.0, 0.5, 1.0):
        params = difficulty_parameters(d)
        assert all(v > 0 for v in params.values() if v != params["assist_strength"])
        assert params["time_limit_mult"] >= 0.8
    hard, easy = difficulty_parameters(1.0), difficulty_parameters(0.0)
    assert hard["enemy_hp_mult"] > easy["enemy_hp_mult"]
    assert hard["time_limit_mult"] < easy["time_limit_mult"]


# ---------------------------------------------------------------- Monte Carlo

@pytest.mark.parametrize("qtype", ALL_TYPES)
def test_simulate_mean_matches_analytic_ev(qtype):
    q = compose_quest(0.5, 10, 15, qtype, seed=42)
    report = simulate(q, trials=20000, seed=7)
    assert report.within_tolerance is True
    assert report.mean == pytest.approx(report.analytic_ev, rel=0.05)
    assert report.p10 <= report.p50 <= report.p90 <= report.p95
    assert report.minimum <= report.p10
    assert report.maximum >= report.p95


def test_simulate_is_deterministic_for_seed():
    q = compose_quest(0.5, 10, 15, "hero", seed=42)
    assert simulate(q, trials=2000, seed=7) == simulate(q, trials=2000, seed=7)


def test_simulate_jackpot_rate_near_table_probability():
    q = compose_quest(0.5, 10, 15, "hero", seed=42)
    report = simulate(q, trials=20000, seed=11)
    assert report.jackpot_rate == pytest.approx(
        q.loot_table.rarest.probability, abs=0.01
    )


def test_simulate_duplicates_reduce_realised_pay():
    q = compose_quest(0.5, 10, 15, "hero", seed=42)
    owned = frozenset(e.item_id for e in q.loot_table.entries)
    report = simulate(q, trials=5000, seed=7, owned_item_ids=owned)
    assert report.duplicate_conversions == 5000
    assert report.mean < report.analytic_ev


# ---------------------------------------------------------------- validation / errors

def test_invalid_inputs_rejected():
    with pytest.raises(ValueError):
        compose_quest(1.5, 10, 15, "grind", seed=1)
    with pytest.raises(ValueError):
        compose_quest(-0.1, 10, 15, "grind", seed=1)
    with pytest.raises(ValueError):
        compose_quest(0.5, 0, 15, "grind", seed=1)
    with pytest.raises(ValueError):
        compose_quest(0.5, 10, 0, "grind", seed=1)
    with pytest.raises(ValueError):
        compose_quest(0.5, 10, 15, "raid", seed=1)
    with pytest.raises(ValueError):
        ComposerConfig(base_ev_per_minute=0)
    with pytest.raises(ValueError):
        DDAAdjuster(difficulty=0.99, max_difficulty=0.95)


def test_quest_type_string_coercion_case_insensitive():
    q = compose_quest(0.5, 10, 15, "HERO", seed=1)
    assert q.quest_type is QuestType.HERO


def test_validate_quest_catches_tampered_spec():
    from dataclasses import replace

    q = compose_quest(0.5, 10, 15, "grind", seed=42)
    inflated = replace(q, currency=q.currency * 10)
    violations = validate_quest(inflated)
    assert any("EV" in v for v in violations)
    assert any("inflation cap" in v for v in violations)


def test_to_dict_is_json_serialisable():
    import json

    q = compose_quest(0.5, 10, 15, "event", seed=42)
    payload = json.loads(json.dumps(q.to_dict()))
    assert payload["quest_type"] == "event"
    assert payload["loot_table"][0]["rarity"] == "common"
    report = simulate(q, trials=100, seed=1)
    json.loads(json.dumps(report.to_dict()))
    assert "FAIR" in report.summary() or "UNFAIR" in report.summary()
