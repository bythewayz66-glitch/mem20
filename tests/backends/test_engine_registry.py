"""Unit tests for MemoryEngine wired to BackendRegistry (#438).

memory_engine/engine.py already delegated to a registry-created
backend with a faiss default; these tests pin that contract (default
faiss resolves, async-with lifecycle, store/recall/search/delete/
compact/stats preserved) plus the defects found in it:

- initialize() failure left a half-initialized backend attached and
  concurrent initialize() calls could each create a backend
- store() silently replaced an empty metadatas list (masking a length
  mismatch), accepted duplicate ids in one batch, and only failed on
  dimension mismatch inside the backend
- recall() turned a string tags value into a tuple of characters
- health() returned healthy=True with empty config/indexes without
  checking anything, and config leaked via __dict__ probing
- a non-BackendConfig config was accepted until initialize() blew up
  deep inside the registry
"""

from __future__ import annotations

import asyncio

import pytest

from memory_engine.backends.base import BackendConfig
from memory_engine.engine import Fact, MemoryEngine
from memory_engine.errors import DependencyUnavailableError

DIM = 8


def run(coro):
    return asyncio.run(coro)


def emb(i: int) -> list[float]:
    v = [0.0] * DIM
    v[i % DIM] = 1.0
    return v


def memory_engine() -> MemoryEngine:
    return MemoryEngine(BackendConfig(backend="memory", dimension=DIM))


def test_default_config_is_faiss_and_resolves(tmp_path):
    engine = MemoryEngine()
    assert engine.config.backend == "faiss"
    assert engine.config.dimension == 768
    assert engine.is_initialized is False
    assert engine.health().healthy is False

    # Same default backend, small dimension + isolated store: the
    # registry must resolve "faiss" and round-trip through it.
    config = BackendConfig(
        backend="faiss", dimension=DIM,
        extra={"store_path": str(tmp_path / "store")},
    )

    async def scenario():
        async with MemoryEngine(config) as eng:
            assert eng.backend.name == "faiss"
            ids = await eng.store(["hello"], [emb(0)], [{"id": "x", "topic": "t"}])
            assert ids == ["x"]
            facts = await eng.recall(emb(0), k=1)
            assert [(f.id, f.content, f.topic) for f in facts] == [("x", "hello", "t")]
            stats = await eng.stats()
            assert stats["backend"] == "faiss"
            assert stats["num_vectors"] == 1
            assert eng.health().healthy is True
        assert eng.is_initialized is False
        assert eng.health().healthy is False

    run(scenario())


def test_memory_backend_roundtrip_and_preserved_api():
    async def scenario():
        async with memory_engine() as eng:
            ids = await eng.store(
                ["alpha", "beta"], [emb(0), emb(1)],
                [{"id": "a", "tags": "solo"}, {"id": "b", "tags": ["x", "y"]}],
            )
            assert ids == ["a", "b"]
            facts = await eng.recall(emb(0), k=2)
            assert facts[0].id == "a"
            assert facts[0].tags == ("solo",)  # not ("s", "o", "l", "o")
            assert facts[0].epistemic_status == "unlabeled"
            await eng.delete(["a"])
            assert (await eng.stats())["num_vectors"] == 1
            await eng.compact()
            assert (await eng.stats())["num_vectors"] == 1
            with pytest.raises(DependencyUnavailableError):
                await eng.search("alpha")

    run(scenario())


def test_lazy_initialize_and_idempotent_close():
    async def scenario():
        eng = memory_engine()
        await eng.store(["x"], [emb(0)])  # auto-initializes
        assert eng.is_initialized is True
        backend = eng.backend
        await eng.initialize()  # idempotent, same instance
        assert eng.backend is backend
        await eng.close()
        await eng.close()
        assert eng.is_initialized is False
        with pytest.raises(RuntimeError, match="not initialized"):
            _ = eng.backend
        # Reusable after close.
        await eng.store(["y"], [emb(1)])
        assert eng.is_initialized is True
        await eng.close()

    run(scenario())


def test_concurrent_initialize_creates_one_backend():
    async def scenario():
        eng = memory_engine()
        await asyncio.gather(*(eng.initialize() for _ in range(5)))
        backend = eng.backend
        await eng.initialize()
        assert eng.backend is backend
        await eng.close()

    run(scenario())


