"""Unit tests for FaissBackend (#437).

FaissBackend already existed in-tree (all abstract methods, entry-point
in pyproject, explicit registration); these tests pin the issue
contract plus the defects found in it:

- compact() recreated an empty index and saved it, destroying all data
- search(include_vector=True) returned fabricated zero vectors and
  get() returned an empty vector instead of the stored one
- backup() omitted the vectors file, so after restore() any
  delete/update/compact rebuilt from an empty vector store and wiped
  the index
- add() duplicated an existing id instead of upserting
- update() deleted before validating, so a bad batch lost the records
  it meant to update; a non-JSON payload failed in _save() after the
  index had already mutated
- "IVF<n>,Flat" always raised (upper-cased, then compared to "Flat"),
  unknown index types silently fell back to HNSW32, unknown metrics
  silently became inner product, and L2 vectors were normalized
- filtered search oversampled k*10 and silently missed matches
- operations before initialize() silently returned empty/no-op
- a partial on-disk store was silently discarded on initialize()
- capability flags lied: filtering and payload storage work
  (post-filter + metadata sidecar) but supports_payload said False

Small dimension (8) keeps these fast; the 768-dim conformance suite
in conformance.py is the scale check.
"""

from __future__ import annotations

import asyncio
import json
import os

import numpy as np
import pytest

from memory_engine.backends.base import BackendConfig, SearchQuery, VectorRecord
from memory_engine.backends.faiss_backend import FaissBackend
from memory_engine.backends.registry import registry

DIM = 8


def run(coro):
    return asyncio.run(coro)


def vec(i: int) -> np.ndarray:
    v = np.zeros(DIM, dtype=np.float32)
    v[i % DIM] = 1.0
    return v


def rec(id_: str, i: int, **kw) -> VectorRecord:
    return VectorRecord(
        id=id_,
        vector=vec(i),
        metadata=kw.get("metadata", {"tag": "t"}),
        payload=kw.get("payload", {"text": id_}),
    )


def make(tmp_path, name="store", **cfg_kw) -> FaissBackend:
    cfg_kw.setdefault("faiss_index_type", "FLAT")
    config = BackendConfig(
        backend="faiss",
        dimension=DIM,
        extra={"store_path": str(tmp_path / name)},
        **cfg_kw,
    )
    backend = FaissBackend(config)
    run(backend.initialize(config))
    return backend


def test_capability_flags_and_registry_resolution(tmp_path):
    backend = make(tmp_path)
    assert backend.name == "faiss"
    assert backend.supports_filter is True
    assert backend.supports_filter_expr is True
    assert backend.supports_payload is True
    assert backend.supports_delete is True
    assert backend.supports_update is True
    assert backend.supports_persist is True
    assert backend.supports_replica is False
    assert backend.is_distributed is False
    # Registered via #436 registry (explicit + entry-point in pyproject).
    created = registry.create(BackendConfig(backend="faiss", dimension=DIM))
    assert isinstance(created, FaissBackend)
    run(backend.close())


def test_add_upserts_existing_and_duplicate_ids(tmp_path):
    backend = make(tmp_path)

    async def scenario():
        await backend.add([rec("a", 0), rec("b", 1)])
        await backend.add([rec("a", 2, payload={"text": "new"})])
        # Duplicate ids within one batch: last wins, stored once.
        await backend.add([rec("c", 3), rec("c", 4, payload={"text": "last"})])
        assert (await backend.stats()).num_vectors == 3
        got = await backend.get(["a", "c", "missing"])
        assert got[0].payload == {"text": "new"}
        assert np.allclose(got[0].vector, vec(2))
        assert got[1].payload == {"text": "last"}
        assert np.allclose(got[1].vector, vec(4))
        assert got[2] is None

    run(scenario())
    run(backend.close())


def test_compact_preserves_all_vectors(tmp_path):
    backend = make(tmp_path)

    async def scenario():
        await backend.add([rec(f"r{i}", i) for i in range(DIM)])
        await backend.delete(["r0", "r1"])
        await backend.compact()
        assert (await backend.stats()).num_vectors == DIM - 2
        results = await backend.search(SearchQuery(vector=vec(2), k=DIM))
        assert {r.record.id for r in results} == {f"r{i}" for i in range(2, DIM)}
        assert results[0].record.id == "r2"

    run(scenario())
    run(backend.close())


