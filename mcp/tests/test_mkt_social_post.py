"""Issue #494 — mkt_social_post / mkt_social_analytics must make real API
calls and claim success only when the platform confirms with an ID.

Transport is mocked (urllib.request.urlopen); no network, no real
credentials, no real posts.
"""
from __future__ import annotations

import asyncio
import io
import json
import sys
import urllib.error
import urllib.request
from pathlib import Path

import pytest

_ROOT = Path(__file__).resolve().parents[1]
if str(_ROOT) not in sys.path:
    sys.path.insert(0, str(_ROOT))

from tools import marketing_tools  # noqa: E402
from tools.marketing_tools import MarketingToolsMixin  # noqa: E402

ENV_VARS = [
    "TWITTER_API_KEY", "TWITTER_API_SECRET",
    "TWITTER_ACCESS_TOKEN", "TWITTER_ACCESS_TOKEN_SECRET",
    "MASTODON_INSTANCE", "MASTODON_ACCESS_TOKEN",
    "LINKEDIN_ACCESS_TOKEN", "LINKEDIN_AUTHOR_URN", "LINKEDIN_ORGANIZATION_URN",
    "FACEBOOK_PAGE_ID", "FACEBOOK_PAGE_ACCESS_TOKEN",
    "INSTAGRAM_USER_ID", "INSTAGRAM_ACCESS_TOKEN",
]


class _FakeResponse:
    def __init__(self, payload, status=200, headers=None):
        self._raw = json.dumps(payload).encode("utf-8")
        self.status = status
        self.headers = headers or {}

    def read(self):
        return self._raw

    def getcode(self):
        return self.status

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        return False


@pytest.fixture()
def mixin(monkeypatch):
    for name in ENV_VARS:
        monkeypatch.delenv(name, raising=False)
    return MarketingToolsMixin()


@pytest.fixture()
def calls(monkeypatch):
    """Install a fake urlopen; tests queue (payload, status, headers)."""
    recorded = []
    queue = []

    def fake_urlopen(req, timeout=None):
        recorded.append(req)
        if not queue:
            raise AssertionError(f"unexpected HTTP call: {req.full_url}")
        payload, status, headers = queue.pop(0)
        if status >= 400:
            raise urllib.error.HTTPError(
                req.full_url, status, "error", hdrs=None,
                fp=io.BytesIO(json.dumps(payload).encode("utf-8")),
            )
        return _FakeResponse(payload, status, headers)

    monkeypatch.setattr(urllib.request, "urlopen", fake_urlopen)
    recorded_queue = (recorded, queue)
    return recorded_queue


def post(mixin, **args):
    args.setdefault("message", "hello mem20")
    return asyncio.run(mixin._mkt_social_post(args))


def analytics(mixin, **args):
    return asyncio.run(mixin._mkt_social_analytics(args))


def set_twitter(monkeypatch):
    monkeypatch.setenv("TWITTER_API_KEY", "ck")
    monkeypatch.setenv("TWITTER_API_SECRET", "cs")
    monkeypatch.setenv("TWITTER_ACCESS_TOKEN", "at")
    monkeypatch.setenv("TWITTER_ACCESS_TOKEN_SECRET", "ats")


@pytest.mark.unit
def test_twitter_success_only_with_platform_id(mixin, calls, monkeypatch):
    recorded, queue = calls
    set_twitter(monkeypatch)
    queue.append(({"data": {"id": "12345", "text": "hello mem20"}}, 201, {}))
    result = post(mixin, platform="twitter")
    assert "12345" in result and "https://x.com/i/web/status/12345" in result
    assert len(recorded) == 1
    req = recorded[0]
    assert req.full_url == "https://api.twitter.com/2/tweets"
    assert req.get_method() == "POST"
    assert req.headers.get("Authorization", "").startswith("OAuth ")
    assert "ats" not in result and "cs" not in result


@pytest.mark.unit
def test_mastodon_success_and_schedule(mixin, calls, monkeypatch):
    recorded, queue = calls
    monkeypatch.setenv("MASTODON_INSTANCE", "https://mastodon.example/")
    monkeypatch.setenv("MASTODON_ACCESS_TOKEN", "mtok")
    queue.append(({"id": "99", "url": "https://mastodon.example/@mem20/99"}, 200, {}))
    result = post(mixin, platform="mastodon", schedule="2026-12-12T09:00:00Z")
    assert "99" in result and "mastodon.example/@mem20/99" in result
    assert recorded[0].full_url == "https://mastodon.example/api/v1/statuses"
    assert b"scheduled_at=" in recorded[0].data
    assert recorded[0].headers.get("Authorization") == "Bearer mtok"


