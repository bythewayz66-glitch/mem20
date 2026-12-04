"""Tests for prune_stale_index_entries().

A stale index entry is an indexed id with no ledger record: search finds it,
fails to resolve its content, and drops it silently, while index_health()
reports it as missing_from_ledger. The prune must drop exactly those pointers
and preserve every resolvable entry bit-for-bit (vectors identical, BM25
corpus rows identical), without touching the ledger and without re-embedding.

These tests use real files in an isolated tmp store and real engine calls —
no mocks of the module under test. The indexes are built by hand (a FAISS
index with known vectors, a BM25Okapi over known tokens) so the test does not
depend on the embedder or on remember()'s write path.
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
    ledger-rotation fixture: MEM20_STORE_PATH + module reload)."""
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
        "content": f"claim {i} apple banana", "tags": [], "ts": "2026-01-01T00:00:00Z",
        "origin": "grounded", "store": "grounded",
    }


def _seed_ledger(eng, records: list[dict]) -> None:
    with open(eng.LEDGER, "w", encoding="utf-8") as f:
        for r in records:
            f.write(json.dumps(r) + "\n")


def _seed_vector(eng, ids: list[str]) -> list:
    """A FAISS index + meta holding exactly the given ids, in order.

    Vectors are distinct unit vectors so a kept entry can be proven
    identical after the prune by reconstruction.
    """
    import numpy as np

    dim = eng.EMBEDDING_DIM
    vecs = []
    for j in range(len(ids)):
        v = np.zeros(dim, dtype=np.float32)
        v[j % dim] = 1.0
        vecs.append(v)
    index = eng.faiss.IndexFlatIP(dim)
    index.add(np.array(vecs, dtype=np.float32))
    eng.faiss.write_index(index, eng.VECTOR_INDEX)
    meta = [{
        "id": i, "ts": "2026-01-01T00:00:00Z", "topic": "t",
        "tags": [], "priority": "normal", "content_hash": "x" * 16,
    } for i in ids]
    eng._save_vector_meta(meta)
    return vecs


def _seed_bm25(eng, ids: list[str], by_id: dict) -> None:
    """A BM25 index + corpus holding exactly the given ids, in order.

    Token lists come from the ledger content for resolvable ids (the same
    tokenization _add_to_bm25_index uses) and from the topic alone for the
    stale id, mirroring what the live write path produces.
    """
    tokens = []
    corpus = []
    for i in ids:
        src = by_id.get(i)
        if src is not None:
            t = f"{src['topic']}: {src['content']}"
        else:
            t = "stale-topic"
        tokens.append(t.lower().split())
        corpus.append({
            "id": i, "ts": "2026-01-01T00:00:00Z", "topic": "t",
            "tags": [], "priority": "normal",
        })
    eng._save_bm25_index(eng.BM25Okapi(tokens))
    eng._save_bm25_corpus(corpus)


def test_prune_drops_only_stale_entries(engine):
    eng = engine
    if not eng.VECTOR_AVAILABLE or not eng.BM25_AVAILABLE:
        pytest.skip("need faiss-cpu and rank_bm25")
    recs = [_rec(0), _rec(1)]
    _seed_ledger(eng, recs)
    by_id = {r["id"]: r for r in recs}
    vecs = _seed_vector(eng, ["fact-0", "fact-1", "stale-1"])
    _seed_bm25(eng, ["fact-0", "fact-1", "stale-1"], by_id)

    before = eng.index_health()
    assert before["indexes"]["vector"]["missing_from_ledger"] == 1
    assert before["indexes"]["bm25"]["missing_from_ledger"] == 1
    assert before["healthy"] is False

    report = eng.prune_stale_index_entries()

    assert report["ok"] is True
    assert report["vector"] == {"dropped": 1, "kept": 2, "attempts": 1,
                                "already_healthy": False}
    assert report["bm25"] == {"dropped": 1, "kept": 2, "attempts": 1,
                              "already_healthy": False}

    # The ledger is untouched: no records fabricated or deleted.
    assert [r["id"] for r in eng._load_ledger()] == ["fact-0", "fact-1"]

    # Kept vector entries are bit-for-bit identical (same vectors, same order).
    idx = eng._get_vector_index()
    assert idx.ntotal == 2
    kept_meta = eng._load_vector_meta()
    assert [m["id"] for m in kept_meta] == ["fact-0", "fact-1"]
    import numpy as np

    for pos in range(2):
        assert np.array_equal(idx.reconstruct(pos), vecs[pos])

    # Kept BM25 corpus rows are identical and the index still answers.
    assert [c["id"] for c in eng._load_bm25_corpus()] == ["fact-0", "fact-1"]
    after = eng.index_health()
    assert after["indexes"]["vector"]["missing_from_ledger"] == 0
    assert after["indexes"]["bm25"]["missing_from_ledger"] == 0
    assert after["indexes"]["vector"]["healthy"] is True
    assert after["indexes"]["bm25"]["healthy"] is True


def test_prune_is_noop_when_healthy(engine):
    eng = engine
    if not eng.VECTOR_AVAILABLE or not eng.BM25_AVAILABLE:
        pytest.skip("need faiss-cpu and rank_bm25")
    recs = [_rec(0)]
    _seed_ledger(eng, recs)
    by_id = {r["id"]: r for r in recs}
    _seed_vector(eng, ["fact-0"])
    _seed_bm25(eng, ["fact-0"], by_id)

    report = eng.prune_stale_index_entries()

    assert report["ok"] is True
    assert report["vector"]["dropped"] == 0
    assert report["vector"]["already_healthy"] is True
    assert report["bm25"]["dropped"] == 0
    assert report["bm25"]["already_healthy"] is True
    assert eng._get_vector_index().ntotal == 1
    assert len(eng._load_bm25_corpus()) == 1
