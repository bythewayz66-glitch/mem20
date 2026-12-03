"""Public chat tests: the shop's Ask-mem20 endpoint.

The LLM is a fake here: what these tests prove is the guardrails - the
per-IP rate limit, the docs-only degrade when the model fails or the
global cap trips, the public-only knowledge (catalog prices are real,
nothing private is reachable), and the CORS allow-list. The real model
call is verified against the live service, not in a unit test.
"""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))


@pytest.fixture(autouse=True)
def shop_env(monkeypatch, tmp_path):
    monkeypatch.setenv("STRIPE_SECRET_KEY", "sk_test_placeholder")
    monkeypatch.setenv("STRIPE_PUBLISHABLE_KEY", "pk_test_placeholder")
    monkeypatch.setenv("STRIPE_WEBHOOK_SECRET", "whsec_test")
    monkeypatch.delenv("STRIPE_MODE", raising=False)
    monkeypatch.setattr("mem20shopz.config.SECRETS_FILE", str(tmp_path / "absent.env"))

    from mem20shopz import app, events, public_chat

    app._store = events.EventStore(str(tmp_path / "e.sqlite3"))
    # A fresh limiter per test: the limits are process-global by design.
    monkeypatch.setattr(public_chat, "limiter", public_chat._RateLimiter())
    return app


@pytest.fixture()
def client(shop_env):
    from fastapi.testclient import TestClient

    return TestClient(shop_env.app)


class _FakeLLMError(RuntimeError):
    pass


@pytest.fixture()
def fake_llm(monkeypatch):
    from mem20shopz import public_chat

    calls: list[dict] = []

    class _FakeLLM:
        LLMError = _FakeLLMError

        def chat_with_info(self, messages, **kwargs):
            calls.append({"messages": messages, "kwargs": kwargs})
            if getattr(self, "fail", False):
                raise _FakeLLMError("every provider failed: fake outage")
            return ("The Team plan is $6,000 a year.", "fake-provider", "fake-model")

    fake = _FakeLLM()
    monkeypatch.setattr(public_chat, "_llm_module", lambda: fake)
    return {"llm": fake, "calls": calls}


def test_public_chat_docs_content_is_loaded():
    """The docs entries are real public content, not an empty fallback.

    The docs package has no installed entry point: this proves the lazy
    import (and its panel-first fallback) actually resolves it.
    """
    from mem20shopz import public_chat

    entries = public_chat._docs_entries()
    assert len(entries) >= 40
    assert all(entry["text"] for entry in entries)


def test_public_chat_answers_from_the_catalog(client, fake_llm):
    response = client.post(
        "/api/chat-public",
        json={"message": "how much is the Team plan?"},
    )
    assert response.status_code == 200
    body = response.json()
    assert body["source"] == "llm"
    assert body["model"] == "fake-model"
    assert body["provider"] == "fake-provider"
    # The model was given the real catalog: the Team price is in its context.
    system = fake_llm["calls"][0]["messages"][0]["content"]
    assert "$6,000.00" in system
    assert fake_llm["calls"][0]["kwargs"]["max_tokens"] == 600


def test_public_chat_refuses_an_empty_question(client):
    assert client.post("/api/chat-public", json={"message": "  "}).status_code == 422


def test_public_chat_rate_limits_per_ip(client, fake_llm):
    for _ in range(5):
        assert client.post(
            "/api/chat-public", json={"message": "how much is the Team plan?"}
        ).status_code == 200
    limited = client.post("/api/chat-public", json={"message": "one more?"})
    assert limited.status_code == 429
    assert limited.json()["retry_after_s"] > 0
    assert "Retry-After" in limited.headers


def test_public_chat_degrades_to_docs_only_when_the_model_fails(client, fake_llm):
    fake_llm["llm"].fail = True
    response = client.post(
        "/api/chat-public",
        json={"message": "how much is the Team plan?"},
    )
    assert response.status_code == 200
    body = response.json()
    assert body["source"] == "docs-only"
    assert body["model"] == ""
    assert "$6,000.00" in body["reply"], "the degrade must still answer from the catalog"
    assert "docs and catalog only" in body["note"]


def test_public_chat_docs_only_when_it_knows_nothing(client, fake_llm):
    fake_llm["llm"].fail = True
    response = client.post(
        "/api/chat-public",
        json={"message": "what is the airspeed velocity of an unladen swallow?"},
    )
    assert response.status_code == 200
    assert response.json()["source"] == "docs-only"
    assert "don't know" in response.json()["reply"]


def test_public_chat_degrades_when_the_global_cap_trips(client, fake_llm, monkeypatch):
    from mem20shopz import public_chat

    monkeypatch.setattr(public_chat, "GLOBAL_PER_HOUR", 0)
    response = client.post(
        "/api/chat-public",
        json={"message": "how much is the Team plan?"},
    )
    assert response.status_code == 200
    assert response.json()["source"] == "docs-only"
    assert fake_llm["calls"] == []


def test_public_chat_cors_allows_the_docs_site(client):
    response = client.options(
        "/api/chat-public",
        headers={
            "Origin": "https://docs.mem20.com",
            "Access-Control-Request-Method": "POST",
        },
    )
    assert response.status_code == 204
    assert response.headers["Access-Control-Allow-Origin"] == "https://docs.mem20.com"


def test_public_chat_cors_refuses_an_unknown_origin(client):
    response = client.options(
        "/api/chat-public",
        headers={
            "Origin": "https://evil.example.com",
            "Access-Control-Request-Method": "POST",
        },
    )
    assert response.status_code == 204
    assert "Access-Control-Allow-Origin" not in response.headers


def test_public_chat_uses_the_forwarded_ip_for_limits(client, fake_llm):
    headers = {"CF-Connecting-IP": "203.0.113.7"}
    for _ in range(5):
        assert client.post(
            "/api/chat-public",
            json={"message": "how much is the Team plan?"},
            headers=headers,
        ).status_code == 200
    assert client.post(
        "/api/chat-public",
        json={"message": "one more?"},
        headers=headers,
    ).status_code == 429
    # A different IP is unaffected: the limit is per caller, not global.
    assert client.post(
        "/api/chat-public",
        json={"message": "how much is the Team plan?"},
        headers={"CF-Connecting-IP": "203.0.113.8"},
    ).status_code == 200
