"""Pytest options for the vector-backend conformance suite (#541, #439).

Without this ``pytest_addoption`` hook pytest rejects ``--backend``
outright ("unrecognized arguments: --backend=..."), which broke the
conformance CI gate for every backend (#541).

``pytest_generate_tests`` turns the comma-separated ``--backend`` list
into real parametrization of the ``backend_name`` fixture, so
``--backend=faiss,memory`` runs every conformance test once per backend
(#439: the old ``backend_name`` fixture silently returned only the
first entry, so later backends in the list were never tested).
"""

import pytest


@pytest.fixture(autouse=True)
def _isolated_store_path(tmp_path, monkeypatch: pytest.MonkeyPatch) -> None:
    """Give every conformance test a fresh on-disk store.

    Persistent backends (faiss) load any existing index under
    ``MEM20_STORE_PATH`` on ``initialize()``. Sharing one store across
    the suite makes tests accumulate each other's vectors, so exact
    assertions (``test_stats`` == 100, ``test_empty_search`` == [],
    ``test_concurrent_writes`` == 10000) cannot pass (#541).
    """
    monkeypatch.setenv("MEM20_STORE_PATH", str(tmp_path / "store"))


def pytest_addoption(parser: pytest.Parser) -> None:
    parser.addoption(
        "--backend",
        action="store",
        default="memory",
        help=(
            "Comma-separated vector backend name(s) to run conformance "
            "tests against (e.g. --backend=faiss or --backend=memory). "
            "Defaults to 'memory'. Every named backend is run; naming a "
            "backend that is not registered fails the suite instead of "
            "skipping it."
        ),
    )


def _requested_backends(config: pytest.Config) -> list[str]:
    """Parse ``--backend`` into a de-duplicated, order-preserving list."""
    raw = config.getoption("--backend") or ""
    names: list[str] = []
    for part in raw.split(","):
        name = part.strip()
        if name and name not in names:
            names.append(name)
    if not names:
        raise pytest.UsageError(
            "--backend must name at least one backend (e.g. --backend=memory)"
        )
    return names


def pytest_generate_tests(metafunc: pytest.Metafunc) -> None:
    if "backend_name" in metafunc.fixturenames:
        names = _requested_backends(metafunc.config)
        metafunc.parametrize("backend_name", names, ids=names)
