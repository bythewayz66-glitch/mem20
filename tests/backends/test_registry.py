"""Unit tests for BackendRegistry (#436).

The registry already existed in-tree; these tests pin the issue contract
(register/get/list/default, entry-point discovery in group
``mem20.vector_backends``, explicit FAISS/Memory registration, thread-safe
singleton, clear unknown-backend errors) plus the defects found in it:
discovery ran eagerly during module import (entry-point loads hit the
partially initialized registry and were silently dropped, and a
successful discovery then made the backend module's explicit registration
crash with "already registered"), register() accepted empty names and
non-callable factories, no operation was locked, and get("pgvector")
did not say why pgvector is unavailable.
"""

from __future__ import annotations

import threading

import pytest

import sys

from memory_engine.backends import registry as global_registry
from memory_engine.backends.base import BackendConfig, VectorBackend
from memory_engine.backends.memory_backend import MemoryBackend
from memory_engine.backends.registry import BackendRegistry, registry

# The package __init__ exports the singleton as ``registry``, shadowing the
# submodule attribute; go through sys.modules for the module itself.
registry_module = sys.modules["memory_engine.backends.registry"]


@pytest.fixture()
def isolated_registry(monkeypatch):
    """Snapshot/restore the singleton's state around a test.

    Discovery is marked done with no entry points unless the test
    installs fakes via ``install_entry_points``.
    """
    with registry._lock:
        saved_factories = dict(registry._factories)
        saved_errors = dict(registry._discovery_errors)
        saved_discovered = registry._discovered
    registry._discovered = True
    registry._discovery_errors = {}

    def install_entry_points(fakes) -> None:
        monkeypatch.setattr(
            registry_module, "entry_points", lambda group: list(fakes)
        )
        registry._discovered = False

    yield install_entry_points

    with registry._lock:
        registry._factories = saved_factories
        registry._discovery_errors = saved_errors
        registry._discovered = saved_discovered


class FakeEntryPoint:
    def __init__(self, name, load):
        self.name = name
        self.value = f"fake:{name}"
        self._load = load

    def load(self):
        return self._load()


def memory_factory(config: BackendConfig) -> VectorBackend:
    return MemoryBackend(config)


# ── Singleton + built-ins ─────────────────────────────────────────────────


def test_singleton_identity() -> None:
    assert BackendRegistry() is registry
    assert BackendRegistry() is BackendRegistry()
    assert global_registry is registry


def test_builtin_backends_registered_explicitly() -> None:
    assert "faiss" in registry
    assert "memory" in registry
    assert registry.list() == sorted(registry.list())
    assert registry.default == "faiss"


def test_create_memory_backend() -> None:
    backend = registry.create(BackendConfig(backend="memory", dimension=8))
    assert isinstance(backend, MemoryBackend)
    assert backend.name == "memory"


# ── register / get / unregister validation ────────────────────────────────


def test_register_get_unregister_round_trip(isolated_registry) -> None:
    registry.register("test436", memory_factory)
    assert registry.get("test436") is memory_factory
    assert "test436" in registry
    registry.unregister("test436")
    assert "test436" not in registry
    with pytest.raises(KeyError, match="Unknown backend 'test436'"):
        registry.unregister("test436")


def test_register_duplicate_raises(isolated_registry) -> None:
    with pytest.raises(ValueError, match="already registered"):
        registry.register("memory", memory_factory)


@pytest.mark.parametrize("name", ["", "   ", None, 42])
def test_register_rejects_bad_name(isolated_registry, name) -> None:
    with pytest.raises(ValueError, match="non-empty string"):
        registry.register(name, memory_factory)


def test_register_rejects_non_callable_factory(isolated_registry) -> None:
    with pytest.raises(ValueError, match="must be callable"):
        registry.register("test436", 42)  # type: ignore[arg-type]
    assert "test436" not in registry


def test_unknown_backend_error_lists_available(isolated_registry) -> None:
    with pytest.raises(KeyError) as excinfo:
        registry.get("nope436")
    message = str(excinfo.value)
    assert "Unknown backend 'nope436'" in message
    assert "faiss" in message
    assert "memory" in message


