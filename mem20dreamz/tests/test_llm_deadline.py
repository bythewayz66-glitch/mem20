"""Overall-deadline tests for the shared LLM client (repo-root ``llm.py``).

Before the deadline, one chat() call could grind for (1 + N) x 900s on
fallbacks and achat() three times that with retries, because every attempt
carried its own 900s timeout and nothing bounded the whole call. These tests
prove the bound with fake httpx clients that sleep and then fail: no network,
no mocking of the code under test, just a slow provider and a stopwatch.
"""

from __future__ import annotations

import asyncio
import sys
import time
from pathlib import Path

import httpx
import pytest

# The client lives at the repository root, which the dreamz conftest
# deliberately keeps OFF sys.path (it would shadow the mem20dreamz package).
# Append it LAST: the real mem20dreamz package still resolves first, and
# top-level ``llm`` exists nowhere else on the path.
_REPO_ROOT = str(Path(__file__).resolve().parents[2])
if _REPO_ROOT not in sys.path:
    sys.path.append(_REPO_ROOT)

import llm  # noqa: E402


class _FakeResponse:
    def __init__(self, text: str = "hello from fake"):
        self._text = text

    def raise_for_status(self) -> None:
        return None

    def json(self) -> dict:
        return {"choices": [{"message": {"content": self._text}}]}


class _FakeClient:
    """Synchronous stand-in for httpx.Client.

    Class-level knobs so one test can fail the first N posts and then
    answer, and another can make every post slow and failing.
    """

    calls: list[tuple[str, float | None]] = []
    sleep_s: float = 0.0
    fail_first_n: int = 0

    def __init__(self, timeout=None):
        self.timeout = timeout

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False

    def post(self, url, headers=None, json=None):
        type(self).calls.append((url, self.timeout))
        if self.sleep_s:
            time.sleep(self.sleep_s)
        if len(type(self).calls) <= type(self).fail_first_n:
            raise httpx.ReadTimeout("fake read timeout")
        return _FakeResponse()


class _FakeAsyncClient:
    """Async stand-in for httpx.AsyncClient.

    ``behavior`` "503" raises on every post, like an overloaded provider, so
    achat() exercises its retry-and-cooldown path. ``behavior`` "ok"
    answers, so the success path is covered too.
    """

    calls: list[tuple[str, float | None]] = []
    behavior: str = "503"

    def __init__(self, timeout=None):
        self.timeout = timeout

    async def __aenter__(self):
        return self

    async def __aexit__(self, *exc):
        return False

    async def post(self, url, headers=None, json=None):
        type(self).calls.append((url, self.timeout))
        if type(self).behavior == "ok":
            return _FakeResponse()
        request = httpx.Request("POST", url)
        response = httpx.Response(503, request=request)
        raise httpx.HTTPStatusError("503 Service Unavailable", request=request, response=response)


def _fallbacks():
    return [
        {"base_url": "https://fb-one.invalid/v1", "model": "fb-model-1",
         "api_key": "", "name": "fb-one"},
        {"base_url": "https://fb-two.invalid/v1", "model": "fb-model-2",
         "api_key": "", "name": "fb-two"},
        {"base_url": "https://fb-three.invalid/v1", "model": "fb-model-3",
         "api_key": "", "name": "fb-three"},
    ]


@pytest.fixture(autouse=True)
def _fake_transport(monkeypatch):
    monkeypatch.setattr(httpx, "Client", _FakeClient)
    monkeypatch.setattr(httpx, "AsyncClient", _FakeAsyncClient)
    monkeypatch.setattr(llm, "_fallback_chain", _fallbacks)
    _FakeClient.calls.clear()
    _FakeClient.sleep_s = 0.0
    _FakeClient.fail_first_n = 0
    _FakeAsyncClient.calls.clear()
    _FakeAsyncClient.behavior = "503"
    yield


def test_chat_primary_success_names_primary():
    text, provider, model = llm.chat_with_info(
        [{"role": "user", "content": "hello"}],
    )
    assert text == "hello from fake"
    assert provider == "primary"
    assert model  # the configured default model, whatever it is
    assert len(_FakeClient.calls) == 1


def test_chat_falls_back_and_names_the_winner():
    _FakeClient.fail_first_n = 1
    text, provider, model = llm.chat_with_info(
        [{"role": "user", "content": "hello"}],
    )
    assert text == "hello from fake"
    assert provider == "fb-one"
    assert model == "fb-model-1"
    assert len(_FakeClient.calls) == 2


def test_chat_deadline_stops_the_chain():
    """Each attempt sleeps 0.4s and fails; the deadline is 0.5s.

    Without the deadline the chain would run 4 attempts x 0.4s = 1.6s.
    With it, the primary (0.4s) and one fallback (0.4s) run, then the
    deadline stops the chain before the third attempt starts.
    """
    _FakeClient.sleep_s = 0.4
    _FakeClient.fail_first_n = 99
    started = time.monotonic()
    with pytest.raises(llm.LLMError) as excinfo:
        llm.chat([{"role": "user", "content": "hello"}], overall_timeout=0.5)
    elapsed = time.monotonic() - started
    assert elapsed < 1.3, f"deadline did not stop the chain: {elapsed:.2f}s"
    assert len(_FakeClient.calls) == 2
    assert "overall deadline" in str(excinfo.value)


def test_chat_zero_deadline_attempts_nothing():
    started = time.monotonic()
    with pytest.raises(llm.LLMError) as excinfo:
        llm.chat([{"role": "user", "content": "hello"}], overall_timeout=0)
    assert time.monotonic() - started < 0.5
    assert _FakeClient.calls == []
    assert "overall deadline" in str(excinfo.value)


def test_achat_deadline_caps_the_retry_cooldown():
    """Every post 503s and achat() would sleep 30s before retrying.

    With a 1s overall deadline the cooldown is capped at the time left,
    so the whole call ends in about a second instead of 30+ seconds.
    """
    started = time.monotonic()
    with pytest.raises(llm.LLMError) as excinfo:
        asyncio.run(llm.achat(
            [{"role": "user", "content": "hello"}],
            overall_timeout=1.0,
            max_retries=2,
        ))
    elapsed = time.monotonic() - started
    assert elapsed < 5.0, f"retry cooldown ignored the deadline: {elapsed:.2f}s"
    assert "overall deadline" in str(excinfo.value)


def test_achat_fast_success_returns_before_deadline():
    _FakeAsyncClient.behavior = "ok"
    started = time.monotonic()
    text = asyncio.run(llm.achat(
        [{"role": "user", "content": "hello"}],
        overall_timeout=60.0,
        max_retries=2,
    ))
    assert text == "hello from fake"
    assert time.monotonic() - started < 5.0
    assert len(_FakeAsyncClient.calls) == 1
