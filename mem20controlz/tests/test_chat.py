"""Admin chat tests: the control plane's Talk-to-mem20 surface.

The LLM, the panel and the memory engine are fakes here: what these tests
prove is the wiring - auth gating, validation, transcript storage, history
carried into the next call, memory labelled honestly, and a failed reply
storing nothing. The real model call is verified against the live service,
not in a unit test.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path
from types import SimpleNamespace

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

PASSWORD = "test-chat-password"
SECRET = "test-chat-secret"


@pytest.fixture(autouse=True)
def _hermetic_secrets(monkeypatch, tmp_path):
    """Point the auth module at a temp secrets file, as test_auth_app does."""
    from mem20controlz import auth

    path = tmp_path / "control.env"
    path.write_text(
        f"MEM20_CONTROL_PASSWORD={PASSWORD}\nMEM20_CONTROL_SECRET={SECRET}\n"
    )
    monkeypatch.setattr(auth, "SECRETS_FILE", str(path))
    for key in (
        "MEM20_CONTROL_PASSWORD",
        "CONTROL_ADMIN_PASSWORD",
        "MEM20_CONTROL_SECRET",
        "CONTROL_SESSION_SECRET",
    ):
        monkeypatch.delenv(key, raising=False)


@pytest.fixture()
def client(monkeypatch, tmp_path):
    monkeypatch.setenv("CONTROL_TRUST_CF_ACCESS", "0")

    import mem20controlz.registry as registry_mod

    monkeypatch.setattr(
        registry_mod,
        "registry",
        lambda **k: {"panels": [], "counts": {}, "total": 0},
    )

    from fastapi.testclient import TestClient

    from mem20controlz.app import app, clear_registry_cache

    clear_registry_cache()
    return TestClient(app)


@pytest.fixture()
def logged_in(client):
    response = client.post("/api/auth/login", json={"password": PASSWORD})
    assert response.status_code == 200
    return client


class _FakeLLMError(RuntimeError):
    pass


@pytest.fixture()
def fakes(monkeypatch, tmp_path):
    """Fake LLM, panel and memory behind the chat module's loaders."""
    from mem20controlz import chat as chat_mod

    monkeypatch.setattr(chat_mod, "CHAT_ROOT", str(tmp_path / "chat"))

    calls: list[dict] = []
    remembered: list[dict] = []

    class _FakeLLM:
        LLMError = _FakeLLMError

        def chat_with_info(self, messages, **kwargs):
            calls.append({"messages": messages, "kwargs": kwargs})
            if getattr(self, "fail", False):
                raise _FakeLLMError("every provider failed: fake outage")
            return ("mem20 says hello", "fake-provider", "fake-model")

    fake_llm = _FakeLLM()
    monkeypatch.setattr(chat_mod, "_llm_module", lambda: fake_llm)

    member = SimpleNamespace(
        role="systems_inventor",
        provider="fake-panel",
        model="fake-panel-model",
        resolved_base=lambda: "https://fake-panel.invalid/v1",
    )
    fake_panel = SimpleNamespace(
        by_role=lambda role: member,
        _key_for=lambda provider: "fake-panel-key",
    )
    monkeypatch.setattr(chat_mod, "_panel_module", lambda: fake_panel)

    fake_memory = SimpleNamespace(
        recall_hybrid=lambda query, k=5: [
            {
                "content": "Jesse founded mem20",
                "epistemic_status": "observed",
                "source": "test",
            }
        ],
        remember=lambda **kwargs: remembered.append(kwargs) or {"id": "fake-id"},
    )
    monkeypatch.setattr(chat_mod, "_memory_module", lambda: fake_memory)

    return SimpleNamespace(
        calls=calls, remembered=remembered, llm=fake_llm, chat=chat_mod
    )


def test_chat_requires_login(client):
    response = client.post("/api/chat", json={"message": "hello"})
    assert response.status_code == 401


def test_chat_refuses_an_empty_message(logged_in):
    response = logged_in.post("/api/chat", json={"message": "   "})
    assert response.status_code == 422


