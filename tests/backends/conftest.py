"""Pytest options for the vector-backend conformance suite (#541).

``conformance.py`` reads ``--backend`` via ``request.config.getoption``;
without this ``pytest_addoption`` hook pytest rejects the flag outright
("unrecognized arguments: --backend=..."), which broke the conformance
CI gate for every backend.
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
            "Defaults to 'memory'."
        ),
    )