def test_unavailable_backend_error_says_why(isolated_registry) -> None:
    # pgvector is declared in pyproject entry-points but has no module
    # in-tree (#541 records it in UNAVAILABLE_BACKENDS).
    with pytest.raises(KeyError) as excinfo:
        registry.get("pgvector")
    assert "not implemented in-tree" in str(excinfo.value)


def test_create_rejects_bad_config_and_bad_factory(isolated_registry) -> None:
    with pytest.raises(TypeError, match="BackendConfig"):
        registry.create("memory")  # type: ignore[arg-type]
    registry.register("bad436", lambda config: object())  # type: ignore[arg-type,return-value]
    with pytest.raises(TypeError, match="not a VectorBackend"):
        registry.create(BackendConfig(backend="bad436", dimension=8))


def test_default_falls_back_without_faiss(isolated_registry) -> None:
    registry.unregister("faiss")
    assert registry.default == "memory"
    registry.unregister("memory")
    registry.register("only436", memory_factory)
    assert registry.default == "only436"


# ── Entry-point discovery ─────────────────────────────────────────────────


def test_discovery_registers_entry_point(isolated_registry) -> None:
    isolated_registry([FakeEntryPoint("ep436", lambda: memory_factory)])
    assert registry.get("ep436") is memory_factory
    assert "ep436" in registry.list()


def test_discovery_explicit_registration_wins(isolated_registry) -> None:
    # Installed-package flow: built-ins register explicitly on import;
    # discovery must skip their entry points instead of crashing on the
    # duplicate (the old eager-discovery behavior).
    def exploding_load():
        raise AssertionError("entry point must not be loaded")

    isolated_registry([FakeEntryPoint("memory", exploding_load)])
    assert registry.get("memory") is not None
    assert registry.discovery_errors == {}


def test_discovery_keeps_self_registering_module(isolated_registry) -> None:
    def load_and_self_register():
        registry.register("self436", memory_factory)
        return lambda config: None

    isolated_registry([FakeEntryPoint("self436", load_and_self_register)])
    assert registry.get("self436") is memory_factory


def test_discovery_failure_recorded_and_reported(isolated_registry) -> None:
    def broken_load():
        raise ImportError("No module named 'nope436'")

    isolated_registry([FakeEntryPoint("broken436", broken_load)])
    assert "broken436" not in registry
    assert "No module named 'nope436'" in registry.discovery_errors["broken436"]
    with pytest.raises(KeyError) as excinfo:
        registry.get("broken436")
    assert "unavailable" in str(excinfo.value)
    assert "nope436" in str(excinfo.value)


def test_discovery_non_callable_recorded(isolated_registry) -> None:
    isolated_registry([FakeEntryPoint("nc436", lambda: 42)])
    assert "nc436" not in registry
    assert "not callable" in registry.discovery_errors["nc436"]


def test_discovery_runs_once(isolated_registry) -> None:
    calls = []
    isolated_registry(
        [FakeEntryPoint("once436", lambda: calls.append(1) or memory_factory)]
    )
    registry.list()
    registry.list()
    assert calls == [1]


# ── Thread safety ─────────────────────────────────────────────────────────


def test_concurrent_register_and_lookup(isolated_registry) -> None:
    errors: list[BaseException] = []

    def worker(n: int) -> None:
        try:
            for i in range(50):
                name = f"t436-{n}-{i}"
                registry.register(name, memory_factory)
                assert registry.get(name) is memory_factory
                assert name in registry
                registry.list()
        except BaseException as exc:  # noqa: BLE001 - collected for assert
            errors.append(exc)

    threads = [threading.Thread(target=worker, args=(n,)) for n in range(8)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    assert errors == []
    assert len([n for n in registry.list() if n.startswith("t436-")]) == 400


def test_concurrent_duplicate_register_exactly_one_wins(isolated_registry) -> None:
    outcomes: list[str] = []

    def worker() -> None:
        try:
            registry.register("race436", memory_factory)
            outcomes.append("ok")
        except ValueError:
            outcomes.append("duplicate")

    threads = [threading.Thread(target=worker) for _ in range(16)]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    assert outcomes.count("ok") == 1
    assert outcomes.count("duplicate") == 15
