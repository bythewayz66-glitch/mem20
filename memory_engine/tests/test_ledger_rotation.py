"""Ledger rotation tests (mem20 #476).

Before this fix, _append_ledger archived the whole ledger to
backups/ledger_<ts>.jsonl past 2,000 lines while _load_ledger read only the
live file — every rotated fact became unrecallable. The fix raises the
threshold to 20,000 AND makes _load_ledger read the archives, oldest first,
then the live file.

These tests use real files in an isolated tmp store and real engine calls —
no mocks of the module under test. Seeding writes JSONL straight to disk
instead of going through remember_fact so a 20,000-line ledger is cheap:
remember_fact would rebuild the vector/BM25/graph indexes per write.

TestStampReachesArchives covers the #476 follow-up: _stamp_grounded_record
used to read/write only the live ledger, so stamping a fact that had rotated
into backups/ silently returned False. It now stamps the record in whichever
file holds it.
"""

from __future__ import annotations

import importlib
import json
import os
import sys

import pytest

_REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if _REPO_ROOT not in sys.path:
    sys.path.insert(0, _REPO_ROOT)


@pytest.fixture()
def engine(tmp_path, monkeypatch):
    """The memory engine bound to an isolated store (same pattern as the
    substrate conformance fixture: MEM20_STORE_PATH + module reload)."""
    store = tmp_path / "store"
    store.mkdir(parents=True, exist_ok=True)
    monkeypatch.setenv("MEM20_STORE_PATH", str(store))

    from memory_engine import memory as eng

    eng = importlib.reload(eng)
    assert eng.STORE_DIR == str(store)
    return eng


def _rec(i: int, topic: str = "t") -> dict:
    return {
        "id": f"fact-{i}", "action": "remember", "topic": topic,
        "content": f"claim {i}", "tags": [], "ts": "2026-01-01T00:00:00Z",
        "origin": "grounded", "store": "grounded",
    }


def _seed(path: str, records: list[dict]) -> None:
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        for r in records:
            f.write(json.dumps(r, ensure_ascii=False) + "\n")


class TestRotationThreshold:
    def test_no_rotation_at_exactly_20000_lines(self, engine):
        _seed(engine.LEDGER, [_rec(i) for i in range(19999)])
        engine._append_ledger(_rec(19999))
        assert not os.path.isdir(engine.BACKUP_DIR) or not os.listdir(engine.BACKUP_DIR)
        with open(engine.LEDGER, "r", encoding="utf-8") as f:
            assert len(f.readlines()) == 20000

    def test_rotation_above_20000_lines(self, engine):
        _seed(engine.LEDGER, [_rec(i) for i in range(20000)])
        engine._append_ledger(_rec(20000))
        archives = os.listdir(engine.BACKUP_DIR)
        assert len(archives) == 1
        assert archives[0].startswith("ledger_") and archives[0].endswith(".jsonl")
        with open(os.path.join(engine.BACKUP_DIR, archives[0]), "r", encoding="utf-8") as f:
            assert len(f.readlines()) == 20001
        assert os.path.getsize(engine.LEDGER) == 0


class TestArchivesAreRecallable:
    def test_load_ledger_reads_archives_oldest_first(self, engine):
        _seed(os.path.join(engine.BACKUP_DIR, "ledger_1700000000.jsonl"),
              [_rec(0), _rec(1)])
        _seed(os.path.join(engine.BACKUP_DIR, "ledger_1700000001.jsonl"),
              [_rec(2)])
        _seed(engine.LEDGER, [_rec(3)])
        rows = engine._load_ledger()
        assert [r["id"] for r in rows] == ["fact-0", "fact-1", "fact-2", "fact-3"]

    def test_recall_finds_archived_facts(self, engine):
        _seed(os.path.join(engine.BACKUP_DIR, "ledger_1700000000.jsonl"),
              [_rec(0, topic="old"), _rec(1, topic="old")])
        _seed(engine.LEDGER, [_rec(2, topic="new")])
        rows = engine.recall(topic="old", k=10)
        assert {r["id"] for r in rows} == {"fact-0", "fact-1"}

    def test_rotation_does_not_lose_facts(self, engine):
        """The #476 repro: rotate a full ledger, then every fact — including
        the very first one written — must still load and recall."""
        _seed(engine.LEDGER, [_rec(i) for i in range(20000)])
        engine._append_ledger(_rec(20000))
        rows = engine._load_ledger()
        assert len(rows) == 20001
        assert rows[0]["id"] == "fact-0"
        assert rows[-1]["id"] == "fact-20000"
        recalled = engine.recall(topic="t", k=20001)
        assert len(recalled) == 20001
        assert any(r["id"] == "fact-0" for r in recalled)


class TestStampReachesArchives:
    """_stamp_grounded_record used to read/write only the live ledger, so
    stamping a fact that had rotated into backups/ silently returned False
    (#476 follow-up). It must stamp the record in whichever file holds it."""

    def test_stamp_archived_record_updates_the_archive(self, engine):
        _seed(os.path.join(engine.BACKUP_DIR, "ledger_1700000000.jsonl"),
              [_rec(0), _rec(1)])
        _seed(engine.LEDGER, [_rec(2)])
        assert engine._stamp_grounded_record("fact-0", epistemic_status="observed") is True
        by_id = {r["id"]: r for r in engine._load_ledger()}
        assert by_id["fact-0"]["epistemic_status"] == "observed"
        assert "epistemic_status" not in by_id["fact-2"]
        # Only the archive file was rewritten; the live file is untouched.
        assert "observed" not in open(engine.LEDGER, encoding="utf-8").read()

    def test_stamp_live_record_still_works(self, engine):
        _seed(os.path.join(engine.BACKUP_DIR, "ledger_1700000000.jsonl"),
              [_rec(0)])
        _seed(engine.LEDGER, [_rec(1)])
        assert engine._stamp_grounded_record("fact-1", epistemic_status="observed") is True
        line = open(engine.LEDGER, encoding="utf-8").readline().strip()
        assert json.loads(line)["epistemic_status"] == "observed"

    def test_stamp_unknown_id_returns_false(self, engine):
        _seed(engine.LEDGER, [_rec(0)])
        assert engine._stamp_grounded_record("no-such-fact", epistemic_status="observed") is False

    def test_set_epistemic_status_on_archived_fact(self, engine):
        """The public path: set_epistemic_status finds the fact through the
        archive-aware _load_ledger and stamps it in the archive."""
        _seed(os.path.join(engine.BACKUP_DIR, "ledger_1700000000.jsonl"),
              [_rec(0)])
        _seed(engine.LEDGER, [_rec(1)])
        result = engine.set_epistemic_status("fact-0", "observed")
        assert result == {"id": "fact-0", "epistemic_status": "observed"}
        by_id = {r["id"]: r for r in engine._load_ledger()}
        assert by_id["fact-0"]["epistemic_status"] == "observed"
