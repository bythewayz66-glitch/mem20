"""Tests for the elected-roster support in panel.py.

When the Teamz election finalizes, the tally writes elected-panel.json into
the dreams store and the panel becomes the fleet's vote, not an env preset.
These tests pin that behaviour without any network or real keys: llm.env_value
is monkeypatched the same way as the remote-preset tests, and the elected
file is a tmp_path JSON document in exactly the shape tally.py writes
(election_id / finalized_at / panel / providers / per_role).
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from mem20dreamz import panel as panel_mod


#: The all-DeepInfra outcome: every contested role won by DeepInfra and the
#: two uncontested roles are seated on DeepInfra by the ballot itself.
DEEPINFRA_PANEL = {
    "systems_inventor": "deepseek-ai/DeepSeek-V3.2",
    "skeptic": "Qwen/Qwen3-235B-A22B-Instruct-2507",
    "product": "meta-llama/Llama-3.3-70B-Instruct",
    "architect": "deepseek-ai/DeepSeek-V3",
    "researcher": "Qwen/Qwen3.8-27B",
    "implementer": "openai/gpt-oss-120b",
    "critic": "deepseek-ai/DeepSeek-V4.1-Flash",
    "synthesizer": "zai-org/GLM-5.2",
}

#: A mixed outcome: the contested roles went to OpenRouter :free, the two
#: uncontested roles stay on DeepInfra (the ballot seats them there).
MIXED_PANEL = {
    "systems_inventor": "nvidia/nemotron-3-ultra-550b-a55b:free",
    "skeptic": "baidu/ernie-5.5-flash-preview:free",
    "product": "nvidia/nemotron-3.5-lightning:free",
    "architect": "liquid/lfm-3-1.7b:free",
    "researcher": "recursive/flint-v1.0:free",
    "implementer": "openai/gpt-oss-120b",
    "critic": "nvidia/nemotron-3.5-super-vl:free",
    "synthesizer": "zai-org/GLM-5.2",
}
MIXED_PROVIDERS = {
    role: ("openrouter" if model.endswith(":free") else "deepinfra")
    for role, model in MIXED_PANEL.items()
}


def _env(monkeypatch, values):
    """Monkeypatch llm.env_value to return ``values`` (else the default)."""

    def fake_env_value(name, default=""):
        return values.get(name, default)

    monkeypatch.setattr(panel_mod.llm, "env_value", fake_env_value)


def _elected_doc(panel, providers, election_id="elect-20261203-001"):
    """A tally-shaped elected-panel document for the given roster."""
    return {
        "election_id": election_id,
        "date": "2026-12-03",
        "finalized_at": "2026-12-03T19:00:00+00:00",
        "panel": dict(panel),
        "providers": dict(providers),
        "per_role": {
            role: {
                "model": model,
                "provider": providers[role],
                "votes": 60,
                "margin": 12,
                "tie": False,
                "uncontested": role in ("implementer", "synthesizer"),
            }
            for role, model in panel.items()
        },
    }


def _write_elected(tmp_path, doc):
    path = tmp_path / "elected-panel.json"
    path.write_text(json.dumps(doc), encoding="utf-8")
    return str(path)


def _funded(monkeypatch, path, providers=("deepinfra", "openrouter")):
    """Point panel.py at ``path`` and fund the given providers' keys."""
    values = {panel_mod.ELECTED_PANEL_ENV: path}
    for provider in providers:
        values[panel_mod.PROVIDERS[provider]["key_env"]] = "funded"
    _env(monkeypatch, values)


def test_absent_elected_file_falls_back_to_the_default_preset(monkeypatch, tmp_path):
    """No election yet (tally 1/108): the panel is exactly today's default."""
    _env(monkeypatch, {
        panel_mod.ELECTED_PANEL_ENV: str(tmp_path / "no-such-file.json"),
    })
    assert panel_mod.panel() == list(panel_mod.PANEL)
    status = panel_mod.roster_status()
    assert status["election"] == {
        "elected": False, "election_id": None, "finalized_at": None, "source": None,
    }
    assert status["provider_effective"] == "local"
    assert all(not m["elected"] for m in status["members"])
    assert "Elected panel" not in status["caveat"]


