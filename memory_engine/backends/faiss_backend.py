"""FAISS vector backend implementation.

Wraps the existing FAISS index logic from memory_engine.memory into the
VectorBackend interface.
"""

from __future__ import annotations

import json
import logging
import os
import threading
from pathlib import Path
from typing import Any, Optional

import numpy as np

from memory_engine.backends.base import (
    BackendConfig,
    IndexStats,
    SearchQuery,
    SearchResult,
    VectorBackend,
    VectorRecord,
    evaluate_filter_expr,
)

logger = logging.getLogger(__name__)

# Try to import faiss; if not available, backend will raise on initialize
try:
    import faiss

    FAISS_AVAILABLE = True
except ImportError:
    faiss = None  # type: ignore
    FAISS_AVAILABLE = False


class FaissBackend(VectorBackend):
    """FAISS vector backend with support for Flat, IVF, HNSW index types."""

    def __init__(self, config: BackendConfig) -> None:
        self._config = config
        self._dimension = config.dimension
        self._index: Any = None
        self._meta: list[dict[str, Any]] = []
        self._meta_path: Optional[Path] = None
        self._index_path: Optional[Path] = None
        self._vectors_path: Optional[Path] = None
        self._vectors = np.empty((0, config.dimension), dtype=np.float32)
        self._initialized = False
        self._lock = threading.RLock()
        self._build_time = 0.0
        self._store_path: Optional[Path] = None

    @property
    def name(self) -> str:
        return "faiss"

    @property
    def supports_filter(self) -> bool:
        # FAISS itself has no filter; search() post-filters on metadata
        # over the full index, so exact-match filtering is real (#437:
        # the issue text said False, but removing working filtering
        # would be a feature removal; the flag reports the truth).
        return True

    @property
    def supports_filter_expr(self) -> bool:
        # Post-filtered over the full index, like exact-match filter.
        return True

    @property
    def supports_payload(self) -> bool:
        # Payload is stored in the metadata sidecar and returned by
        # search()/get() (see supports_filter note, #437).
        return True

    @property
    def supports_delete(self) -> bool:
        return True  # Via rebuild (soft delete not supported natively)

    @property
    def supports_update(self) -> bool:
        return True  # Via rebuild

    @property
    def supports_persist(self) -> bool:
        return True

    @property
    def supports_replica(self) -> bool:
        return False

    @property
    def is_distributed(self) -> bool:
        return False

    @property
    def max_dimension(self) -> int:
        return 0  # No hard limit

    def _require_initialized(self) -> None:
        if not self._initialized or self._index is None:
            raise RuntimeError("Backend not initialized. Call initialize() first.")

    def _metric(self) -> str:
        metric = str(self._config.faiss_metric).lower()
        if metric not in ("cosine", "l2"):
            raise ValueError(
                f"Unknown faiss_metric {self._config.faiss_metric!r}; "
                "expected 'cosine' or 'l2'"
            )
        return metric

    async def initialize(self, config: BackendConfig) -> None:
        if not FAISS_AVAILABLE:
            raise RuntimeError("FAISS not installed. Install with: pip install faiss-cpu")
        if not isinstance(config, BackendConfig):
            raise TypeError(f"config must be a BackendConfig, got {type(config).__name__}")
        with self._lock:
            if self._initialized:
                await self.close()
            self._config = config
            self._dimension = config.dimension
            self._metric()  # validate before touching disk
            self._create_index()  # validate index type/params before touching disk

            # Store path: explicit config wins over the environment.
            store_path = (
                config.extra.get("store_path")
                or os.environ.get("MEM20_STORE_PATH", "~/.mem20/store")
            )
            self._store_path = Path(store_path).expanduser().resolve()
            self._store_path.mkdir(parents=True, exist_ok=True)

            self._index_path = self._store_path / "vector_index.faiss"
            self._meta_path = self._store_path / "vector_meta.json"
            self._vectors_path = self._store_path / "vector_vectors.npy"

            await self._load_or_create_index()
            self._initialized = True
            logger.info(
                "FaissBackend initialized: dim=%d, index_type=%s, ntotal=%d",
                self._dimension,
                self._config.faiss_index_type,
                self._index.ntotal if self._index else 0,
            )

    @staticmethod
    def _validate_loaded(index: Any, meta: Any, vectors: Any, dimension: int, where: str) -> np.ndarray:
        """Cross-check a loaded index/meta/vectors triple; return vectors.

        A mismatch means a corrupt or dimension-incompatible store.
        Silently starting empty would discard persisted data, so raise.
        ``vectors=None`` is the legacy layout (index+meta only): the
        vectors are reconstructed from the index itself.
        """
        if not isinstance(meta, list) or not all(
            isinstance(m, dict) and isinstance(m.get("id"), str) and m["id"]
            for m in meta
        ):
            raise RuntimeError(f"Corrupt FAISS store at {where}: bad metadata")
        ids = [m["id"] for m in meta]
        if len(set(ids)) != len(ids):
            raise RuntimeError(f"Corrupt FAISS store at {where}: duplicate ids")
        if index.d != dimension:
            raise RuntimeError(
                f"FAISS store at {where} has dimension {index.d}, "
                f"config dimension is {dimension}"
            )
        if index.ntotal != len(meta):
            raise RuntimeError(
                f"Corrupt FAISS store at {where}: index holds {index.ntotal} "
                f"vectors but metadata holds {len(meta)}"
            )
        if vectors is None:
            if index.ntotal == 0:
                return np.empty((0, dimension), dtype=np.float32)
            try:
                vectors = index.reconstruct_n(0, index.ntotal)
            except Exception as exc:
                raise RuntimeError(
                    f"Legacy FAISS store at {where} has no vectors file and "
                    f"the index cannot reconstruct vectors: {exc}"
                ) from exc
        vectors = np.asarray(vectors, dtype=np.float32)
        if vectors.shape != (len(meta), dimension):
            raise RuntimeError(
                f"Corrupt FAISS store at {where}: vectors shape {vectors.shape}, "
                f"expected ({len(meta)}, {dimension})"
            )
        return np.array(vectors, dtype=np.float32, copy=True)

    async def _load_or_create_index(self) -> None:
        import time

        start = time.perf_counter()
        assert self._index_path and self._meta_path and self._vectors_path
        has_index = self._index_path.exists()
        has_meta = self._meta_path.exists()
        has_vectors = self._vectors_path.exists()
        if has_index and has_meta:
            index = faiss.read_index(str(self._index_path))
            with open(self._meta_path, "r") as f:
                meta = json.load(f)
            vectors = np.load(self._vectors_path) if has_vectors else None
            self._vectors = self._validate_loaded(
                index, meta, vectors, self._dimension, str(self._store_path)
            )
            self._index, self._meta = index, meta
        elif has_index or has_meta or has_vectors:
            # Partial store: starting empty would silently discard the
            # surviving files on the next save.
            raise RuntimeError(
                f"Partial FAISS store at {self._store_path}: "
                f"index={has_index} meta={has_meta} vectors={has_vectors}"
            )
        else:
            self._index = self._create_index()
            self._meta = []
            self._vectors = np.empty((0, self._dimension), dtype=np.float32)
        self._build_time = time.perf_counter() - start

    def _create_index(self) -> Any:
        """Create a new FAISS index based on config.

        Unknown index types / metrics raise ValueError instead of
        silently falling back to HNSW32 (#437).
        """
        index_type = str(self._config.faiss_index_type).strip().upper()
        metric = self._metric()
        faiss_metric = (
            faiss.METRIC_INNER_PRODUCT if metric == "cosine" else faiss.METRIC_L2
        )

        if index_type == "FLAT":
            if metric == "cosine":
                return faiss.IndexFlatIP(self._dimension)
            return faiss.IndexFlatL2(self._dimension)

        if index_type.startswith("IVF"):
            # Format: "IVF1024,Flat" or "IVF1024,PQ16" (case-insensitive;
            # the old code upper-cased the whole string then compared
            # the quantizer against "Flat", so IVF*,Flat always raised).
            parts = index_type.split(",", 1)
            try:
                nlist = int(parts[0][3:])
            except ValueError:
                raise ValueError(
                    f"Invalid IVF index type {self._config.faiss_index_type!r}; "
                    "expected e.g. 'IVF1024,Flat'"
                ) from None
            if nlist < 1:
                raise ValueError(f"IVF nlist must be >= 1, got {nlist}")
            quantizer_type = parts[1] if len(parts) > 1 else "FLAT"
            quantizer = (
                faiss.IndexFlatIP(self._dimension)
                if metric == "cosine"
                else faiss.IndexFlatL2(self._dimension)
            )
            if quantizer_type == "FLAT":
                return faiss.IndexIVFFlat(
                    quantizer, self._dimension, nlist, faiss_metric
                )
            if quantizer_type.startswith("PQ"):
                try:
                    m = int(quantizer_type[2:])
                except ValueError:
                    raise ValueError(
                        f"Invalid IVF PQ quantizer {quantizer_type!r}"
                    ) from None
                if m < 1 or self._dimension % m != 0:
                    raise ValueError(
                        f"PQ m={m} must divide dimension {self._dimension}"
                    )
                return faiss.IndexIVFPQ(
                    quantizer, self._dimension, nlist, m, 8, faiss_metric
                )
            raise ValueError(f"Unknown IVF quantizer: {quantizer_type}")

        if index_type.startswith("HNSW"):
            # Format: "HNSW32" -> M=32; bare "HNSW" -> M=32.
            suffix = index_type[4:]
            try:
                m = int(suffix) if suffix else 32
            except ValueError:
                raise ValueError(
                    f"Invalid HNSW index type {self._config.faiss_index_type!r}; "
                    "expected e.g. 'HNSW32'"
                ) from None
            if m < 2:
                raise ValueError(f"HNSW M must be >= 2, got {m}")
            index = faiss.IndexHNSWFlat(self._dimension, m, faiss_metric)
            index.hnsw.efConstruction = self._config.faiss_ef_construction
            index.hnsw.efSearch = self._config.faiss_ef_search
            return index

        raise ValueError(
            f"Unknown faiss_index_type {self._config.faiss_index_type!r}; "
            "expected 'FLAT', 'IVF<nlist>,Flat|PQ<m>', or 'HNSW<M>'"
        )

    def _normalize(self, vectors: np.ndarray) -> np.ndarray:
        """Normalize vectors for cosine similarity."""
        norms = np.linalg.norm(vectors, axis=1, keepdims=True)
        norms[norms == 0] = 1
        return vectors / norms

    def _prepare(self, vectors: np.ndarray) -> np.ndarray:
        """Vectors as stored/searched: L2-normalized only for cosine.

        Normalizing under an L2 metric (the old behaviour) silently
        changed distances, so raw vectors are kept for faiss_metric=l2.
        """
        vectors = np.asarray(vectors, dtype=np.float32)
        if self._metric() == "cosine":
            vectors = self._normalize(vectors)
        return np.ascontiguousarray(vectors, dtype=np.float32)

    async def close(self) -> None:
        """Flush to disk and release the index. Idempotent."""
        with self._lock:
            if not self._initialized:
                return
            await self._save()
            self._index = None
            self._meta = []
            self._vectors = np.empty((0, self._dimension), dtype=np.float32)
            self._initialized = False

    async def _save(self) -> None:
        if self._index is not None and self._index_path is not None:
            import time
            start = time.perf_counter()
            faiss.write_index(self._index, str(self._index_path))
            with open(self._meta_path, "w") as f:
                json.dump(self._meta, f)
            np.save(self._vectors_path, self._vectors)
            self._build_time += time.perf_counter() - start

    def _validate_records(
        self, records: list[VectorRecord]
    ) -> tuple[list[dict[str, Any]], np.ndarray]:
        """Validate a whole batch before any mutation.

        Duplicate ids within the batch collapse to the last record
        (upsert semantics, per the VectorBackend contract). Metadata /
        payload must be JSON-serializable because they persist in the
        JSON sidecar; checking here prevents a half-applied batch
        whose _save() then fails.
        """
        by_id: dict[str, VectorRecord] = {}
        for record in records:
            if not isinstance(record, VectorRecord):
                raise TypeError(
                    f"records must be VectorRecord, got {type(record).__name__}"
                )
            if record.vector.shape[0] != self._dimension:
                raise ValueError(
                    f"Vector dimension mismatch: expected {self._dimension}, "
                    f"got {record.vector.shape[0]}"
                )
            try:
                json.dumps({"metadata": record.metadata, "payload": record.payload})
            except (TypeError, ValueError) as exc:
                raise ValueError(
                    f"record {record.id!r} metadata/payload is not "
                    f"JSON-serializable: {exc}"
                ) from exc
            by_id[record.id] = record
        deduped = list(by_id.values())
        meta_entries = [
            {"id": r.id, "metadata": dict(r.metadata), "payload": dict(r.payload)}
            for r in deduped
        ]
        if deduped:
            vectors = self._prepare(np.vstack([r.vector for r in deduped]))
        else:
            vectors = np.empty((0, self._dimension), dtype=np.float32)
        return meta_entries, vectors

    async def _upsert(self, records: list[VectorRecord]) -> None:
        meta_entries, new_vectors = self._validate_records(records)
        if not meta_entries:
            return
        new_ids = {m["id"] for m in meta_entries}
        replaced = any(m["id"] in new_ids for m in self._meta)
        if replaced:
            keep = [i for i, m in enumerate(self._meta) if m["id"] not in new_ids]
            self._meta = [self._meta[i] for i in keep] + meta_entries
            kept_vectors = (
                self._vectors[keep]
                if self._vectors.shape[0]
                else np.empty((0, self._dimension), dtype=np.float32)
            )
            self._vectors = np.vstack([kept_vectors, new_vectors])
            await self._rebuild_index()
        else:
            self._train_if_needed(
                np.vstack([self._vectors, new_vectors])
                if self._vectors.shape[0]
                else new_vectors
            )
            self._index.add(new_vectors)
            self._meta.extend(meta_entries)
            self._vectors = (
                np.vstack([self._vectors, new_vectors])
                if self._vectors.shape[0]
                else new_vectors
            )
        await self._save()

    async def add(self, records: list[VectorRecord]) -> None:
        """Insert records; an existing id is replaced (upsert)."""
        with self._lock:
            self._require_initialized()
            await self._upsert(records)

    def _train_if_needed(self, vectors: np.ndarray) -> None:
        """Train an IVF index, tiling small batches to FAISS's minimum.

        FAISS clustering requires at least as many training points as
        centroids (nlist, and 256 for a PQ codebook); a first batch
        smaller than that used to crash with a raw RuntimeError, which
        made IVF indexes unusable for incremental adds. Tiling repeats
        the available vectors to reach the minimum.
        """
        index = self._index
        if not hasattr(index, "is_trained") or index.is_trained:
            return
        minimum = int(getattr(index, "nlist", 1))
        if "PQ" in str(self._config.faiss_index_type).upper():
            minimum = max(minimum, 256)
        train_data = vectors
        if train_data.shape[0] < minimum:
            repeats = -(-minimum // train_data.shape[0])
            train_data = np.tile(train_data, (repeats, 1))[:minimum]
        index.train(np.ascontiguousarray(train_data, dtype=np.float32))

    async def _rebuild_index(self) -> None:
        """Rebuild the FAISS index from stored vectors and metadata."""
        import time
        start = time.perf_counter()
        self._index = self._create_index()
        if self._vectors.shape[0]:
            self._train_if_needed(self._vectors)
            self._index.add(np.ascontiguousarray(self._vectors, dtype=np.float32))
        self._build_time += time.perf_counter() - start

    async def delete(self, ids: list[str]) -> None:
        """Delete by id via rebuild. Missing ids are ignored."""
        with self._lock:
            self._require_initialized()
            id_set = set(ids)
            keep = [i for i, m in enumerate(self._meta) if m["id"] not in id_set]
            if len(keep) == len(self._meta):
                return
            self._meta = [self._meta[i] for i in keep]
            self._vectors = (
                self._vectors[keep]
                if self._vectors.shape[0]
                else np.empty((0, self._dimension), dtype=np.float32)
            )
            await self._rebuild_index()
            await self._save()

    async def update(self, records: list[VectorRecord]) -> None:
        """Replace records by id (full-record upsert).

        Validation happens before any existing record is touched, so
        a bad batch cannot delete the records it meant to update
        (the old delete-then-add order lost them on error).
        """
        with self._lock:
            self._require_initialized()
            await self._upsert(records)

    async def search(self, query: SearchQuery) -> list[SearchResult]:
        with self._lock:
            self._require_initialized()
            if query.vector.shape[0] != self._dimension:
                raise ValueError(
                    f"Query dimension mismatch: expected {self._dimension}, "
                    f"got {query.vector.shape[0]}"
                )
            if self._index.ntotal == 0:
                return []

            qvec = self._prepare(query.vector.reshape(1, -1))

            if hasattr(self._index, "nprobe"):
                self._index.nprobe = self._config.faiss_nprobe
            if hasattr(self._index, "hnsw"):
                self._index.hnsw.efSearch = self._config.faiss_ef_search

            # With a filter, scan the whole index: oversampling k*10
            # silently missed matches ranked beyond the oversample.
            search_k = (self._index.ntotal if (query.filter or query.filter_expr)
                        else min(query.k, self._index.ntotal))
            scores, indices = self._index.search(qvec, search_k)

            results = []
            for score, idx in zip(scores[0], indices[0]):
                if idx == -1 or idx >= len(self._meta):
                    continue
                meta = self._meta[idx]
                if query.filter and any(
                    meta.get("metadata", {}).get(key) != value
                    for key, value in query.filter.items()
                ):
                    continue
                if query.filter_expr is not None and not evaluate_filter_expr(
                    query.filter_expr, meta.get("metadata", {})
                ):
                    continue
                record = VectorRecord(
                    id=meta["id"],
                    # The stored vector, not zeros (#437: include_vector
                    # used to return a fabricated zero vector).
                    vector=(
                        np.array(self._vectors[idx], dtype=np.float32, copy=True)
                        if query.include_vector
                        else np.array([], dtype=np.float32)
                    ),
                    metadata=dict(meta.get("metadata", {})),
                    payload=dict(meta.get("payload", {})) if query.include_payload else {},
                )
                if self._metric() == "cosine":
                    # Inner product of normalized vectors, [-1, 1] -> [0, 1].
                    normalized_score = (float(score) + 1.0) / 2.0
                else:
                    # L2 distance (lower is better) -> (0, 1], higher better.
                    normalized_score = 1.0 / (1.0 + max(0.0, float(score)))
                normalized_score = max(0.0, min(1.0, normalized_score))
                results.append(
                    SearchResult(record=record, score=normalized_score, rank=len(results))
                )
                if len(results) >= query.k:
                    break
            return results

    async def get(self, ids: list[str]) -> list[Optional[VectorRecord]]:
        with self._lock:
            self._require_initialized()
            index_of = {m["id"]: i for i, m in enumerate(self._meta)}
            results: list[Optional[VectorRecord]] = []
            for id_ in ids:
                idx = index_of.get(id_)
                if idx is None:
                    results.append(None)
                else:
                    meta = self._meta[idx]
                    results.append(VectorRecord(
                        id=meta["id"],
                        vector=np.array(self._vectors[idx], dtype=np.float32, copy=True),
                        metadata=dict(meta.get("metadata", {})),
                        payload=dict(meta.get("payload", {})),
                    ))
            return results

    async def compact(self) -> None:
        """Rebuild the index from stored vectors, preserving all data.

        The old implementation recreated an empty index and saved it,
        destroying every vector (#437).
        """
        with self._lock:
            self._require_initialized()
            await self._rebuild_index()
            await self._save()

    async def stats(self) -> IndexStats:
        with self._lock:
            self._require_initialized()
            index_size = 0
            for path in (self._index_path, self._meta_path, self._vectors_path):
                if path is not None and path.exists():
                    index_size += path.stat().st_size
            return IndexStats(
                num_vectors=self._index.ntotal,
                dimension=self._dimension,
                index_size_bytes=index_size,
                backend_name="faiss",
                backend_version=getattr(faiss, "__version__", "unknown"),
                index_type=self._config.faiss_index_type,
                build_time_seconds=self._build_time,
            )

    async def backup(self, path: str) -> None:
        """Write index + metadata + vectors + config to ``path``.

        The vectors file is part of the backup (#437: without it a
        restored backend could search but any delete/update/compact
        rebuilt from an empty vector store and wiped the index).
        """
        with self._lock:
            self._require_initialized()
            await self._save()  # backup reflects current state, not last save
            out = Path(path)
            out.mkdir(parents=True, exist_ok=True)
            import shutil
            shutil.copy2(self._index_path, out / "vector_index.faiss")
            shutil.copy2(self._meta_path, out / "vector_meta.json")
            shutil.copy2(self._vectors_path, out / "vector_vectors.npy")
            config_data = {
                "backend": "faiss",
                "dimension": self._dimension,
                "faiss_index_type": self._config.faiss_index_type,
                "faiss_metric": self._config.faiss_metric,
                "faiss_nprobe": self._config.faiss_nprobe,
                "faiss_ef_search": self._config.faiss_ef_search,
                "faiss_ef_construction": self._config.faiss_ef_construction,
            }
            with open(out / "config.json", "w") as f:
                json.dump(config_data, f, indent=2)

    async def restore(self, path: str) -> None:
        """Replace current contents with the backup at ``path``.

        The backup is fully validated before any live state changes,
        so a corrupt backup leaves the current index untouched.
        Legacy backups without a vectors file reconstruct vectors
        from the index.
        """
        with self._lock:
            self._require_initialized()
            src = Path(path)
            if not src.exists():
                raise FileNotFoundError(f"Backup path not found: {path}")
            index_file = src / "vector_index.faiss"
            meta_file = src / "vector_meta.json"
            if not index_file.exists() or not meta_file.exists():
                raise FileNotFoundError(
                    f"Backup at {path} is missing vector_index.faiss / vector_meta.json"
                )

            new_config = self._config
            config_file = src / "config.json"
            if config_file.exists():
                with open(config_file) as f:
                    config_data = json.load(f)
                import dataclasses

                new_config = dataclasses.replace(
                    self._config,
                    dimension=config_data.get("dimension", self._config.dimension),
                    faiss_index_type=config_data.get(
                        "faiss_index_type", self._config.faiss_index_type
                    ),
                    faiss_metric=config_data.get(
                        "faiss_metric", self._config.faiss_metric
                    ),
                    faiss_nprobe=config_data.get(
                        "faiss_nprobe", self._config.faiss_nprobe
                    ),
                    faiss_ef_search=config_data.get(
                        "faiss_ef_search", self._config.faiss_ef_search
                    ),
                    faiss_ef_construction=config_data.get(
                        "faiss_ef_construction", self._config.faiss_ef_construction
                    ),
                )

            index = faiss.read_index(str(index_file))
            with open(meta_file) as f:
                meta = json.load(f)
            vectors_file = src / "vector_vectors.npy"
            vectors = np.load(vectors_file) if vectors_file.exists() else None
            vectors = self._validate_loaded(
                index, meta, vectors, new_config.dimension, str(src)
            )

            self._config = new_config
            self._dimension = new_config.dimension
            self._index, self._meta, self._vectors = index, meta, vectors
            await self._save()


# Register with registry
def _register() -> None:
    from memory_engine.backends.registry import registry
    registry.register("faiss", lambda config: FaissBackend(config))


_register()