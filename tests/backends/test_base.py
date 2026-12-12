"""Unit tests for the VectorBackend ABC + core dataclasses (#435).

The ABC/dataclasses already existed in-tree; these tests pin the contract
from the issue (21 abstract members, frozen+slots dataclasses, capability
flags, lifecycle/write/read/maintenance methods) and the validation that
was missing: list vectors crashed with AttributeError, and empty ids,
NaN vectors, bool k, negative stats, and non-finite scores were accepted.
"""

from __future__ import annotations

import dataclasses

import numpy as np
import pytest

from memory_engine.backends.base import (
    BackendConfig,
    IndexStats,
    SearchQuery,
    SearchResult,
    VectorBackend,
    VectorRecord,
)

CAPABILITY_FLAGS = {
    "supports_filter",
    "supports_filter_expr",
    "supports_payload",
    "supports_delete",
    "supports_update",
    "supports_persist",
    "supports_replica",
    "is_distributed",
    "max_dimension",
}
OPERATIONS = {
    "initialize",
    "close",
    "add",
    "delete",
    "update",
    "search",
    "get",
    "compact",
    "stats",
    "backup",
    "restore",
}


def vec(*values: float) -> np.ndarray:
    return np.array(values, dtype=np.float32)


def record(**overrides) -> VectorRecord:
    kwargs = {"id": "a", "vector": vec(1.0, 0.0), "metadata": {}, "payload": {}}
    kwargs.update(overrides)
    return VectorRecord(**kwargs)


# ── ABC contract ──────────────────────────────────────────────────────────


def test_abc_has_20_plus_abstract_methods_covering_the_spec() -> None:
    abstract = set(VectorBackend.__abstractmethods__)
    assert len(abstract) >= 20
    assert CAPABILITY_FLAGS <= abstract
    assert OPERATIONS <= abstract
    assert "name" in abstract


def test_abc_cannot_be_instantiated() -> None:
    with pytest.raises(TypeError):
        VectorBackend()  # type: ignore[abstract]


def test_partial_implementation_cannot_be_instantiated() -> None:
    class Partial(VectorBackend):
        @property
        def name(self) -> str:
            return "partial"

    with pytest.raises(TypeError):
        Partial()  # type: ignore[abstract]


# ── Dataclass shape ───────────────────────────────────────────────────────


@pytest.mark.parametrize(
    "cls", [VectorRecord, SearchQuery, SearchResult, IndexStats, BackendConfig]
)
def test_dataclasses_are_frozen_and_slotted(cls) -> None:
    assert cls.__dataclass_params__.frozen
    assert hasattr(cls, "__slots__")


def test_frozen_record_rejects_attribute_assignment() -> None:
    with pytest.raises(dataclasses.FrozenInstanceError):
        record().id = "b"  # type: ignore[misc]


def test_record_defaults_metadata_and_payload() -> None:
    r = VectorRecord(id="a", vector=vec(1.0))
    assert r.metadata == {}
    assert r.payload == {}


def test_record_defensively_copies_vector_and_dicts() -> None:
    source = vec(1.0, 2.0)
    metadata = {"tag": "x"}
    r = record(vector=source, metadata=metadata)
    source[0] = 99.0
    metadata["tag"] = "y"
    assert r.vector[0] == 1.0
    assert r.metadata == {"tag": "x"}


def test_record_accepts_list_vector_and_coerces_float32() -> None:
    r = record(vector=[1, 2, 3])
    assert r.vector.dtype == np.float32
    assert r.vector.tolist() == [1.0, 2.0, 3.0]


def test_record_empty_vector_is_the_omitted_sentinel() -> None:
    # Backends return this when include_vector=False; add() rejects it via
    # the dimension check. It must stay constructible.
    assert record(vector=vec()).vector.size == 0


# ── Validation ────────────────────────────────────────────────────────────


@pytest.mark.parametrize(
    "overrides",
    [
        {"id": ""},
        {"id": "   "},
        {"id": 7},
        {"vector": np.zeros((2, 2), dtype=np.float32)},
        {"vector": vec(float("nan"))},
        {"vector": vec(float("inf"))},
        {"vector": "not-a-vector"},
        {"metadata": None},
        {"payload": [("k", "v")]},
    ],
)
def test_record_rejects_invalid_fields(overrides) -> None:
    with pytest.raises(ValueError):
        record(**overrides)


@pytest.mark.parametrize(
    "kwargs",
    [
        {"vector": vec()},
        {"vector": vec(float("nan"))},
        {"vector": vec(1.0), "k": 0},
        {"vector": vec(1.0), "k": True},
        {"vector": vec(1.0), "k": 1.5},
        {"vector": vec(1.0), "filter": "tag=x"},
        {"vector": vec(1.0), "filter_expr": 42},
        {"vector": vec(1.0), "include_payload": "yes"},
    ],
)
def test_search_query_rejects_invalid_fields(kwargs) -> None:
    with pytest.raises(ValueError):
        SearchQuery(**kwargs)


def test_search_query_defaults_and_filter_copy() -> None:
    filter_ = {"tag": "x"}
    q = SearchQuery(vector=vec(1.0), filter=filter_)
    filter_["tag"] = "y"
    assert q.k == 10
    assert q.filter == {"tag": "x"}
    assert q.include_payload is True
    assert q.include_vector is False


@pytest.mark.parametrize(
    "score,rank",
    [(float("nan"), 0), (float("inf"), 0), ("high", 0), (True, 0), (0.5, -1), (0.5, True)],
)
def test_search_result_rejects_invalid_score_or_rank(score, rank) -> None:
    with pytest.raises(ValueError):
        SearchResult(record=record(), score=score, rank=rank)


def test_search_result_accepts_negative_cosine_score() -> None:
    # MemoryBackend returns raw cosine in [-1, 1]; only finiteness is universal.
    result = SearchResult(record=record(), score=-0.25, rank=0)
    assert result.score == -0.25


def stats(**overrides) -> IndexStats:
    kwargs = {
        "num_vectors": 3,
        "dimension": 768,
        "index_size_bytes": 1024,
        "backend_name": "memory",
        "backend_version": "flat",
        "index_type": "flat",
        "build_time_seconds": 0.5,
    }
    kwargs.update(overrides)
    return IndexStats(**kwargs)


@pytest.mark.parametrize(
    "overrides",
    [
        {"num_vectors": -1},
        {"dimension": 0},
        {"index_size_bytes": -1},
        {"backend_name": ""},
        {"build_time_seconds": -0.1},
        {"build_time_seconds": float("nan")},
    ],
)
def test_index_stats_rejects_invalid_fields(overrides) -> None:
    with pytest.raises(ValueError):
        stats(**overrides)


@pytest.mark.parametrize(
    "kwargs",
    [
        {"backend": "", "dimension": 768},
        {"backend": "faiss", "dimension": 0},
        {"backend": "faiss", "dimension": True},
        {"backend": "faiss", "dimension": 768, "extra": "nope"},
    ],
)
def test_backend_config_rejects_invalid_fields(kwargs) -> None:
    with pytest.raises(ValueError):
        BackendConfig(**kwargs)


def test_backend_config_extra_defaults_to_fresh_dict() -> None:
    a = BackendConfig(backend="faiss", dimension=768)
    b = BackendConfig(backend="faiss", dimension=768)
    a.extra["k"] = "v"
    assert b.extra == {}
