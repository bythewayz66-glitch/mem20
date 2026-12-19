"""VectorBackend abstract base class and core dataclasses.

This module defines the pluggable backend interface for the mem20 memory engine.
All vector backends (FAISS, pgvector, Qdrant, LanceDB, Milvus, Weaviate, Memory)
must implement the VectorBackend ABC.
"""

from __future__ import annotations

from abc import ABC, abstractmethod
from dataclasses import dataclass, field
import math
import re
from typing import Any, Optional
import numpy as np


def _validate_vector(vector: Any, *, allow_empty: bool) -> np.ndarray:
    """Return a defensive float32 copy of a 1-D finite vector.

    ``allow_empty`` exists for VectorRecord only: backends return an empty
    vector as the "omitted" sentinel when SearchQuery.include_vector is
    False. A query vector may never be empty.
    """
    try:
        arr = np.asarray(vector, dtype=np.float32)
    except (TypeError, ValueError) as exc:
        raise ValueError(f"vector must be a 1-D array of numbers: {exc}") from exc
    if arr.ndim != 1:
        raise ValueError(f"vector must be 1-D, got shape {arr.shape}")
    if arr.size == 0 and not allow_empty:
        raise ValueError("vector must not be empty")
    if not bool(np.all(np.isfinite(arr))):
        raise ValueError("vector must contain only finite values")
    return np.array(arr, dtype=np.float32, copy=True)


def _require_int(value: Any, name: str, *, minimum: int) -> int:
    if isinstance(value, bool) or not isinstance(value, (int, np.integer)):
        raise ValueError(f"{name} must be an integer, got {type(value).__name__}")
    value = int(value)
    if value < minimum:
        raise ValueError(f"{name} must be >= {minimum}, got {value}")
    return value


