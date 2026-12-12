"""Pluggable vector backend engine for mem20.

This module provides the MemoryEngine class that uses the BackendRegistry
to support multiple vector backends (FAISS, pgvector, Qdrant, LanceDB, Milvus,
Weaviate, Memory).

The public API mirrors the existing MemoryEngine facade in api.py but delegates
vector operations to the configured backend.
"""

from __future__ import annotations

import asyncio
import logging
import os
from dataclasses import dataclass
from typing import Any, Mapping, Sequence

from memory_engine.backends.base import BackendConfig, SearchQuery, VectorBackend, VectorRecord
from memory_engine.backends.registry import BackendRegistry
from memory_engine.errors import DependencyUnavailableError

logger = logging.getLogger(__name__)

__all__ = ["MemoryEngine", "BackendConfig", "VectorRecord", "SearchQuery"]


def _as_str(value: Any, default: str = "") -> str:
    """Metadata value as a string; None/missing becomes ``default``."""
    if value is None:
        return default
    return value if isinstance(value, str) else str(value)


def _as_tags(value: Any) -> tuple[str, ...]:
    """Normalize a tags metadata value.

    A single string is one tag, not an iterable of characters
    (``tuple("abc")`` used to produce ``("a", "b", "c")``).
    """
    if value is None:
        return ()
    if isinstance(value, str):
        return (value,) if value else ()
    if isinstance(value, (list, tuple)):
        return tuple(str(tag) for tag in value)
    return (str(value),)


@dataclass(frozen=True)
class Fact:
    """A stored memory record returned by read operations."""

    id: str
    topic: str
    content: str
    ts: str
    actor: str
    tags: tuple[str, ...]
    priority: str
    epistemic_status: str
    origin: str
    valid_from: str | None = None
    valid_to: str | None = None
    confidence: float | None = None
    source: str | None = None
    raw: Mapping[str, Any] | None = None

    @classmethod
    def from_record(cls, rec: Mapping[str, Any]) -> "Fact":
        return cls(
            id=_as_str(rec.get("id")),
            topic=_as_str(rec.get("topic")),
            content=_as_str(rec.get("content")),
            ts=_as_str(rec.get("ts")),
            actor=_as_str(rec.get("actor"), "agent"),
            tags=_as_tags(rec.get("tags")),
            priority=_as_str(rec.get("priority"), "normal"),
            epistemic_status=_as_str(rec.get("epistemic_status"), "unlabeled"),
            origin=_as_str(rec.get("origin"), "grounded"),
            valid_from=rec.get("valid_from") if isinstance(rec.get("valid_from"), str) else None,
            valid_to=rec.get("valid_to") if isinstance(rec.get("valid_to"), str) else None,
            confidence=(
                float(rec["confidence"])
                if isinstance(rec.get("confidence"), (int, float))
                and not isinstance(rec.get("confidence"), bool)
                else None
            ),
            source=rec.get("source") if isinstance(rec.get("source"), str) else None,
            raw=rec,
        )

    @property
    def is_trusted(self) -> bool:
        return self.epistemic_status not in {
            "imagined",
            "hypothesis",
            "agent_generated",
            "unlabeled",
        }


@dataclass(frozen=True)
class HealthReport:
    """Result of MemoryEngine.health() — suitable for a readiness probe."""

    healthy: bool
    store_path: str
    ledger_records: int
    indexes: Mapping[str, Any]
    config: Mapping[str, Any]
    backend: str
    backend_stats: Mapping[str, Any] | None = None

    def to_dict(self) -> dict[str, Any]:
        return {
            "healthy": self.healthy,
            "store_path": self.store_path,
            "ledger_records": self.ledger_records,
            "indexes": dict(self.indexes),
            "config": dict(self.config),
            "backend": self.backend,
            "backend_stats": dict(self.backend_stats) if self.backend_stats else None,
        }


