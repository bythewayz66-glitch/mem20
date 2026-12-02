"""Tests for the remote-provider panel presets (MEM20_DREAM_PROVIDER).

The remote backend moves dream inference off the local CPU onto keyed remote
providers, with the local transformers panel kept as the default and the
fallback. These tests pin the selection rules without any network or real
keys: llm.env_value is monkeypatched to return the requested provider and
funded keys, exactly like the existing key-lookup tests.
"""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from mem20dreamz import panel as panel_mod
from verify_panel_reference import REMOTE_VERIFIED  # type: ignore


def _env(monkeypatch, values):
    """Monkeypatch llm.env_value to return ``values`` (else the default)."""

    def fake_env_value(name, default=""):
        return values.get(name, default)

    monkeypatch.setattr(panel_mod.llm, "env_value", fake_env_value)


def test_remote_roster_tables_hold_only_verified_models():
    """A table may only name a model proven to answer (REMOTE_VERIFIED).

    This is the gate that catches a roster edit introducing an unverified
    model: the edit must either verify the model first or leave it out, and
    the role falls back to its local member instead of breaking the run.
    """
    for provider, table in panel_mod.REMOTE_ROSTERS.items():
        for role, (model, _context) in table.items():
            assert model in REMOTE_VERIFIED, (
                f"{provider} role {role} names {model}, never verified answering"
            )


def test_remote_roster_tables_have_no_duplicate_models():
    for provider, table in panel_mod.REMOTE_ROSTERS.items():
        models = [model for model, _ in table.values()]
        assert len(models) == len(set(models)), f"{provider} repeats a model"
        roles = list(table)
        assert len(roles) == len(set(roles)), f"{provider} repeats a role"


def test_remote_roster_tables_cover_only_known_roles():
    known = {m.role for m in panel_mod.PANEL}
    for provider, table in panel_mod.REMOTE_ROSTERS.items():
        assert set(table) <= known, f"{provider} names a role the panel lacks"


def test_remote_preset_returns_eight_members_with_filled_roles(monkeypatch):
    """A preset is never incomplete: unverified roles fall back locally."""
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded"})
    members = panel_mod.panel()
    assert len(members) == 8
    assert {m.role for m in members} == {m.role for m in panel_mod.PANEL}
    panel_mod.assert_roster_valid(members)
    by_role = {m.role: m for m in members}
    # The five verified Gemini roles are remote; the rest are local fills.
    for role in ("systems_inventor", "skeptic", "product", "architect", "researcher"):
        assert by_role[role].provider == "gemini", f"{role} should be remote"
    for role in ("implementer", "critic", "synthesizer"):
        assert by_role[role].provider.startswith("local-tiny"), f"{role} should be local fill"


def test_writers_are_remote_on_a_remote_preset(monkeypatch):
    """The 16,000-token writers are the whole point of going remote."""
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded"})
    writers = panel_mod.panel()[:3]
    assert all(m.provider == "gemini" for m in writers)
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "deepinfra", "DEEPINFRA_API_KEY": "funded"})
    writers = panel_mod.panel()[:3]
    assert all(m.provider == "deepinfra" for m in writers)


def test_deepinfra_preset_is_fully_remote(monkeypatch):
    """All eight DeepInfra roles were verified, so nothing fills locally."""
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "deepinfra", "DEEPINFRA_API_KEY": "funded"})
    members = panel_mod.panel()
    assert len(members) == 8
    assert all(m.provider == "deepinfra" for m in members)
    assert panel_mod.roster_status()["filled_local_roles"] == []


def test_unfunded_named_provider_falls_back_to_local_and_says_so(monkeypatch):
    """A named provider with no key must not break the idle timer."""
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "gemini"})
    members = panel_mod.panel()
    assert {m.provider for m in members} == {m.provider for m in panel_mod.PANEL}
    status = panel_mod.roster_status()
    assert status["provider_requested"] == "gemini"
    assert status["provider_effective"] == "local"
    assert "gemini" in status["fallback_reason"]
    assert "not funded" in status["fallback_reason"]


def test_auto_takes_the_first_funded_remote_provider(monkeypatch):
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "auto", "DEEPINFRA_API_KEY": "funded"})
    assert panel_mod.roster_status()["provider_effective"] == "deepinfra"
    _env(monkeypatch, {
        "MEM20_DREAM_PROVIDER": "auto",
        "GEMINI_API_KEY": "funded", "DEEPINFRA_API_KEY": "funded",
    })
    assert panel_mod.roster_status()["provider_effective"] == "gemini"
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "auto"})
    status = panel_mod.roster_status()
    assert status["provider_effective"] == "local"
    assert "no remote provider funded" in status["fallback_reason"]


def test_unknown_provider_raises_instead_of_silently_running_local(monkeypatch):
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "nope"})
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "unknown" in str(exc.value)


def test_local_is_the_default_with_no_env(monkeypatch):
    _env(monkeypatch, {})
    assert panel_mod.dream_provider() == "local"
    assert panel_mod.panel() == list(panel_mod.PANEL)


def test_model_override_by_role_and_bare_model(monkeypatch):
    """MEM20_DREAM_MODEL: role=model pairs; a bare id is the inventor."""
    _env(monkeypatch, {
        "MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded",
        "MEM20_DREAM_MODEL": "critic=gemini-3.8-flash",
    })
    by_role = {m.role: m for m in panel_mod.panel()}
    assert by_role["critic"].provider == "gemini"
    assert by_role["critic"].model == "gemini-3.8-flash"
    assert "critic" not in panel_mod.roster_status()["filled_local_roles"]
    _env(monkeypatch, {
        "MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded",
        "MEM20_DREAM_MODEL": "gemini-3.8-flash",
    })
    by_role = {m.role: m for m in panel_mod.panel()}
    assert by_role["systems_inventor"].model == "gemini-3.8-flash"


def test_model_override_rejecting_unknown_role(monkeypatch):
    _env(monkeypatch, {
        "MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded",
        "MEM20_DREAM_MODEL": "bogus=gemini-3.8-flash",
    })
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "unknown role" in str(exc.value)


def test_model_override_that_duplicates_a_model_raises(monkeypatch):
    """The distinct-model rule still applies to overrides."""
    _env(monkeypatch, {
        "MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded",
        "MEM20_DREAM_MODEL": "product=gemini-3.5-flash-lite",
    })
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "distinct-model rule violated" in str(exc.value)


def test_roster_status_names_the_filled_roles(monkeypatch):
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded"})
    status = panel_mod.roster_status()
    assert status["provider_requested"] == "gemini"
    assert status["provider_effective"] == "gemini"
    assert status["fallback_reason"] == ""
    assert status["filled_local_roles"] == ["implementer", "critic", "synthesizer"]
    assert "implementer" in status["caveat"]


def test_remote_members_keep_their_role_focus_and_temperature(monkeypatch):
    """Going remote changes where the model runs, not what the role does."""
    _env(monkeypatch, {"MEM20_DREAM_PROVIDER": "gemini", "GEMINI_API_KEY": "funded"})
    local = {m.role: m for m in panel_mod.PANEL}
    for member in panel_mod.panel():
        if member.provider == "gemini":
            assert member.focus == local[member.role].focus
            assert member.temperature == local[member.role].temperature