def test_chat_answers_and_stores_both_turns(logged_in, fakes, tmp_path):
    response = logged_in.post("/api/chat", json={"message": "who founded mem20?"})
    assert response.status_code == 200
    body = response.json()
    assert body["reply"] == "mem20 says hello"
    assert body["model"] == "fake-model"
    assert body["provider"] == "fake-provider"
    assert body["latency_s"] >= 0
    assert body["memory"]["facts_used"] == 1
    assert body["memory"]["stored"] is True
    assert body["turns"] == 2

    # The transcript is on disk: one JSONL file, two lines.
    files = list((tmp_path / "chat").glob("*.jsonl"))
    assert len(files) == 1
    lines = [json.loads(line) for line in files[0].read_text().splitlines()]
    assert [line["role"] for line in lines] == ["user", "mem20"]
    assert lines[0]["content"] == "who founded mem20?"
    assert lines[1]["content"] == "mem20 says hello"
    assert lines[1]["model"] == "fake-model"

    # Both turns reached memory, labelled honestly: his words are
    # user_stated, the model's words are agent_generated.
    assert len(fakes.remembered) == 2
    assert fakes.remembered[0]["epistemic_status"] == "user_stated"
    assert fakes.remembered[0]["actor"] == "jesse"
    assert fakes.remembered[1]["epistemic_status"] == "agent_generated"
    assert fakes.remembered[1]["actor"] == "mem20"

    # The model was called on the panel's voice, with memory in the prompt.
    assert fakes.calls[0]["kwargs"]["model"] == "fake-panel-model"
    assert fakes.calls[0]["kwargs"]["base_url"] == "https://fake-panel.invalid/v1"
    system = fakes.calls[0]["messages"][0]["content"]
    assert "Jesse founded mem20" in system


def test_chat_carries_history_into_the_next_call(logged_in, fakes):
    first = logged_in.post("/api/chat", json={"message": "first question"})
    conversation_id = first.json()["conversation_id"]
    second = logged_in.post(
        "/api/chat",
        json={"message": "second question", "conversation_id": conversation_id},
    )
    assert second.status_code == 200
    assert second.json()["turns"] == 4
    messages = fakes.calls[1]["messages"]
    texts = [m.get("content", "") for m in messages]
    assert any("first question" in t for t in texts)
    assert any("mem20 says hello" in t for t in texts)
    assert any("second question" in t for t in texts)


def test_chat_lists_and_loads_conversations(logged_in, fakes):
    created = logged_in.post("/api/chat", json={"message": "list me"})
    conversation_id = created.json()["conversation_id"]

    listing = logged_in.get("/api/chat")
    assert listing.status_code == 200
    assert listing.json()["total"] == 1
    assert listing.json()["conversations"][0]["conversation_id"] == conversation_id
    assert listing.json()["conversations"][0]["turns"] == 2

    detail = logged_in.get(f"/api/chat/{conversation_id}")
    assert detail.status_code == 200
    assert len(detail.json()["turns"]) == 2


def test_chat_unknown_conversation_is_404(logged_in):
    assert logged_in.get("/api/chat/no-such-chat").status_code == 404
    response = logged_in.post(
        "/api/chat", json={"message": "hi", "conversation_id": "no-such-chat"}
    )
    assert response.status_code == 404


def test_chat_failed_reply_stores_nothing(logged_in, fakes, tmp_path):
    fakes.llm.fail = True
    response = logged_in.post("/api/chat", json={"message": "will this fail?"})
    assert response.status_code == 503
    assert "mem20 could not answer" in response.json()["detail"]
    assert not list((tmp_path / "chat").glob("*.jsonl"))
    assert fakes.remembered == []


def test_chat_answers_when_recall_is_down(logged_in, fakes, monkeypatch):
    from mem20controlz import chat as chat_mod

    monkeypatch.setattr(
        chat_mod,
        "_memory_module",
        lambda: (_ for _ in ()).throw(RuntimeError("store unreachable")),
    )
    response = logged_in.post("/api/chat", json={"message": "hello anyway"})
    assert response.status_code == 200
    assert response.json()["memory"]["recall_available"] is False
    assert response.json()["memory"]["facts_used"] == 0


def test_chat_answers_on_the_default_chain_when_the_panel_fails(
    logged_in, fakes, monkeypatch
):
    from mem20controlz import chat as chat_mod

    monkeypatch.setattr(
        chat_mod,
        "_panel_module",
        lambda: (_ for _ in ()).throw(RuntimeError("panel misconfigured")),
    )
    response = logged_in.post("/api/chat", json={"message": "hello anyway"})
    assert response.status_code == 200
    assert fakes.calls[0]["kwargs"] == {
        "temperature": 0.7,
        "max_tokens": 1200,
        "timeout": 180.0,
        "overall_timeout": 120.0,
    }