def test_elected_panel_wins_over_the_requested_preset(monkeypatch, tmp_path):
    """The vote beats the env preset, even one that would fall back local."""
    path = _write_elected(
        tmp_path, _elected_doc(DEEPINFRA_PANEL, {r: "deepinfra" for r in DEEPINFRA_PANEL})
    )
    # A preset that would fall back to local on its own (gemini, unfunded).
    _env(monkeypatch, {
        panel_mod.ELECTED_PANEL_ENV: path,
        "MEM20_DREAM_PROVIDER": "gemini",
        "DEEPINFRA_API_KEY": "funded",
    })
    members = panel_mod.panel()
    assert len(members) == 8
    assert {m.role for m in members} == {m.role for m in panel_mod.PANEL}
    by_role = {m.role: m for m in members}
    for role, model in DEEPINFRA_PANEL.items():
        assert by_role[role].provider == "deepinfra", f"{role} should be deepinfra"
        assert by_role[role].model == model, f"{role} should be {model}"
    panel_mod.assert_roster_valid(members)
    status = panel_mod.roster_status()
    assert status["provider_effective"] == "elected"
    assert status["election"]["elected"] is True
    assert status["election"]["election_id"] == "elect-20261203-001"
    assert status["election"]["finalized_at"] == "2026-12-03T19:00:00+00:00"
    assert status["election"]["source"] == path
    assert status["filled_local_roles"] == []
    assert all(m["elected"] for m in status["members"])
    assert "Elected panel elect-20261203-001" in status["caveat"]


def test_elected_mixed_providers_keep_their_per_role_provider(monkeypatch, tmp_path):
    """Contested roles can sit on different providers than the uncontested."""
    path = _write_elected(tmp_path, _elected_doc(MIXED_PANEL, MIXED_PROVIDERS))
    _funded(monkeypatch, path)
    by_role = {m.role: m for m in panel_mod.panel()}
    for role, model in MIXED_PANEL.items():
        assert by_role[role].model == model
        assert by_role[role].provider == MIXED_PROVIDERS[role]
    panel_mod.assert_roster_valid(panel_mod.panel())
    status = panel_mod.roster_status()
    assert status["distinct_providers"] == 2
    assert status["distinct_models"] == 8


def test_elected_context_comes_from_the_remote_roster(monkeypatch, tmp_path):
    """An elected member's context is its verified table entry's context."""
    path = _write_elected(
        tmp_path, _elected_doc(DEEPINFRA_PANEL, {r: "deepinfra" for r in DEEPINFRA_PANEL})
    )
    _funded(monkeypatch, path)
    by_role = {m.role: m for m in panel_mod.panel()}
    assert by_role["systems_inventor"].context == 131_072
    assert by_role["skeptic"].context == 262_144


def test_elected_duplicate_model_raises(monkeypatch, tmp_path):
    """A model seated twice cannot be verified for both roles.

    REMOTE_ROSTERS verifies each model for exactly one role per provider,
    so a duplicated model is caught by the per-role verification before
    the distinct-model rule even runs; assert_roster_valid still runs
    underneath as the safety net for any future table that repeats a model.
    """
    panel = dict(DEEPINFRA_PANEL)
    panel["product"] = DEEPINFRA_PANEL["systems_inventor"]
    path = _write_elected(tmp_path, _elected_doc(panel, {r: "deepinfra" for r in panel}))
    _funded(monkeypatch, path)
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "unverified" in str(exc.value)
    assert "product" in str(exc.value)


def test_elected_unknown_provider_raises(monkeypatch, tmp_path):
    providers = {r: "deepinfra" for r in DEEPINFRA_PANEL}
    providers["critic"] = "nope"
    path = _write_elected(tmp_path, _elected_doc(DEEPINFRA_PANEL, providers))
    _funded(monkeypatch, path)
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "unknown provider" in str(exc.value)


