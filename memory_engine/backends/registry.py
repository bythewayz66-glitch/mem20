"""BackendRegistry for pluggable vector backends.

Provides entry-point discovery via `importlib.metadata` group
`mem20.vector_backends` and explicit registration for built-in backends
(FAISS, Memory register themselves on import of their modules).

Discovery is lazy — it runs on the first lookup, not during singleton
construction. Eager discovery ran inside this module's own import, so an
entry-point load that imported a backend module hit the partially
initialized registry module, failed, and was silently dropped; and when
discovery did succeed, the backend module's explicit registration then
crashed with "already registered". With lazy discovery, explicit
registration wins: an entry point whose name is already registered is
skipped, and a backend module that registers itself while being loaded
via its entry point is kept as-is.
"""

from __future__ import annotations

import logging
import threading
from importlib.metadata import entry_points
from typing import Callable, Optional

from memory_engine.backends.base import BackendConfig, VectorBackend

logger = logging.getLogger(__name__)

ENTRY_POINT_GROUP = "mem20.vector_backends"

BackendFactory = Callable[[BackendConfig], VectorBackend]


def _validate_name(name: object) -> str:
    if not isinstance(name, str) or not name.strip():
        raise ValueError(f"backend name must be a non-empty string, got {name!r}")
    return name.strip()


class BackendRegistry:
    """Thread-safe singleton registry for vector backend factories.

    Backends can be registered explicitly or discovered via entry-points
    in the `mem20.vector_backends` group.

    Example entry-point in pyproject.toml:
        [project.entry-points."mem20.vector_backends"]
        faiss = "memory_engine.backends.faiss_backend:FaissBackend"
        pgvector = "memory_engine.backends.pgvector_backend:PgVectorBackend"
    """

    _instance: Optional[BackendRegistry] = None
    _instance_lock = threading.Lock()

    def __new__(cls) -> BackendRegistry:
        if cls._instance is None:
            with cls._instance_lock:
                if cls._instance is None:
                    instance = super().__new__(cls)
                    instance._lock = threading.RLock()
                    instance._factories: dict[str, BackendFactory] = {}
                    instance._discovery_errors: dict[str, str] = {}
                    instance._discovered = False
                    cls._instance = instance
        return cls._instance

    # ── Entry-point discovery ──────────────────────────────────────────

    def _ensure_discovered(self) -> None:
        """Load entry-point backends once, on first lookup.

        Caller must hold ``self._lock`` (an RLock: loading a backend
        module registers it explicitly, re-entering ``register``).
        """
        if self._discovered:
            return
        # Mark first: a backend module loaded below may look the registry
        # up while registering itself, and must not recurse into discovery.
        self._discovered = True
        for ep in entry_points(group=ENTRY_POINT_GROUP):
            name = ep.name.strip()
            if name in self._factories:
                # Explicit registration (built-ins) wins over entry points.
                continue
            try:
                factory = ep.load()
            except Exception as exc:  # optional backend deps may be absent
                reason = f"{type(exc).__name__}: {exc}"
                self._discovery_errors[name] = reason
                logger.warning(
                    "Vector backend %r entry-point failed to load: %s", name, reason
                )
                continue
            if name in self._factories:
                # The module registered itself while loading; keep that.
                continue
            if not callable(factory):
                reason = f"entry-point {ep.value!r} is not callable"
                self._discovery_errors[name] = reason
                logger.warning("Vector backend %r unavailable: %s", name, reason)
                continue
            self._factories[name] = factory

    @property
    def discovery_errors(self) -> dict[str, str]:
        """Entry-point backends that failed to load: name -> reason."""
        with self._lock:
            self._ensure_discovered()
            return dict(self._discovery_errors)

    # ── Registration ───────────────────────────────────────────────────

    def register(self, name: str, factory: BackendFactory) -> None:
        """Register a backend factory.

        Args:
            name: Backend identifier (e.g., "faiss", "qdrant").
            factory: Callable that takes a BackendConfig and returns a
                VectorBackend instance.

        Raises:
            ValueError: If the name is empty, the factory is not
                callable, or the name is already registered.
        """
        name = _validate_name(name)
        if not callable(factory):
            raise ValueError(f"factory for backend '{name}' must be callable")
        with self._lock:
            if name in self._factories:
                raise ValueError(f"Backend '{name}' already registered")
            self._factories[name] = factory
            self._discovery_errors.pop(name, None)

    def unregister(self, name: str) -> None:
        """Remove a registered backend. Raises KeyError if unknown."""
        name = _validate_name(name)
        with self._lock:
            try:
                del self._factories[name]
            except KeyError:
                raise KeyError(f"Unknown backend '{name}'") from None

    # ── Lookup ─────────────────────────────────────────────────────────

    def get(self, name: str) -> BackendFactory:
        """Get a backend factory by name.

        Raises:
            KeyError: If the backend is not registered. The message lists
                the available backends and, when known, why the requested
                one is unavailable.
        """
        name = _validate_name(name)
        with self._lock:
            self._ensure_discovered()
            factory = self._factories.get(name)
            if factory is not None:
                return factory
            available = ", ".join(sorted(self._factories)) or "(none)"
            message = f"Unknown backend '{name}'. Available: {available}"
            reason = self._discovery_errors.get(name) or self._unavailable_reason(name)
            if reason:
                message += f". '{name}' is unavailable: {reason}"
            raise KeyError(message)

    @staticmethod
    def _unavailable_reason(name: str) -> Optional[str]:
        """Reason recorded by the package for a not-implemented backend."""
        try:
            from memory_engine.backends import UNAVAILABLE_BACKENDS
        except Exception:
            return None
        return UNAVAILABLE_BACKENDS.get(name)

    def create(self, config: BackendConfig) -> VectorBackend:
        """Create a backend instance from config (not yet initialized).

        Raises:
            KeyError: If the backend is not registered.
            TypeError: If the factory does not return a VectorBackend.
        """
        if not isinstance(config, BackendConfig):
            raise TypeError(
                f"config must be a BackendConfig, got {type(config).__name__}"
            )
        backend = self.get(config.backend)(config)
        if not isinstance(backend, VectorBackend):
            raise TypeError(
                f"factory for backend '{config.backend}' returned "
                f"{type(backend).__name__}, not a VectorBackend"
            )
        return backend

    def list(self) -> list[str]:
        """List all registered backend names, sorted."""
        with self._lock:
            self._ensure_discovered()
            return sorted(self._factories)

    @property
    def default(self) -> str:
        """Default backend name: 'faiss' if available, else 'memory',
        else the first registered backend."""
        with self._lock:
            self._ensure_discovered()
            if "faiss" in self._factories:
                return "faiss"
            if "memory" in self._factories:
                return "memory"
            if self._factories:
                return sorted(self._factories)[0]
            raise RuntimeError("No backends registered")

    def __contains__(self, name: object) -> bool:
        if not isinstance(name, str):
            return False
        with self._lock:
            self._ensure_discovered()
            return name.strip() in self._factories


# Global singleton instance
registry = BackendRegistry()

# Convenience functions
register = registry.register
get = registry.get
create = registry.create
list_backends = registry.list
