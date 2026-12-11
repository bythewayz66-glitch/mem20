"""Issue #480: recall must not silently truncate fact content.

The 500-char cap was raised to 5000 (dadc399), but truncation at the cap
was still silent -- a >5000-char fact was cut mid-value with no marker,
the same defect class that turned "$400,000" into "$400,0". These tests
pin: long evidence survives intact, over-cap content is explicitly
marked with its full length, and the cap is configurable (0 = unlimited).
"""
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
for _p in (REPO, os.path.join(REPO, "mcp")):
    if _p not in sys.path:
        sys.path.insert(0, _p)

from memory_engine import memory as engine  # noqa: E402
import memory_tools  # noqa: E402


def _fact(content, **extra):
    r = {"ts": "2026-11-29T00:00:00", "topic": "mortgage",
         "priority": "normal", "epistemic_status": "observed",
         "content": content}
    r.update(extra)
    return r


def test_long_evidence_turn_survives_fact_line():
    # ~1,206-char evidence turn (LongMemEval average) with the value at
    # the end: the old 500 cap cut it, the current cap must not.
    content = "x" * 1190 + " pre-approval $400,000 END"
    out = memory_tools._fact_line(_fact(content))
    assert "$400,000" in out
    assert "END" in out
    assert "TRUNCATED" not in out


def test_over_cap_fact_line_is_marked_not_silent():
    content = "A" * 4990 + " $400,000 mortgage ENDMARKER"
    out = memory_tools._fact_line(_fact(content))
    assert "ENDMARKER" not in out  # genuinely over the 5000 cap
    assert "[TRUNCATED: showing first 5000 of %d chars]" % len(content) in out


def test_upstream_truncation_flag_is_rendered():
    out = memory_tools._fact_line(_fact(
        "A" * 5000, content_truncated=True, content_length=6123))
    assert "[TRUNCATED: showing first 5000 of 6123 chars]" in out


def test_fact_line_limit_configurable_unlimited(monkeypatch):
    monkeypatch.setenv("MEM20_RECALL_CONTENT_LIMIT", "0")
    content = "B" * 6000 + " ENDMARKER"
    out = memory_tools._fact_line(_fact(content))
    assert "ENDMARKER" in out
    assert "TRUNCATED" not in out


def test_engine_content_fields_flag_truncation(monkeypatch):
    monkeypatch.setattr(engine, "RECALL_CONTENT_LIMIT", 5000)
    short = engine._recall_content_fields("hello $400,000")
    assert short == {"content": "hello $400,000",
                     "content_truncated": False, "content_length": 14}
    long_text = "C" * 6000
    cut = engine._recall_content_fields(long_text)
    assert cut["content"] == "C" * 5000
    assert cut["content_truncated"] is True
    assert cut["content_length"] == 6000
    monkeypatch.setattr(engine, "RECALL_CONTENT_LIMIT", 0)
    full = engine._recall_content_fields(long_text)
    assert full["content"] == long_text
    assert full["content_truncated"] is False
