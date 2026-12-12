#!/usr/bin/env python3
"""Regression tests for scripts/audit_market_claims.py (issue #451).

The audit went permanently red on figures that were not false claims but
auditor misbindings. These tests pin both directions: every misbinding
shape from #451 is no longer reported, and a genuinely wrong figure in
each binding shape still is.
"""

import importlib.util
import pathlib
import sys

_SPEC = importlib.util.spec_from_file_location(
    "audit_market_claims", pathlib.Path(__file__).with_name("audit_market_claims.py")
)
audit = importlib.util.module_from_spec(_SPEC)
sys.modules[_SPEC.name] = audit
_SPEC.loader.exec_module(audit)


def statuses(line: str) -> dict[str, str]:
    return {
        layer: audit.classify(layer, value)[0]
        for (_, layer), (_figure, value) in audit.claims_in_line(line).items()
    }


# --- genuine mismatches must still be caught -------------------------------

def test_wrong_token_first_figure_is_mismatch():
    assert statuses("Our SAM is $1.28B this year.") == {"SAM": "MISMATCH"}


def test_wrong_figure_first_is_mismatch():
    assert statuses("A $14,400 SOM is the plan.") == {"SOM": "MISMATCH"}


def test_wrong_acv_is_mismatch():
    assert statuses("Blended ACV of $4,500 across the book.") == {"ACV": "MISMATCH"}


def test_house_figures_match():
    line = "TAM $1.28B / SAM $282M / SOM $1.68M, blended ACV $14,000."
    assert statuses(line) == {
        "TAM": "MATCH", "SAM": "MATCH", "SOM": "MATCH", "ACV": "MATCH",
    }


# --- #451 misbindings must not be reported ---------------------------------

def test_figure_bound_to_one_layer_not_rebound_to_next():
    # DIARY.md / published daily report shape: $1.68M is SOM's figure, the
    # ACV figure follows its own token.
    line = "TAM $1.28B / SAM $282M / SOM $1.68M, blended ACV $14,000."
    assert "MISMATCH" not in statuses(line).values()


def test_signed_figure_is_delta_not_level():
    line = "the largest deviation is +$28,000 (+1.67% of SOM), not +$10,000."
    assert statuses(line) == {}


def test_delta_verb_governs_figure():
    line = "A 1-point shift costs **$120 of ACV** and **$14,400 of SOM**."
    assert statuses(line) == {}


def test_clause_break_separates_figure_from_token():
    line = "## F1 - The ceiling is $4,500, and the ACV is 3.11x above it"
    assert statuses(line) == {}


def test_sensitivity_band_row_is_scenario():
    line = 'emitted,band_-20%,"$11,200 ( -20%)  SOM   $1,344,000  GP $830,400"'
    assert statuses(line) == {}


def test_band_endpoints_are_scenario():
    line = 'emitted,lr_band_som,"SOM across the band: $1,678,000 to $1,708,000"'
    assert statuses(line) == {}


def test_integer_book_derivation_is_scenario():
    line = 'emitted,lr_book_8714145,"87/14/14/5 -> blend $13,983.33, SOM $1,678,000"'
    assert statuses(line) == {}


def test_negated_assertion_is_forbidden_figure_not_claim():
    line = 'check("brief names NO alternate TAM", "$1.24B" not in md, True)'
    assert audit._NEGATED_ASSERTION.search(line)
