"""P16: the MSPaint floor, redefined as an agent-only acceptance floor.

Jesse redefined P16 on Dec 11, 2026: the eight criteria in
PROPOSAL.md section 5 are judged by an agent working through the
protocol, not by a human at a canvas.  The judge is
tools/p16_acceptance.py; it drives the real binary through JSON-RPC,
counts interactions, and reports every criterion separately.  These
tests run that harness once and assert each criterion on its own
measured evidence, so an aggregate pass cannot hide a failure.
"""
from __future__ import annotations

import importlib.util
import json
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
HARNESS = ROOT / "tools" / "p16_acceptance.py"


def _load_harness():
    spec = importlib.util.spec_from_file_location("p16_acceptance", HARNESS)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.fixture(scope="module")
def report(binary, tmp_path_factory):
    harness = _load_harness()
    work = tmp_path_factory.mktemp("p16")
    return harness.run_acceptance(binary=binary, work=work)


def _criterion(report, number):
    matches = [c for c in report["criteria"] if c["criterion"] == number]
    assert len(matches) == 1
    return matches[0]


def test_p16_report_covers_all_eight_criteria(report):
    assert [c["criterion"] for c in report["criteria"]] == list(range(1, 9))
    for criterion in report["criteria"]:
        assert criterion["original"]
        assert criterion["agent_translation"]
        assert criterion["evidence"]


def test_p16_criterion_1_under_five_interactions(report):
    c = _criterion(report, 1)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["interaction_count"] < 5
    assert c["evidence"]["glb_magic"] == "glTF"


def test_p16_criterion_2_zero_vocabulary_default_path(report):
    c = _criterion(report, 2)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["banned_hits"] == []


def test_p16_criterion_3_prompt_returns_visible_result(report):
    c = _criterion(report, 3)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["render"]["red_dominant_pixels"] > 20
    assert c["evidence"]["render"]["blue_dominant_pixels"] > 20


def test_p16_criterion_4_plain_failure_one_fix(report):
    c = _criterion(report, 4)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["failures"] == []
    assert len(c["evidence"]["samples"]) >= 15


def test_p16_criterion_5_depth_one_step_away(report):
    c = _criterion(report, 5)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["interactions"][2] == "ux_progressive"


def test_p16_criterion_6_undo_is_total_and_narrated(report):
    c = _criterion(report, 6)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["mutations"] == 85
    assert c["evidence"]["objects_after_undo"] == 0
    assert c["evidence"]["narrations"] == 85


def test_p16_criterion_7_entry_paths_byte_identical(report):
    c = _criterion(report, 7)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["prompt_sha256"] == c["evidence"]["explicit_sha256"]


def test_p16_criterion_8_session_handoff_no_state_loss(report):
    c = _criterion(report, 8)
    assert c["passed"], json.dumps(c, indent=2)
    assert c["evidence"]["markers_after_handoff"] == 1
    assert c["evidence"]["undo_after_handoff"]
    assert c["evidence"]["journal_entries_after_handoff"] > 0
    assert c["evidence"]["handed_sha256"] == c["evidence"]["direct_sha256"]
    assert c["evidence"]["scene_equal_to_uninterrupted"] is True


def test_p16_floor_passes_as_a_whole(report):
    assert report["passed"] is True, json.dumps(report, indent=2)
