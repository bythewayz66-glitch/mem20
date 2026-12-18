"""Conformance test suite for VectorBackend implementations (#439).

All vector backends must pass these tests. ``--backend`` accepts a
comma-separated list and every named backend is parametrized for real
(see ``pytest_generate_tests`` in conftest.py):

    pytest tests/backends/conformance.py -v --backend=faiss,memory

An explicitly requested backend that is not registered FAILS the suite
instead of skipping: a green run must mean the named backend was
actually tested, never that it was absent (the old skip let CI report
conformance for pgvector/qdrant, which do not exist in-tree).

Scale: the issue's headline numbers (1M vectors / 1000 latency queries,
10 writers x 10k) are the production-scale targets. CI defaults are
scaled down so the gate finishes in minutes; the environment variables
``MEM20_CONFORMANCE_LATENCY_VECTORS``, ``MEM20_CONFORMANCE_LATENCY_QUERIES``,
``MEM20_CONFORMANCE_LATENCY_P99_MS`` and
``MEM20_CONFORMANCE_PER_WRITER`` raise them back to spec scale for
nightly/manual runs. The scale actually used is printed by each test.
"""

from __future__ import annotations

import asyncio
import os
import time
from typing import Any, Optional

import numpy as np
import pytest
import pytest_asyncio

from memory_engine.backends import UNAVAILABLE_BACKENDS
from memory_engine.backends.base import BackendConfig, SearchQuery, VectorBackend, VectorRecord
from memory_engine.backends.registry import registry


def _env_positive_int(name: str, default: int) -> int:
    raw = os.environ.get(name)
    if raw is None:
        return default
    try:
        value = int(raw)
    except ValueError:
        pytest.fail(f"{name}={raw!r} is not an integer")
    if value <= 0:
        pytest.fail(f"{name}={value} must be positive")
    return value


def _config_for(
    backend_name: str, dimension: int, store_path: Optional[str] = None
) -> BackendConfig:
    extra: dict[str, Any] = {"store_path": store_path} if store_path else {}
    if backend_name == "faiss":
        return BackendConfig(
            backend=backend_name, dimension=dimension,
            faiss_index_type="HNSW32", extra=extra,
        )
    if backend_name == "memory":
        return BackendConfig(
            backend=backend_name, dimension=dimension,
            memory_backend="flat", extra=extra,
        )
    return BackendConfig(backend=backend_name, dimension=dimension, extra=extra)


# ─── Fixtures ───

@pytest.fixture(scope="session")
def dimension() -> int:
    return 768


@pytest_asyncio.fixture(scope="function")
async def backend(backend_name: str, dimension: int) -> VectorBackend:
    """Create and initialize a fresh backend for each test.

    ``backend_name`` is parametrized from ``--backend`` in conftest.py.
    A requested-but-unregistered backend is a failure, not a skip.
    """
    if backend_name not in registry:
        reason = (
            UNAVAILABLE_BACKENDS.get(backend_name)
            or registry.discovery_errors.get(backend_name)
            or "not registered"
        )
        pytest.fail(
            f"Requested backend '{backend_name}' is not available: {reason}. "
            f"Registered backends: {registry.list()}. Refusing to skip an "
            "explicitly requested backend — a green conformance run must "
            "mean this backend was actually tested."
        )
    config = _config_for(backend_name, dimension)
    b = registry.create(config)
    await b.initialize(config)
    yield b
    await b.close()


# ─── Helpers ───

def rand_vec(dim: int) -> np.ndarray:
    v = np.random.randn(dim).astype(np.float32)
    return v / (np.linalg.norm(v) + 1e-8)


def make_records(n: int, dim: int, tag: str = "test") -> list[VectorRecord]:
    return [
        VectorRecord(
            id=f"{tag}-{i}",
            vector=rand_vec(dim),
            metadata={"tag": tag, "index": i},
            payload={"text": f"Document {i}"},
        )
        for i in range(n)
    ]


# ─── Tests ───

