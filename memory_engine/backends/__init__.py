"""Pluggable vector backends for mem20 memory engine.

This package provides the VectorBackend ABC and built-in backend implementations.

Available backends (register via entry-points or explicitly):
- faiss: FAISS-based indexes (Flat, IVF, HNSW)
- memory: In-memory backend for testing (flat or hnsw)
- pgvector: PostgreSQL pgvector extension (future)
- qdrant: Qdrant vector database (future)
- lancedb: LanceDB embedded columnar store (future)
- milvus: Milvus distributed vector database (future)
- weaviate: Weaviate vector database (future)

Usage:
    from memory_engine.backends import registry, BackendConfig

    config = BackendConfig(backend="faiss", dimension=768)
    backend = registry.create(config)
    await backend.initialize(config)
    await backend.add([...])
    results = await backend.search(...)
"""

import importlib
import logging

from memory_engine.backends.base import (
    BackendConfig,
    IndexStats,
    SearchQuery,
    SearchResult,
    VectorBackend,
    VectorRecord,
)
from memory_engine.backends.registry import BackendRegistry, registry

__all__ = [
    "BackendConfig",
    "VectorBackend",
    "VectorRecord",
    "SearchQuery",
    "SearchResult",
    "IndexStats",
    "BackendRegistry",
    "registry",
    "UNAVAILABLE_BACKENDS",
]

logger = logging.getLogger(__name__)

# Import built-in backends to trigger registration. memory/faiss are real,
# shipped implementations and must import. The rest are declared in
# pyproject entry-points but not yet implemented in-tree (no module), or
# may be present with optional dependencies absent; importing this package
# must not fail because of them (#541 — the unconditional imports made
# every ``memory_engine.backends.*`` import die with "cannot import
# pgvector_backend from partially initialized memory_engine.backends").
from memory_engine.backends import memory_backend  # noqa: F401
from memory_engine.backends import faiss_backend  # noqa: F401

# Backend name -> why it is not registered. Requesting one of these via
# the registry still raises an honest KeyError listing what IS available;
# this map records the underlying reason instead of swallowing it.
UNAVAILABLE_BACKENDS: dict[str, str] = {}

for _name in ("pgvector", "qdrant", "lancedb", "milvus", "weaviate"):
    _module = f"memory_engine.backends.{_name}_backend"
    try:
        importlib.import_module(_module)
    except ModuleNotFoundError as exc:
        if exc.name is not None and exc.name.startswith("memory_engine."):
            if exc.name != _module:
                # A shipped backend module importing a missing in-tree
                # module is a real bug, not an absent optional backend.
                raise
            reason = f"backend module {_module} is not implemented in-tree"
        else:
            # Optional third-party dependency (e.g. psycopg/pgvector) absent.
            reason = f"optional dependency missing: {exc}"
        UNAVAILABLE_BACKENDS[_name] = reason
        logger.warning("Vector backend %r unavailable: %s", _name, reason)
    # Any other ImportError (e.g. a genuine circular import inside a
    # shipped backend module) propagates — it must not be masked.
del _name, _module