def test_search_include_vector_returns_stored_vector(tmp_path):
    backend = make(tmp_path)

    async def scenario():
        await backend.add([rec("a", 0), rec("b", 1)])
        results = await backend.search(
            SearchQuery(vector=vec(0), k=1, include_vector=True)
        )
        assert results[0].record.id == "a"
        assert np.allclose(results[0].record.vector, vec(0))
        excluded = await backend.search(SearchQuery(vector=vec(0), k=1))
        assert excluded[0].record.vector.size == 0

    run(scenario())
    run(backend.close())


def test_backup_restore_roundtrip_then_delete(tmp_path):
    backend = make(tmp_path)
    backup = tmp_path / "backup"

    async def scenario():
        await backend.add([rec(f"r{i}", i) for i in range(4)])
        await backend.backup(str(backup))
        assert (backup / "vector_vectors.npy").exists()
        assert json.loads((backup / "config.json").read_text())["dimension"] == DIM

    run(scenario())
    run(backend.close())

    restored = make(tmp_path, name="restored")

    async def check():
        await restored.restore(str(backup))
        assert (await restored.stats()).num_vectors == 4
        # The regression: delete after restore wiped everything.
        await restored.delete(["r0"])
        assert (await restored.stats()).num_vectors == 3
        got = await restored.get(["r1"])
        assert np.allclose(got[0].vector, vec(1))

    run(check())
    run(restored.close())


def test_restore_legacy_backup_without_vectors_file(tmp_path):
    backend = make(tmp_path)
    backup = tmp_path / "backup"
    run(backend.add([rec(f"r{i}", i) for i in range(4)]))
    run(backend.backup(str(backup)))
    run(backend.close())
    os.remove(backup / "vector_vectors.npy")

    restored = make(tmp_path, name="restored")
    run(restored.restore(str(backup)))
    assert run(restored.stats()).num_vectors == 4
    run(restored.delete(["r0"]))
    assert run(restored.stats()).num_vectors == 3
    run(restored.close())


def test_restore_corrupt_backup_leaves_current_index_intact(tmp_path):
    backend = make(tmp_path)
    backup = tmp_path / "backup"
    run(backend.add([rec("keep", 0)]))
    run(backend.backup(str(backup)))
    # Corrupt the metadata: count no longer matches the index.
    meta = json.loads((backup / "vector_meta.json").read_text())
    meta.append({"id": "ghost", "metadata": {}, "payload": {}})
    (backup / "vector_meta.json").write_text(json.dumps(meta))

    with pytest.raises(RuntimeError, match="Corrupt"):
        run(backend.restore(str(backup)))
    assert run(backend.stats()).num_vectors == 1
    assert run(backend.get(["keep"]))[0] is not None
    with pytest.raises(FileNotFoundError):
        run(backend.restore(str(tmp_path / "nope")))
    run(backend.close())


def test_index_types_and_config_validation(tmp_path):
    for index_type in ("FLAT", "HNSW8", "hnsw", "IVF2,Flat", "IVF2,PQ2"):
        backend = make(tmp_path, name=f"s-{index_type}", faiss_index_type=index_type)
        run(backend.add([rec(f"r{i}", i) for i in range(DIM)]))
        assert run(backend.stats()).num_vectors == DIM
        run(backend.close())

    for bad in ({"faiss_index_type": "BOGUS"}, {"faiss_index_type": "IVF,Flat"},
                {"faiss_index_type": "IVF2,PQ3"}, {"faiss_metric": "manhattan"}):
        config = BackendConfig(
            backend="faiss", dimension=DIM,
            extra={"store_path": str(tmp_path / "bad")}, **bad,
        )
        with pytest.raises(ValueError):
            run(FaissBackend(config).initialize(config))