class TestBackendConformance:
    """Tests that every VectorBackend must pass."""

    @pytest.mark.asyncio
    async def test_add_and_search(self, backend: VectorBackend) -> None:
        records = make_records(100, 768)
        await backend.add(records)

        query = SearchQuery(vector=rand_vec(768), k=10)
        results = await backend.search(query)

        assert len(results) == 10
        assert all(0 <= r.score <= 1 for r in results)
        assert all(r.rank == i for i, r in enumerate(results))

    @pytest.mark.asyncio
    async def test_search_returns_correct_ids(self, backend: VectorBackend) -> None:
        records = make_records(50, 768)
        await backend.add(records)

        # Search with one of the inserted vectors (should get itself at rank 0)
        query_vec = records[0].vector
        results = await backend.search(SearchQuery(vector=query_vec, k=5))

        assert len(results) >= 1
        assert results[0].record.id == records[0].id
        assert results[0].score > 0.99  # Near-exact match

    @pytest.mark.asyncio
    async def test_filter_exact_match(self, backend: VectorBackend) -> None:
        if not backend.supports_filter:
            pytest.skip("Backend does not support filter")

        records_a = make_records(50, 768, "tagA")
        records_b = make_records(50, 768, "tagB")
        await backend.add(records_a + records_b)

        query = SearchQuery(vector=rand_vec(768), k=10, filter={"tag": "tagA"})
        results = await backend.search(query)

        # 50 records match, so a working exact-match filter fills k=10
        # entirely with matching records (not merely "at most 10").
        assert len(results) == 10
        assert all(r.record.metadata.get("tag") == "tagA" for r in results)

    @pytest.mark.asyncio
    async def test_filter_expression(self, backend: VectorBackend) -> None:
        if not backend.supports_filter_expr:
            pytest.skip("Backend does not support filter_expr")

        records = [
            VectorRecord(
                id=f"item-{i}",
                vector=rand_vec(768),
                metadata={"category": "A" if i % 2 == 0 else "B", "value": i},
                payload={},
            )
            for i in range(100)
        ]
        await backend.add(records)

        # The shared filter_expr grammar (memory_engine.backends.base):
        # comparisons over metadata with AND/OR/NOT. Category A is the
        # even ids; value >= 50 keeps 25 of them, so k=10 fills entirely
        # with matching records.
        query = SearchQuery(
            vector=rand_vec(768), k=10,
            filter_expr="category = 'A' AND value >= 50",
        )
        results = await backend.search(query)
        assert len(results) == 10
        assert all(r.record.metadata.get("category") == "A" for r in results)
        assert all(r.record.metadata.get("value", 0) >= 50 for r in results)

    @pytest.mark.asyncio
    async def test_payload_storage(self, backend: VectorBackend) -> None:
        if not backend.supports_payload:
            pytest.skip("Backend does not support payload")

        records = [
            VectorRecord(
                id=f"payload-{i}",
                vector=rand_vec(768),
                metadata={},
                payload={"text": f"Content {i}", "data": {"nested": i}},
            )
            for i in range(20)
        ]
        await backend.add(records)

        results = await backend.search(SearchQuery(vector=rand_vec(768), k=5, include_payload=True))
        assert len(results) == 5
        assert all("text" in r.record.payload for r in results)
        assert all("data" in r.record.payload for r in results)

    @pytest.mark.asyncio
    async def test_search_exclude_payload(self, backend: VectorBackend) -> None:
        records = make_records(10, 768)
        await backend.add(records)

        results = await backend.search(SearchQuery(vector=rand_vec(768), k=5, include_payload=False))
        assert all(r.record.payload == {} for r in results)

    @pytest.mark.asyncio
    async def test_search_exclude_vector(self, backend: VectorBackend) -> None:
        records = make_records(10, 768)
        await backend.add(records)

        results = await backend.search(SearchQuery(vector=rand_vec(768), k=5, include_vector=False))
        assert all(r.record.vector.size == 0 for r in results)

    @pytest.mark.asyncio
    async def test_delete(self, backend: VectorBackend) -> None:
        if not backend.supports_delete:
            pytest.skip("Backend does not support delete")

        records = make_records(20, 768)
        await backend.add(records)

        # Delete first 10
        await backend.delete([r.id for r in records[:10]])

        results = await backend.search(SearchQuery(vector=rand_vec(768), k=20))
        remaining_ids = {r.record.id for r in results}
        deleted_ids = {r.id for r in records[:10]}
        survivor_ids = {r.id for r in records[10:]}

        # Deleted IDs must not appear anywhere in search results, and
        # every survivor must still be there.
        assert remaining_ids == survivor_ids
        assert not (remaining_ids & deleted_ids)
        assert (await backend.stats()).num_vectors == 10
        assert await backend.get([r.id for r in records[:10]]) == [None] * 10

    @pytest.mark.asyncio
    async def test_update(self, backend: VectorBackend) -> None:
        if not backend.supports_update:
            pytest.skip("Backend does not support update")

        records = make_records(10, 768)
        await backend.add(records)

        # Update first record with new vector
        new_vec = rand_vec(768)
        updated = VectorRecord(
            id=records[0].id,
            vector=new_vec,
            metadata={"updated": True},
            payload={"text": "UPDATED"},
        )
        await backend.update([updated])

        # Search with new vector should find updated record at rank 0
        results = await backend.search(SearchQuery(vector=new_vec, k=5))
        assert results[0].record.id == records[0].id
        assert results[0].record.metadata.get("updated") is True
        assert results[0].record.payload.get("text") == "UPDATED"

    @pytest.mark.asyncio
    async def test_persist_restore(self, backend: VectorBackend, tmp_path) -> None:
        if not backend.supports_persist:
            pytest.skip("Backend does not support persist")

        records = make_records(100, 768)
        await backend.add(records)

        backup_path = tmp_path / "backup"
        await backend.backup(str(backup_path))

        # Restore into a brand-new instance on a fresh store. Sharing
        # the original store would let a persistent backend "restore"
        # data it had simply loaded from disk, passing even with a
        # broken backup.
        config = _config_for(
            backend.name, 768, store_path=str(tmp_path / "restored-store")
        )
        new_backend = registry.create(config)
        await new_backend.initialize(config)
        try:
            assert (await new_backend.stats()).num_vectors == 0
            await new_backend.restore(str(backup_path))

            # Every record came back, exactly.
            assert (await new_backend.stats()).num_vectors == 100
            get_results = await new_backend.get([r.id for r in records])
            for original, restored in zip(records, get_results):
                assert restored is not None, f"{original.id} missing after restore"
                assert restored.metadata == original.metadata
                assert restored.payload == original.payload
                np.testing.assert_allclose(
                    restored.vector, original.vector, rtol=1e-6, atol=1e-6
                )

            # And the restored index is searchable: a record's own
            # vector finds itself at rank 0.
            results = await new_backend.search(
                SearchQuery(vector=records[50].vector, k=10)
            )
            assert len(results) == 10
            assert results[0].record.id == records[50].id
        finally:
            await new_backend.close()

    @pytest.mark.asyncio
    async def test_recall_at_k(self, backend: VectorBackend) -> None:
        """Ground-truth recall@10 >= 0.95 against brute-force cosine.

        Runs for every backend: exact backends must score 1.0 and ANN
        backends at least 0.95. (The old version only checked that a
        queried record appeared in its own top-10, which is not
        recall@10, and skipped by backend name.)
        """
        np.random.seed(439)
        n = 5000
        records = make_records(n, 768)
        await backend.add(records)

        matrix = np.stack([r.vector for r in records])  # unit-norm rows
        queries = [rand_vec(768) for _ in range(50)]
        recalls = []
        for query in queries:
            truth = {
                records[i].id
                for i in np.argsort(-(matrix @ query))[:10]
            }
            results = await backend.search(SearchQuery(vector=query, k=10))
            found_ids = {r.record.id for r in results}
            recalls.append(len(found_ids & truth) / 10)

        recall = sum(recalls) / len(recalls)
        print(f"Backend {backend.name}: recall@10={recall:.3f} over {n} vectors")
        assert recall >= 0.95, f"Recall@10 = {recall:.3f} < 0.95"

    @pytest.mark.asyncio
    async def test_latency_p99(self, backend: VectorBackend) -> None:
        """Latency p99 under threshold for ANN (HNSW) backends.

        Issue target: p99 < 50ms over 1M vectors / 1000 queries. The
        CI default keeps the 50ms threshold but scales the corpus to
        5k vectors / 200 queries (adding 50k HNSW vectors made this
        single test dominate the suite); set
        MEM20_CONFORMANCE_LATENCY_VECTORS=1000000 and
        MEM20_CONFORMANCE_LATENCY_QUERIES=1000 for the spec-scale run.
        Query vectors are generated before timing so generation cost
        is not billed to the backend.
        """
        # Every backend runs this: ANN backends against the HNSW target,
        # the memory backend's flat exact search against the same budget
        # at CI scale (5k vectors). No capability skip.

        n = _env_positive_int("MEM20_CONFORMANCE_LATENCY_VECTORS", 5000)
        n_queries = _env_positive_int("MEM20_CONFORMANCE_LATENCY_QUERIES", 200)
        p99_budget_ms = _env_positive_int("MEM20_CONFORMANCE_LATENCY_P99_MS", 50)
        np.random.seed(440)
        records = make_records(n, 768)
        await backend.add(records)
        queries = [rand_vec(768) for _ in range(n_queries)]

        for query in queries[:10]:  # warm up
            await backend.search(SearchQuery(vector=query, k=10))

        # Median of 3 runs per query: a single scheduler hiccup on a
        # shared CI runner otherwise lands in p99 and fails the gate
        # for reasons unrelated to the backend.
        latencies = []
        for query in queries:
            runs = []
            for _ in range(3):
                start = time.perf_counter()
                await backend.search(SearchQuery(vector=query, k=10))
                runs.append((time.perf_counter() - start) * 1000)  # ms
            latencies.append(sorted(runs)[1])

        latencies.sort()
        p99 = latencies[min(len(latencies) - 1, int(0.99 * len(latencies)))]
        p50 = latencies[len(latencies) // 2]

        print(
            f"Backend {backend.name}: n={n} queries={n_queries} "
            f"p50={p50:.1f}ms p99={p99:.1f}ms budget={p99_budget_ms}ms"
        )
        assert p99 < p99_budget_ms, (
            f"p99 latency {p99:.1f}ms exceeds {p99_budget_ms}ms "
            f"at n={n}, queries={n_queries}"
        )

    @pytest.mark.asyncio
    async def test_concurrent_writes(self, backend: VectorBackend) -> None:
        """10 concurrent writers, no data loss.

        CI default is 1000 vectors per writer; the issue's 10k per
        writer is MEM20_CONFORMANCE_PER_WRITER=10000.
        """
        n_writers = 10
        n_per_writer = _env_positive_int("MEM20_CONFORMANCE_PER_WRITER", 1000)

        async def writer(writer_id: int) -> list[str]:
            records = [
                VectorRecord(
                    id=f"writer{writer_id}-{i}",
                    vector=rand_vec(768),
                    metadata={"writer": writer_id},
                    payload={},
                )
                for i in range(n_per_writer)
            ]
            await backend.add(records)
            return [r.id for r in records]

        written = await asyncio.gather(*[writer(i) for i in range(n_writers)])

        # Verify all written: exact count, and every writer's first and
        # last record is retrievable (count alone could hide one
        # writer's records overwriting another's).
        stats = await backend.stats()
        expected = n_writers * n_per_writer
        assert stats.num_vectors == expected, f"Expected {expected} vectors, got {stats.num_vectors}"
        probe_ids = [ids[0] for ids in written] + [ids[-1] for ids in written]
        probes = await backend.get(probe_ids)
        assert all(p is not None for p in probes)
        assert [p.id for p in probes] == probe_ids

    @pytest.mark.asyncio
    async def test_stats(self, backend: VectorBackend) -> None:
        records = make_records(100, 768)
        await backend.add(records)

        stats = await backend.stats()

        assert stats.num_vectors == 100
        assert stats.dimension == 768
        assert stats.index_size_bytes > 0
        assert stats.backend_name == backend.name
        assert stats.backend_version
        assert stats.index_type
        assert stats.build_time_seconds >= 0

    @pytest.mark.asyncio
    async def test_get(self, backend: VectorBackend) -> None:
        records = make_records(20, 768)
        await backend.add(records)

        results = await backend.get([records[0].id, records[5].id, "nonexistent"])

        assert results[0] is not None
        assert results[0].id == records[0].id
        assert results[1] is not None
        assert results[1].id == records[5].id
        assert results[2] is None

    @pytest.mark.asyncio
    async def test_compact(self, backend: VectorBackend) -> None:
        """Compact preserves exactly the survivors, still searchable.

        The old assertion (``after <= before``) passed even when
        compact destroyed every vector — the exact #437 faiss bug.
        """
        records = make_records(100, 768)
        await backend.add(records)
        deleted, survivors = records[:50], records[50:]
        await backend.delete([r.id for r in deleted])
        assert (await backend.stats()).num_vectors == 50

        await backend.compact()

        # Equality, not <=: compact must lose nothing and resurrect
        # nothing.
        assert (await backend.stats()).num_vectors == 50
        got = await backend.get([r.id for r in survivors])
        assert [g.id if g is not None else None for g in got] == [
            r.id for r in survivors
        ]
        assert await backend.get([r.id for r in deleted]) == [None] * 50

        # Survivors remain searchable after the rebuild: each sampled
        # survivor finds itself at rank 0, and a full-width search
        # returns exactly the survivor set.
        for sample in (survivors[0], survivors[len(survivors) // 2], survivors[-1]):
            results = await backend.search(SearchQuery(vector=sample.vector, k=5))
            assert results[0].record.id == sample.id
        results = await backend.search(SearchQuery(vector=rand_vec(768), k=50))
        assert {r.record.id for r in results} == {r.id for r in survivors}

    @pytest.mark.asyncio
    async def test_dimension_mismatch_raises(self, backend: VectorBackend) -> None:
        wrong_dim = VectorRecord(
            id="wrong-dim",
            vector=rand_vec(512),  # Wrong dimension
            metadata={},
            payload={},
        )
        with pytest.raises(ValueError):
            await backend.add([wrong_dim])

    @pytest.mark.asyncio
    async def test_empty_search(self, backend: VectorBackend) -> None:
        results = await backend.search(SearchQuery(vector=rand_vec(768), k=10))
        assert results == []

    @pytest.mark.asyncio
    async def test_k_larger_than_dataset(self, backend: VectorBackend) -> None:
        records = make_records(5, 768)
        await backend.add(records)

        results = await backend.search(SearchQuery(vector=rand_vec(768), k=100))
        assert len(results) == 5