def _require_nonempty_str(value: Any, name: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise ValueError(f"{name} must be a non-empty string")
    return value


def _require_dict(value: Any, name: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise ValueError(f"{name} must be a dict, got {type(value).__name__}")
    return dict(value)


# ---------------------------------------------------------------------------
# filter_expr: a small safe expression language over record metadata.
#
# Grammar (keywords case-insensitive):
#   expr       := or_expr
#   or_expr    := and_expr (OR and_expr)*
#   and_expr   := not_expr (AND not_expr)*
#   not_expr   := NOT not_expr | primary
#   primary    := '(' expr ')' | comparison
#   comparison := IDENT OP literal
#   OP         := = | != | <> | < | <= | > | >=
#   literal    := 'string' | "string" | number | true | false | null
#
# A missing metadata key compares as null. Ordering comparisons against
# null or mismatched types are False (never an exception); a malformed
# expression raises ValueError. No eval(), no attribute access.
# ---------------------------------------------------------------------------

_FILTER_TOKEN = re.compile(
    r'\s*(?:(?P<op><=|>=|!=|<>|=|<|>|\(|\))'
    r"|(?P<string>'(?:[^']|'')*'|\"(?:[^\"]|\"\")*\")"
    r'|(?P<number>-?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)'
    r'|(?P<ident>[A-Za-z_][A-Za-z0-9_.]*))'
)


def _tokenize_filter_expr(expr: str) -> list[tuple[str, Any]]:
    tokens: list[tuple[str, Any]] = []
    pos = 0
    while pos < len(expr):
        if expr[pos].isspace():
            pos += 1
            continue
        m = _FILTER_TOKEN.match(expr, pos)
        if not m:
            raise ValueError(f"invalid filter_expr near {expr[pos:pos + 20]!r}")
        pos = m.end()
        if m.group("op"):
            tokens.append(("op", m.group("op")))
        elif m.group("string") is not None:
            raw = m.group("string")
            quote = raw[0]
            tokens.append(("literal", raw[1:-1].replace(quote * 2, quote)))
        elif m.group("number") is not None:
            raw = m.group("number")
            tokens.append(("literal", float(raw) if any(c in raw for c in ".eE") else int(raw)))
        else:
            word = m.group("ident")
            upper = word.upper()
            if upper in ("AND", "OR", "NOT"):
                tokens.append(("op", upper))
            elif upper == "TRUE":
                tokens.append(("literal", True))
            elif upper == "FALSE":
                tokens.append(("literal", False))
            elif upper == "NULL":
                tokens.append(("literal", None))
            else:
                tokens.append(("ident", word))
    tokens.append(("end", None))
    return tokens


def evaluate_filter_expr(expr: str, metadata: dict[str, Any]) -> bool:
    """Evaluate a filter_expr against one record's metadata dict."""
    if not isinstance(expr, str) or not expr.strip():
        raise ValueError("filter_expr must be a non-empty string")
    tokens = _tokenize_filter_expr(expr)
    pos = 0

    def peek() -> tuple[str, Any]:
        return tokens[pos]

    def take() -> tuple[str, Any]:
        nonlocal pos
        tok = tokens[pos]
        pos += 1
        return tok

    def parse_or() -> bool:
        value = parse_and()
        while peek() == ("op", "OR"):
            take()
            rhs = parse_and()
            value = value or rhs
        return value

    def parse_and() -> bool:
        value = parse_not()
        while peek() == ("op", "AND"):
            take()
            rhs = parse_not()
            value = value and rhs
        return value

    def parse_not() -> bool:
        if peek() == ("op", "NOT"):
            take()
            return not parse_not()
        return parse_primary()

    def parse_primary() -> bool:
        if peek() == ("op", "("):
            take()
            value = parse_or()
            if take() != ("op", ")"):
                raise ValueError("filter_expr: missing closing parenthesis")
            return value
        kind, name = take()
        if kind != "ident":
            raise ValueError(f"filter_expr: expected a field name, got {name!r}")
        kind, op = take()
        if kind != "op" or op in ("(", ")", "AND", "OR", "NOT"):
            raise ValueError(f"filter_expr: expected a comparison operator after {name!r}")
        kind, literal = take()
        if kind != "literal":
            raise ValueError(f"filter_expr: expected a literal after {name} {op}")
        actual = metadata.get(name)
        if op in ("=", "!=" , "<>"):
            equal = actual == literal
            return equal if op == "=" else not equal
        if actual is None or literal is None:
            return False
        try:
            if op == "<":
                return actual < literal
            if op == "<=":
                return actual <= literal
            if op == ">":
                return actual > literal
            return actual >= literal
        except TypeError:
            return False

    result = parse_or()
    if peek()[0] != "end":
        raise ValueError(f"filter_expr: trailing tokens after expression: {peek()[1]!r}")
    return result


@dataclass(frozen=True, slots=True)
class VectorRecord:
    """A single vector with metadata and optional payload.

    Attributes:
        id: Unique identifier (user-provided or UUID).
        vector: Dense embedding vector, shape (dim,), dtype float32.
        metadata: Filterable key-value fields (tenant, tags, timestamps, etc.).
        payload: Opaque data returned on recall (text, blobs, JSON).
    """
    id: str
    vector: np.ndarray
    metadata: dict[str, Any] = field(default_factory=dict)
    payload: dict[str, Any] = field(default_factory=dict)

    def __post_init__(self) -> None:
        _require_nonempty_str(self.id, "id")
        # Empty vector = omitted-vector sentinel (include_vector=False);
        # backends reject it on add() via their dimension check.
        object.__setattr__(self, "vector", _validate_vector(self.vector, allow_empty=True))
        object.__setattr__(self, "metadata", _require_dict(self.metadata, "metadata"))
        object.__setattr__(self, "payload", _require_dict(self.payload, "payload"))


@dataclass(frozen=True, slots=True)
class SearchQuery:
    """Parameters for a vector search request.

    Attributes:
        vector: Query vector, shape (dim,), dtype float32.
        k: Number of nearest neighbors to return.
        filter: Exact-match filter on metadata fields (e.g., {"tenant": "acme"}).
        filter_expr: Backend-specific filter expression (SQL WHERE, Lucene, etc.).
        include_payload: Whether to include payload in results.
        include_vector: Whether to include vector in results.
    """
    vector: np.ndarray
    k: int = 10
    filter: Optional[dict[str, Any]] = None
    filter_expr: Optional[str] = None
    include_payload: bool = True
    include_vector: bool = False

    def __post_init__(self) -> None:
        object.__setattr__(self, "vector", _validate_vector(self.vector, allow_empty=False))
        object.__setattr__(self, "k", _require_int(self.k, "k", minimum=1))
        if self.filter is not None:
            object.__setattr__(self, "filter", _require_dict(self.filter, "filter"))
        if self.filter_expr is not None and not isinstance(self.filter_expr, str):
            raise ValueError("filter_expr must be a string or None")
        for flag in ("include_payload", "include_vector"):
            if not isinstance(getattr(self, flag), bool):
                raise ValueError(f"{flag} must be a bool")


@dataclass(frozen=True, slots=True)
class SearchResult:
    """A single search result.

    Attributes:
        record: The matched VectorRecord (payload/vector per query flags).
        score: Backend-defined similarity, higher is better (FAISS
            normalizes to [0, 1]; Memory returns raw cosine in [-1, 1]).
        rank: Zero-based rank in result set.
    """
    record: VectorRecord
    score: float
    rank: int

    def __post_init__(self) -> None:
        if not isinstance(self.record, VectorRecord):
            raise ValueError("record must be a VectorRecord")
        if isinstance(self.score, bool) or not isinstance(
            self.score, (int, float, np.integer, np.floating)
        ):
            raise ValueError("score must be a number")
        score = float(self.score)
        if not math.isfinite(score):
            raise ValueError("score must be finite")
        object.__setattr__(self, "score", score)
        object.__setattr__(self, "rank", _require_int(self.rank, "rank", minimum=0))


@dataclass(frozen=True, slots=True)
class IndexStats:
    """Current index statistics.

    Attributes:
        num_vectors: Total vectors in index.
        dimension: Vector dimension.
        index_size_bytes: On-disk/in-memory index size.
        backend_name: Backend identifier (e.g., "faiss", "qdrant").
        backend_version: Backend library version.
        index_type: Index algorithm (e.g., "HNSW32", "IVF_PQ", "DiskANN").
        build_time_seconds: Time to build current index.
    """
    num_vectors: int
    dimension: int
    index_size_bytes: int
    backend_name: str
    backend_version: str
    index_type: str
    build_time_seconds: float

    def __post_init__(self) -> None:
        object.__setattr__(
            self, "num_vectors", _require_int(self.num_vectors, "num_vectors", minimum=0)
        )
        object.__setattr__(
            self, "dimension", _require_int(self.dimension, "dimension", minimum=1)
        )
        object.__setattr__(
            self,
            "index_size_bytes",
            _require_int(self.index_size_bytes, "index_size_bytes", minimum=0),
        )
        for name in ("backend_name", "backend_version", "index_type"):
            _require_nonempty_str(getattr(self, name), name)
        if isinstance(self.build_time_seconds, bool) or not isinstance(
            self.build_time_seconds, (int, float, np.integer, np.floating)
        ):
            raise ValueError("build_time_seconds must be a number")
        build_time = float(self.build_time_seconds)
        if not math.isfinite(build_time) or build_time < 0:
            raise ValueError("build_time_seconds must be finite and >= 0")
        object.__setattr__(self, "build_time_seconds", build_time)


@dataclass(frozen=True, slots=True)
class BackendConfig:
    """Configuration for a vector backend.

    All backends share common fields; backend-specific fields are prefixed.
    Unknown fields are stored in `extra` for forward compatibility.
    """
    backend: str
    dimension: int

    # FAISS-specific
    faiss_index_type: str = "HNSW32"
    faiss_metric: str = "cosine"
    faiss_nprobe: int = 16
    # 256, not 64: measured recall@10 on 5k isotropic 768-dim vectors
    # (HNSW32, efConstruction=128) was 0.79 at efSearch=64 — below the
    # conformance floor of 0.95 — vs 0.994 at 256 (#439). The cost is
    # search time, still single-digit ms at that scale.
    faiss_ef_search: int = 256
    faiss_ef_construction: int = 128

    # pgvector-specific
    pgvector_dsn: Optional[str] = None
    pgvector_table: str = "vectors"
    pgvector_hnsw_m: int = 16
    pgvector_hnsw_ef_construction: int = 64

    # Qdrant-specific
    qdrant_url: Optional[str] = None
    qdrant_api_key: Optional[str] = None
    qdrant_collection: str = "mem20"
    qdrant_hnsw_m: int = 16
    qdrant_hnsw_ef_construct: int = 100

    # LanceDB-specific
    lancedb_uri: str = "~/.mem20/lancedb"
    lancedb_table: str = "vectors"
    lancedb_index_type: str = "IVF_PQ"

    # Milvus-specific
    milvus_uri: Optional[str] = None
    milvus_token: Optional[str] = None
    milvus_collection: str = "mem20"
    milvus_index_type: str = "HNSW"
    milvus_metric_type: str = "COSINE"

    # Weaviate-specific
    weaviate_url: Optional[str] = None
    weaviate_api_key: Optional[str] = None
    weaviate_class: str = "Mem20Vector"
    weaviate_vectorizer: str = "none"

    # Memory (in-memory, for testing)
    memory_backend: str = "flat"

    # Common
    batch_size: int = 1024
    num_threads: int = 0
    cache_size_gb: float = 0.0

    # Extensibility
    extra: dict[str, Any] = None

    def __post_init__(self) -> None:
        _require_nonempty_str(self.backend, "backend")
        object.__setattr__(
            self, "dimension", _require_int(self.dimension, "dimension", minimum=1)
        )
        # extra=None was the historical default; normalize to a fresh dict.
        object.__setattr__(
            self, "extra", {} if self.extra is None else _require_dict(self.extra, "extra")
        )


class VectorBackend(ABC):
    """Abstract base class for all vector backends.

    Implementations must be thread-safe for concurrent read/write.
    All async methods should use asyncio-compatible I/O.
    """

    # ─── Capability flags (static, no I/O) ───

    @property
    @abstractmethod
    def name(self) -> str:
        """Backend identifier (e.g., 'faiss', 'qdrant', 'memory')."""

    @property
    @abstractmethod
    def supports_filter(self) -> bool:
        """Supports exact-match metadata filtering via `SearchQuery.filter`."""

    @property
    @abstractmethod
    def supports_filter_expr(self) -> bool:
        """Supports backend-specific filter expressions via `SearchQuery.filter_expr`."""

    @property
    @abstractmethod
    def supports_payload(self) -> bool:
        """Supports storing/retrieving opaque payload data."""

    @property
    @abstractmethod
    def supports_delete(self) -> bool:
        """Supports deleting vectors by ID (soft or hard)."""

    @property
    @abstractmethod
    def supports_update(self) -> bool:
        """Supports updating existing vectors (full record replacement)."""

    @property
    @abstractmethod
    def supports_persist(self) -> bool:
        """Supports persisting index to disk and restoring."""

    @property
    @abstractmethod
    def supports_replica(self) -> bool:
        """Supports read replicas / follower nodes."""

    @property
    @abstractmethod
    def is_distributed(self) -> bool:
        """True if backend can run as a distributed cluster."""

    @property
    @abstractmethod
    def max_dimension(self) -> int:
        """Maximum supported vector dimension (0 = unlimited)."""

    # ─── Lifecycle ───

    @abstractmethod
    async def initialize(self, config: BackendConfig) -> None:
        """Create index, connect to service, validate schema.

        Args:
            config: Backend-specific configuration.

        Raises:
            ValueError: If config is invalid for this backend.
            ConnectionError: If unable to connect to backend service.
        """

    @abstractmethod
    async def close(self) -> None:
        """Flush buffers, release connections, cleanup temp files.

        Must be idempotent (safe to call multiple times).
        """

    # ─── Write path ───

    @abstractmethod
    async def add(self, records: list[VectorRecord]) -> None:
        """Batch insert vectors. Must be idempotent on ID conflict (upsert semantics).

        Args:
            records: List of VectorRecord to add. All vectors must match configured dimension.

        Raises:
            ValueError: If dimension mismatch or invalid records.
        """

    @abstractmethod
    async def delete(self, ids: list[str]) -> None:
        """Delete vectors by ID.

        Args:
            ids: List of vector IDs to delete. Missing IDs are ignored.

        Note:
            Default implementation may be soft delete (mark tombstone).
            Hard delete requires `compact()`.
        """

    @abstractmethod
    async def update(self, records: list[VectorRecord]) -> None:
        """Update existing vectors (full record replacement).

        Args:
            records: List of VectorRecord with existing IDs.

        Default:
            Implemented as `delete(ids)` + `add(records)` if not natively supported.
        """

    # ─── Read path ───

    @abstractmethod
    async def search(self, query: SearchQuery) -> list[SearchResult]:
        """Approximate nearest neighbor search with optional filtering.

        Args:
            query: Search parameters including vector, k, filters.

        Returns:
            List of SearchResult sorted by score descending (best first).
            Length <= query.k.

        Raises:
            ValueError: If query vector dimension mismatch.
        """

    @abstractmethod
    async def get(self, ids: list[str]) -> list[Optional[VectorRecord]]:
        """Exact lookup by ID.

        Args:
            ids: List of vector IDs to retrieve.

        Returns:
            List of VectorRecord or None for each ID (same order as input).
        """

    # ─── Maintenance ───

    @abstractmethod
    async def compact(self) -> None:
        """Merge segments, reclaim deleted space, rebuild index.

        Should be called periodically after many deletes/updates.
        """

    @abstractmethod
    async def stats(self) -> IndexStats:
        """Return current index statistics."""

    @abstractmethod
    async def backup(self, path: str) -> None:
        """Export index + metadata to portable format at `path`.

        Format: directory with Parquet vectors + JSON metadata.
        """

    @abstractmethod
    async def restore(self, path: str) -> None:
        """Import index from backup at `path`. Replaces current index."""