def test_elected_unverified_pair_raises(monkeypatch, tmp_path):
    """A real provider with the wrong model for the role is not verified."""
    panel = dict(DEEPINFRA_PANEL)
    # The inventor's model, seated as the skeptic: deepinfra's skeptic entry
    # is Qwen3-235B, so this pair is not a verified entry for that role.
    panel["skeptic"] = "deepseek-ai/DeepSeek-V3.2"
    path = _write_elected(tmp_path, _elected_doc(panel, {r: "deepinfra" for r in panel}))
    _funded(monkeypatch, path)
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "unverified" in str(exc.value)


def test_elected_unknown_or_missing_role_raises(monkeypatch, tmp_path):
    panel = dict(DEEPINFRA_PANEL)
    panel["bogus"] = "deepseek-ai/DeepSeek-V3.2"
    providers = {r: "deepinfra" for r in panel}
    path = _write_elected(tmp_path, _elected_doc(panel, providers))
    _funded(monkeypatch, path)
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "unknown role" in str(exc.value)

    panel = {r: m for r, m in DEEPINFRA_PANEL.items() if r != "critic"}
    providers = {r: "deepinfra" for r in panel}
    path = _write_elected(tmp_path, _elected_doc(panel, providers))
    _funded(monkeypatch, path)
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "omits role" in str(exc.value)


def test_elected_malformed_file_raises(monkeypatch, tmp_path):
    path = tmp_path / "elected-panel.json"
    path.write_text("{not json", encoding="utf-8")
    _funded(monkeypatch, str(path))
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "unreadable" in str(exc.value)

    path.write_text(json.dumps({"panel": DEEPINFRA_PANEL}), encoding="utf-8")
    with pytest.raises(panel_mod.PanelConfigError) as exc:
        panel_mod.panel()
    assert "malformed" in str(exc.value)


def test_elected_unfunded_provider_fills_locally_and_says_so(monkeypatch, tmp_path):
    """A role whose elected provider has no key is filled, never dropped."""
    path = _write_elected(tmp_path, _elected_doc(MIXED_PANEL, MIXED_PROVIDERS))
    # Only OpenRouter funded: the two DeepInfra seats fill locally.
    _funded(monkeypatch, path, providers=("openrouter",))
    by_role = {m.role: m for m in panel_mod.panel()}
    assert len(by_role) == 8
    for role in ("implementer", "synthesizer"):
        assert by_role[role].provider.startswith("local-tiny"), f"{role} should fill local"
        assert by_role[role].model == panel_mod._LOCAL_BY_ROLE[role].model
    for role in ("systems_inventor", "skeptic", "product", "architect", "researcher", "critic"):
        assert by_role[role].provider == "openrouter", f"{role} should stay remote"
    status = panel_mod.roster_status()
    assert status["election"]["elected"] is True
    assert status["filled_local_roles"] == ["implementer", "synthesizer"]
    assert "implementer" in status["caveat"]
    elected_flags = {m["role"]: m["elected"] for m in status["members"]}
    assert elected_flags["systems_inventor"] is True
    assert elected_flags["implementer"] is False


def test_elected_members_keep_their_role_focus_and_temperature(monkeypatch, tmp_path):
    """The election changes where the model runs, not what the role does."""
    path = _write_elected(
        tmp_path, _elected_doc(DEEPINFRA_PANEL, {r: "deepinfra" for r in DEEPINFRA_PANEL})
    )
    _funded(monkeypatch, path)
    local = {m.role: m for m in panel_mod.PANEL}
    for member in panel_mod.panel():
        assert member.focus == local[member.role].focus
        assert member.temperature == local[member.role].temperature


def test_model_override_does_not_apply_to_the_elected_roster(monkeypatch, tmp_path):
    """A manual override must not silently undo the fleet's vote."""
    path = _write_elected(
        tmp_path, _elected_doc(DEEPINFRA_PANEL, {r: "deepinfra" for r in DEEPINFRA_PANEL})
    )
    _env(monkeypatch, {
        panel_mod.ELECTED_PANEL_ENV: path,
        "DEEPINFRA_API_KEY": "funded",
        "MEM20_DREAM_MODEL": "critic=deepseek-ai/DeepSeek-V3.2",
    })
    by_role = {m.role: m for m in panel_mod.panel()}
    assert by_role["critic"].model == "deepseek-ai/DeepSeek-V4.1-Flash"