@pytest.mark.unit
def test_linkedin_success(mixin, calls, monkeypatch):
    recorded, queue = calls
    monkeypatch.setenv("LINKEDIN_ACCESS_TOKEN", "ltok")
    monkeypatch.setenv("LINKEDIN_AUTHOR_URN", "urn:li:person:abc")
    queue.append(({"id": "urn:li:share:777"}, 201, {}))
    result = post(mixin, platform="linkedin")
    assert "urn:li:share:777" in result
    assert recorded[0].full_url == "https://api.linkedin.com/v2/ugcPosts"
    assert recorded[0].headers.get("Authorization") == "Bearer ltok"


@pytest.mark.unit
def test_facebook_success(mixin, calls, monkeypatch):
    recorded, queue = calls
    monkeypatch.setenv("FACEBOOK_PAGE_ID", "page1")
    monkeypatch.setenv("FACEBOOK_PAGE_ACCESS_TOKEN", "ftok")
    queue.append(({"id": "page1_555"}, 200, {}))
    result = post(mixin, platform="facebook")
    assert "page1_555" in result and "facebook.com/page1_555" in result
    assert recorded[0].full_url == "https://graph.facebook.com/v21.0/page1/feed"


@pytest.mark.unit
def test_instagram_success_two_step(mixin, calls, monkeypatch):
    recorded, queue = calls
    monkeypatch.setenv("INSTAGRAM_USER_ID", "ig1")
    monkeypatch.setenv("INSTAGRAM_ACCESS_TOKEN", "itok")
    queue.append(({"id": "container1"}, 200, {}))
    queue.append(({"id": "media9"}, 200, {}))
    result = post(mixin, platform="instagram",
                  media_urls="https://example.com/pic.jpg")
    assert "media9" in result
    assert [r.full_url for r in recorded] == [
        "https://graph.facebook.com/v21.0/ig1/media",
        "https://graph.facebook.com/v21.0/ig1/media_publish",
    ]


@pytest.mark.unit
@pytest.mark.parametrize("platform", ["twitter", "mastodon", "linkedin",
                                      "facebook", "instagram"])
def test_missing_credentials_error_and_no_call(mixin, calls, platform):
    recorded, _queue = calls
    extra = {"media_urls": "https://example.com/pic.jpg"} if platform == "instagram" else {}
    result = post(mixin, platform=platform, **extra)
    assert result.startswith("Error:")
    assert "NOT sent" in result
    assert "missing required environment" in result
    assert recorded == []


@pytest.mark.unit
def test_http_error_surfaces_status_no_success_claim(mixin, calls, monkeypatch):
    _recorded, queue = calls
    set_twitter(monkeypatch)
    queue.append(({"detail": "Unauthorized"}, 401, {}))
    result = post(mixin, platform="twitter")
    assert result.startswith("Error:")
    assert "401" in result and "NOT sent" in result
    assert "published" not in result


@pytest.mark.unit
def test_instagram_without_media_is_honest_error(mixin, calls, monkeypatch):
    recorded, _queue = calls
    monkeypatch.setenv("INSTAGRAM_USER_ID", "ig1")
    monkeypatch.setenv("INSTAGRAM_ACCESS_TOKEN", "itok")
    result = post(mixin, platform="instagram")
    assert result.startswith("Error:") and "NOT sent" in result
    assert "requires media" in result
    assert recorded == []


@pytest.mark.unit
def test_twitter_media_and_schedule_honest_errors(mixin, calls, monkeypatch):
    recorded, _queue = calls
    set_twitter(monkeypatch)
    media = post(mixin, platform="twitter",
                 media_urls="https://example.com/pic.jpg")
    assert media.startswith("Error:") and "NOT sent" in media
    sched = post(mixin, platform="twitter", schedule="2026-12-12T09:00:00Z")
    assert sched.startswith("Error:") and "NOT sent" in sched
    assert recorded == []


@pytest.mark.unit
def test_analytics_twitter_followers_real_number(mixin, calls, monkeypatch):
    recorded, queue = calls
    set_twitter(monkeypatch)
    queue.append(({"data": {"public_metrics": {"followers_count": 4242}}}, 200, {}))
    result = analytics(mixin, platform="twitter", metric="followers")
    assert "4242" in result
    assert recorded[0].full_url.startswith("https://api.twitter.com/2/users/me")


@pytest.mark.unit
def test_analytics_twitter_impressions_honest_error(mixin, calls, monkeypatch):
    recorded, _queue = calls
    set_twitter(monkeypatch)
    result = analytics(mixin, platform="twitter", metric="impressions")
    assert result.startswith("Error:") and "not available" in result
    assert recorded == []


@pytest.mark.unit
def test_analytics_missing_credentials_error(mixin, calls):
    recorded, _queue = calls
    result = analytics(mixin, platform="facebook", metric="followers")
    assert result.startswith("Error:")
    assert "missing required environment" in result
    assert recorded == []