def test_filtered_search_finds_matches_beyond_oversample(tmp_path):
    backend = make(tmp_path)

    async def scenario():
        # 60 near-identical non-matching vectors rank ahead of the match;
        # k*10 oversampling with k=1 would never reach it.
        records = [
            VectorRecord(id=f"noise-{i}", vector=vec(0),
                         metadata={"tag": "noise"}, payload={})
            for i in range(60)
        ]
        records.append(VectorRecord(id="match", vector=vec(1),
                                    metadata={"tag": "wanted"}, payload={}))
        await backend.add(records)
        results = await backend.search(
            SearchQuery(vector=vec(0), k=1, filter={"tag": "wanted"})
        )
        assert [r.record.id for r in results] == ["match"]
        expr_results = await backend.search(
            SearchQuery(vector=vec(0), k=1, filter_expr="tag = 'wanted'")
        )
        assert [r.record.id for r in expr_results] == ["match"]
        with pytest.raises(ValueError, match="filter_expr"):
            await backend.search(SearchQuery(vector=vec(0), k=1, filter_expr="tag =="))

    run(scenario())
    run(backend.close())


def test_failed_batches_do_not_mutate(tmp_path):
    backend = make(tmp_path)

    async def scenario():
        await backend.add([rec("a", 0)])
        wrong_dim = VectorRecord(id="a", vector=np.ones(4, dtype=np.float32))
        with pytest.raises(ValueError, match="dimension"):
            await backend.update([wrong_dim])
        non_json = VectorRecord(id="b", vector=vec(1), payload={"x": object()})
        with pytest.raises(ValueError, match="JSON"):
            await backend.add([non_json])
        assert (await backend.stats()).num_vectors == 1
        assert (await backend.get(["a"]))[0].payload == {"text": "a"}
        with pytest.raises(ValueError, match="dimension"):
            await backend.search(SearchQuery(vector=np.ones(4, dtype=np.float32), k=1))

    run(scenario())
    run(backend.close())


def test_uninitialized_operations_raise_and_close_is_idempotent(tmp_path):
    config = BackendConfig(backend="faiss", dimension=DIM)
    backend = FaissBackend(config)
    with pytest.raises(RuntimeError, match="not initialized"):
        run(backend.search(SearchQuery(vector=vec(0), k=1)))
    with pytest.raises(RuntimeError, match="not initialized"):
        run(backend.add([rec("a", 0)]))
    with pytest.raises(RuntimeError, match="not initialized"):
        run(backend.delete(["a"]))
    with pytest.raises(RuntimeError, match="not initialized"):
        run(backend.stats())
    run(backend.close())
    run(backend.close())


def test_persistence_reopen_and_store_validation(tmp_path):
    backend = make(tmp_path)
    run(backend.add([rec("a", 0), rec("b", 1)]))
    run(backend.close())

    reopened = make(tmp_path)
    assert run(reopened.stats()).num_vectors == 2
    assert run(reopened.get(["a"]))[0].payload == {"text": "a"}
    run(reopened.close())

    # Dimension-incompatible reopen raises instead of discarding data.
    config = BackendConfig(
        backend="faiss", dimension=4,
        extra={"store_path": str(tmp_path / "store")},
    )
    with pytest.raises(RuntimeError, match="dimension"):
        run(FaissBackend(config).initialize(config))

    # Partial store raises instead of silently starting empty.
    os.remove(tmp_path / "store" / "vector_meta.json")
    config = BackendConfig(
        backend="faiss", dimension=DIM,
        extra={"store_path": str(tmp_path / "store")},
    )
    with pytest.raises(RuntimeError, match="Partial"):
        run(FaissBackend(config).initialize(config))


def test_l2_metric_uses_raw_vectors_and_distance_scores(tmp_path):
    backend = make(tmp_path, faiss_metric="l2")

    async def scenario():
        near = VectorRecord(id="near", vector=vec(0) * 2, metadata={}, payload={})
        far = VectorRecord(id="far", vector=vec(0) * 10, metadata={}, payload={})
        await backend.add([far, near])
        results = await backend.search(SearchQuery(vector=vec(0) * 2, k=2))
        assert [r.record.id for r in results] == ["near", "far"]
        assert results[0].score == pytest.approx(1.0)
        assert 0 < results[1].score < results[0].score
        # Stored raw, not normalized away.
        assert np.allclose((await backend.get(["far"]))[0].vector, vec(0) * 10)

    run(scenario())
    run(backend.close())