class MemoryEngine:
    """Pluggable vector backend engine for mem20.

    This engine delegates vector storage and search to a configured backend
    (FAISS, pgvector, Qdrant, etc.) while maintaining the existing mem20
    memory semantics (ledger, epistemic status, temporal queries, etc.).

    Construction does not initialize the backend; use async context manager
    or call initialize() explicitly.
    """

    def __init__(self, config: BackendConfig | None = None) -> None:
        if config is None:
            # Default to FAISS for backward compatibility (#438:
            # zero-breaking default, resolved through the registry).
            config = BackendConfig(backend="faiss", dimension=768)
        if not isinstance(config, BackendConfig):
            raise TypeError(
                f"config must be a BackendConfig or None, got {type(config).__name__}"
            )
        self._config = config
        self._backend: VectorBackend | None = None
        self._initialized = False
        self._lifecycle_lock = asyncio.Lock()

    @property
    def config(self) -> BackendConfig:
        return self._config

    @property
    def backend(self) -> VectorBackend:
        if self._backend is None or not self._initialized:
            raise RuntimeError("Backend not initialized. Call initialize() or use async context manager.")
        return self._backend

    @property
    def is_initialized(self) -> bool:
        return self._initialized

    async def initialize(self) -> None:
        """Resolve the configured backend via the registry and start it.

        Idempotent and safe under concurrent calls: exactly one
        backend instance is created. On failure no half-initialized
        backend is left behind, so close() stays safe and a retry
        starts clean.
        """
        if self._initialized:
            return
        async with self._lifecycle_lock:
            if self._initialized:
                return
            factory = BackendRegistry().get(self._config.backend)
            backend = factory(self._config)
            if not isinstance(backend, VectorBackend):
                raise TypeError(
                    f"factory for backend '{self._config.backend}' returned "
                    f"{type(backend).__name__}, not a VectorBackend"
                )
            try:
                await backend.initialize(self._config)
            except BaseException:
                try:
                    await backend.close()
                except Exception:
                    logger.exception("backend close() failed during initialize cleanup")
                raise
            self._backend = backend
            self._initialized = True
            logger.info("MemoryEngine initialized with backend: %s", self._config.backend)

    async def close(self) -> None:
        """Close the backend and release resources. Idempotent."""
        async with self._lifecycle_lock:
            backend, self._backend = self._backend, None
            self._initialized = False
            if backend is not None:
                await backend.close()

    async def __aenter__(self) -> "MemoryEngine":
        await self.initialize()
        return self

    async def __aexit__(self, exc_type, exc_val, exc_tb) -> None:
        await self.close()

    # ─── Write operations ───

    async def store(
        self,
        texts: Sequence[str],
        embeddings: Sequence[Sequence[float] | Any],
        metadatas: Sequence[Mapping[str, Any]] | None = None,
    ) -> list[str]:
        """Store texts with pre-computed embeddings.

        Returns the assigned vector IDs, in input order. A metadata
        ``id`` is used as-is and must be a non-empty string unique
        within the batch; otherwise an ID is generated. Length
        mismatches (including an empty ``metadatas`` for non-empty
        texts, which used to be silently replaced) raise ValueError
        before anything is written.
        """
        if isinstance(texts, (str, bytes)) or isinstance(embeddings, (str, bytes)):
            raise TypeError("texts and embeddings must be sequences, not strings")
        texts = list(texts)
        embeddings = list(embeddings)
        if len(texts) != len(embeddings):
            raise ValueError("texts and embeddings must have same length")
        if metadatas is None:
            metadatas = [{} for _ in texts]
        else:
            metadatas = list(metadatas)
            if len(metadatas) != len(texts):
                raise ValueError("metadatas must have same length as texts")
        if not texts:
            return []

        import numpy as np

        records = []
        ids: list[str] = []
        seen: set[str] = set()
        for i, (text, emb, meta) in enumerate(zip(texts, embeddings, metadatas)):
            if not isinstance(text, str):
                raise TypeError(f"text {i} must be a string, got {type(text).__name__}")
            if not isinstance(meta, Mapping):
                raise TypeError(f"metadata {i} must be a mapping, got {type(meta).__name__}")
            vector = np.asarray(emb, dtype=np.float32)
            if vector.ndim != 1:
                raise ValueError(f"Embedding {i} must be 1-D, got shape {vector.shape}")
            if vector.shape[0] != self._config.dimension:
                raise ValueError(
                    f"Embedding {i} dimension mismatch: expected "
                    f"{self._config.dimension}, got {vector.shape[0]}"
                )
            raw_id = meta.get("id")
            if raw_id is None:
                vec_id = f"vec-{os.urandom(8).hex()}"
            elif isinstance(raw_id, str) and raw_id.strip():
                vec_id = raw_id
            else:
                raise ValueError(f"metadata {i} id must be a non-empty string")
            if vec_id in seen:
                raise ValueError(f"duplicate id {vec_id!r} in store batch")
            seen.add(vec_id)
            ids.append(vec_id)
            records.append(VectorRecord(
                id=vec_id,
                vector=vector,
                metadata=dict(meta),
                payload={"text": text},
            ))

        await self.initialize()
        await self.backend.add(records)
        return ids

    async def recall(
        self,
        query_embedding: Sequence[float] | Any,
        k: int = 10,
        filter: Mapping[str, Any] | None = None,
    ) -> list[Fact]:
        """Vector similarity search (semantic recall).

        Returns Fact objects sorted by relevance, best first.
        """
        import numpy as np

        vector = np.asarray(query_embedding, dtype=np.float32)
        if vector.ndim != 1:
            raise ValueError("Query embedding must be 1-D")
        if vector.shape[0] != self._config.dimension:
            raise ValueError(
                f"Query dimension mismatch: expected {self._config.dimension}, "
                f"got {vector.shape[0]}"
            )
        if filter is not None and not isinstance(filter, Mapping):
            raise TypeError(f"filter must be a mapping or None, got {type(filter).__name__}")

        await self.initialize()
        query = SearchQuery(
            vector=vector, k=k, filter=dict(filter) if filter else None
        )
        results = await self.backend.search(query)
        return [
            Fact(
                id=r.record.id,
                topic=_as_str(r.record.metadata.get("topic")),
                content=_as_str(r.record.payload.get("text")),
                ts=_as_str(r.record.metadata.get("ts")),
                actor=_as_str(r.record.metadata.get("actor"), "agent"),
                tags=_as_tags(r.record.metadata.get("tags")),
                priority=_as_str(r.record.metadata.get("priority"), "normal"),
                epistemic_status=_as_str(
                    r.record.metadata.get("epistemic_status"), "unlabeled"
                ),
                origin=_as_str(r.record.metadata.get("origin"), "grounded"),
                raw=r.record.metadata,
            )
            for r in results
        ]

    async def search(
        self,
        query: str,
        k: int = 10,
        filter: Mapping[str, Any] | None = None,
    ) -> list[Fact]:
        """Text-based search (requires an embedding model).

        No embedding model is configured on this engine, so this
        raises DependencyUnavailableError rather than guessing;
        use recall() with a pre-computed embedding.
        """
        raise DependencyUnavailableError(
            "Text-based search requires embedding model. Use recall() with pre-computed embeddings."
        )

    async def delete(self, ids: Sequence[str]) -> None:
        """Delete vectors by ID. Missing IDs are ignored by the backend."""
        if isinstance(ids, (str, bytes)):
            raise TypeError("ids must be a sequence of strings, not a string")
        ids = list(ids)
        for id_ in ids:
            if not isinstance(id_, str) or not id_.strip():
                raise ValueError("ids must be non-empty strings")
        if not ids:
            return
        await self.initialize()
        await self.backend.delete(ids)

    async def compact(self) -> None:
        """Compact the index (reclaim deleted space, rebuild)."""
        await self.initialize()
        await self.backend.compact()

    async def stats(self) -> Mapping[str, Any]:
        """Get engine and backend statistics."""
        await self.initialize()
        backend_stats = await self.backend.stats()
        return {
            "backend": self._config.backend,
            "backend_name": backend_stats.backend_name,
            "backend_version": backend_stats.backend_version,
            "index_type": backend_stats.index_type,
            "num_vectors": backend_stats.num_vectors,
            "dimension": backend_stats.dimension,
            "index_size_bytes": backend_stats.index_size_bytes,
            "build_time_seconds": backend_stats.build_time_seconds,
        }

    def health(self) -> HealthReport:
        """Readiness probe based on actual engine state.

        Synchronous, so it reports initialization state and the
        non-secret config summary only; it does not claim a backend
        round-trip it did not perform (the old version returned
        healthy=True with empty config/indexes unconditionally once
        initialized). Use stats() for live backend numbers.
        """
        store_path = ""
        if self._config.backend == "faiss":
            store_path = str(
                self._config.extra.get("store_path")
                or os.environ.get("MEM20_STORE_PATH", "~/.mem20/store")
            )
        return HealthReport(
            healthy=self._initialized and self._backend is not None,
            store_path=store_path,
            # This engine has no ledger; -1 = not applicable, not empty.
            ledger_records=-1,
            indexes={
                "backend": self._config.backend,
                "initialized": self._initialized,
            },
            config={
                "backend": self._config.backend,
                "dimension": self._config.dimension,
                "faiss_index_type": self._config.faiss_index_type,
            },
            backend=self._config.backend,
        )