def test_unknown_backend_fails_clean():
    async def scenario():
        eng = MemoryEngine(BackendConfig(backend="nope", dimension=DIM))
        with pytest.raises(KeyError, match="Unknown backend 'nope'.*faiss"):
            await eng.initialize()
        assert eng.is_initialized is False
        with pytest.raises(RuntimeError, match="not initialized"):
            _ = eng.backend
        await eng.close()  # safe after failed initialize

    run(scenario())


def test_backend_initialize_failure_leaves_no_half_state(tmp_path):
    config = BackendConfig(
        backend="faiss", dimension=DIM, faiss_index_type="BOGUS",
        extra={"store_path": str(tmp_path / "store")},
    )

    async def scenario():
        eng = MemoryEngine(config)
        with pytest.raises(ValueError, match="faiss_index_type"):
            await eng.initialize()
        assert eng.is_initialized is False
        await eng.close()
        # Retry starts clean (fails the same way, not stuck).
        with pytest.raises(ValueError, match="faiss_index_type"):
            await eng.initialize()
        assert eng.is_initialized is False

    run(scenario())


def test_config_type_validated_at_construction():
    with pytest.raises(TypeError, match="BackendConfig"):
        MemoryEngine("faiss")  # type: ignore[arg-type]


def test_store_validation():
    async def scenario():
        eng = memory_engine()
        with pytest.raises(ValueError, match="metadatas"):
            await eng.store(["a", "b"], [emb(0), emb(1)], [])
        with pytest.raises(ValueError, match="same length"):
            await eng.store(["a"], [emb(0), emb(1)])
        with pytest.raises(ValueError, match="duplicate id"):
            await eng.store(["a", "b"], [emb(0), emb(1)],
                            [{"id": "dup"}, {"id": "dup"}])
        with pytest.raises(ValueError, match="non-empty string"):
            await eng.store(["a"], [emb(0)], [{"id": 7}])
        with pytest.raises(ValueError, match="dimension"):
            await eng.store(["a"], [[1.0, 0.0]])
        with pytest.raises(TypeError, match="sequences"):
            await eng.store("abc", [emb(0)])
        assert await eng.store([], []) == []
        assert eng.is_initialized is False  # nothing written, no backend spun up
        await eng.close()

    run(scenario())


def test_recall_and_delete_validation():
    async def scenario():
        eng = memory_engine()
        await eng.store(["a"], [emb(0)], [{"id": "a", "tag": "keep"}])
        with pytest.raises(ValueError, match="dimension"):
            await eng.recall([1.0, 0.0])
        facts = await eng.recall(emb(0), k=1, filter={"tag": "keep"})
        assert [f.id for f in facts] == ["a"]
        with pytest.raises(TypeError, match="sequence"):
            await eng.delete("a")
        await eng.delete([])  # no-op
        assert (await eng.stats())["num_vectors"] == 1
        await eng.close()

    run(scenario())


def test_health_reports_real_state_without_secrets():
    config = BackendConfig(
        backend="memory", dimension=DIM,
        qdrant_api_key="should-not-leak",
    )
    eng = MemoryEngine(config)
    report = eng.health()
    assert report.healthy is False
    assert report.backend == "memory"
    assert report.config["dimension"] == DIM
    assert "should-not-leak" not in str(report.to_dict())
    assert report.ledger_records == -1  # no ledger on this engine

    async def scenario():
        await eng.initialize()
        assert eng.health().healthy is True
        assert eng.health().indexes["initialized"] is True
        await eng.close()
        assert eng.health().healthy is False

    run(scenario())


def test_fact_from_record_normalizes_fields():
    fact = Fact.from_record({
        "id": 3, "topic": None, "tags": "one", "confidence": "high",
        "valid_from": 123, "source": "ledger",
    })
    assert fact.id == "3"
    assert fact.topic == ""
    assert fact.tags == ("one",)
    assert fact.confidence is None
    assert fact.valid_from is None
    assert fact.source == "ledger"
    assert fact.actor == "agent"
    assert Fact.from_record({"tags": ["a", 2]}).tags == ("a", "2")
