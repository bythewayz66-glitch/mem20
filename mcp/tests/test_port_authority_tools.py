"""Tests for the Port Authority MCP tools (James evidence collector).

Follows the repo's mixin-test pattern (see
test_counterfactualmemorysimulatorz_tools.py): the tools module is loaded
by explicit file path, registered onto a minimal server, and its handlers
are run for real. The collect handler runs the LIVE scan on this host, so
on a dev host the honest outcome is BLOCKED with a well-formed evidence
dir — the test asserts the shape, not a pass. The audit/verify handlers
run against a replay-collected evidence dir built from the verbatim live
jnet1 census fixture, which must PASS.
"""
from __future__ import annotations

import asyncio
import importlib
import importlib.util
import json
import sys
from pathlib import Path
import pathlib

import pytest

pytest.importorskip("mcp.server", reason="mcp SDK not installed")

REPO_ROOT = Path(__file__).resolve().parents[2]
MCP_ROOT = Path(__file__).resolve().parents[1]
MODULE_PATH = MCP_ROOT / "tools" / "port_authority_tools.py"
import os
FIXTURES = (pathlib.Path(os.environ.get("MEM20MUSE_ROOT", "/opt/mem20muse"))
            / "tests" / "fabricz" / "fixtures")

EXPECTED_TOOLS = {
    "port_authority_collect",
    "port_authority_audit",
    "port_authority_verify",
    "port_authority_registry",
}


def _load_by_path(name: str, path: Path):
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:  # pragma: no cover
        raise ImportError(f"cannot load {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


@pytest.fixture()
def tools():
    absorbed = _load_by_path("mem20_absorbed", REPO_ROOT / "mem20_absorbed.py")
    absorbed.ensure_import_paths()
    module = _load_by_path("port_authority_tools", MODULE_PATH)
    registered = {}

    class Server(module.PortAuthorityToolsMixin):
        def __init__(self):
            self.tools = registered

    server = Server()
    server.register_port_authority_tools()
    yield module, server, registered
    sys.modules.pop("port_authority_tools", None)


def _run(coro):
    return asyncio.run(coro)


def _out(server, handler, args):
    return json.loads(_run(getattr(server, handler)(args)))


def _replay_evidence(tmp_path):
    """A PASSED evidence dir, replay-collected from the live jnet1 census."""
    import os, sys
    sys.path.insert(0, os.environ.get("MEM20MUSE_ROOT", "/opt/mem20muse"))
    from mem20muse.fabricz import port_authority

    tcp = (FIXTURES / "jnet1-ss-tcp.txt").read_text(encoding="utf-8")
    udp = (FIXTURES / "jnet1-ss-udp.txt").read_text(encoding="utf-8")
    units = port_authority.parse_systemctl_sections(
        (FIXTURES / "jnet1-systemctl-required.txt").read_text(encoding="utf-8")
    )
    result = port_authority.collect(
        evidence_root=tmp_path / "evidence",
        db_path=tmp_path / "evidence.sqlite3",
        tcp_text=tcp,
        udp_text=udp,
        systemctl_text_by_unit=units,
    )
    assert result["status"] == "PASSED"
    return Path(result["evidence"])


class TestRegistration:
    def test_all_four_tools_registered(self, tools):
        _, _, registered = tools
        assert set(registered) == EXPECTED_TOOLS

    def test_tool_schemas(self, tools):
        _, _, registered = tools
        assert set(registered["port_authority_collect"].input_schema["properties"]) == {
            "evidence_root",
            "db",
            "host_scope",
        }
        assert registered["port_authority_audit"].input_schema["required"] == ["evidence_dir"]
        assert registered["port_authority_verify"].input_schema["required"] == ["evidence_dir"]
        assert registered["port_authority_registry"].input_schema["required"] == []


class TestHandlers:
    def test_registry_handler_returns_canonical_map(self, tools):
        _, server, _ = tools
        out = _out(server, "_port_authority_registry", {})
        assert out["schema"] == "mem20.port-authority.registry.v1"
        assert out["canonical"]["tcp/8082"] == "mcp-server"
        assert out["canonical"]["tcp/11434"] == "llama-server"
        assert len(out["required"]) == 10
        import os, sys
        sys.path.insert(0, os.environ.get("MEM20MUSE_ROOT", "/opt/mem20muse"))
        from mem20muse.fabricz import port_registry

        assert out["allocation_policy_sha256"] == port_registry.allocation_policy_sha256()

    def test_collect_handler_reports_real_state(self, tools, tmp_path):
        _, server, _ = tools
        out = _out(
            server,
            "_port_authority_collect",
            {
                "evidence_root": str(tmp_path / "evidence"),
                "db": str(tmp_path / "evidence.sqlite3"),
            },
        )
        assert out["status"] in ("PASSED", "BLOCKED")
        assert out["exit_code"] in (0, 2)
        evidence = Path(out["evidence"])
        assert (evidence / "all-listening-sockets.txt").is_file()
        assert out["scan_sha256"] == __import__(
            "hashlib"
        ).sha256((evidence / "all-listening-sockets.txt").read_bytes()).hexdigest()

    def test_audit_and_verify_handlers_on_replay_evidence(self, tools, tmp_path):
        _, server, _ = tools
        evidence = _replay_evidence(tmp_path)
        audit = _out(server, "_port_authority_audit", {"evidence_dir": str(evidence)})
        assert audit["status"] == "PASSED"
        assert audit["listener_count"] == 55
        verify = _out(server, "_port_authority_verify", {"evidence_dir": str(evidence)})
        assert verify["ok"] is True


class TestServerWiring:
    def test_full_server_registers_port_authority_tools(self):
        server_mod = _load_by_path("mem20_mcp_server", MCP_ROOT / "server.py")
        cls = server_mod._build_mem20_server_class()
        inst = cls()
        assert EXPECTED_TOOLS <= set(inst.tools)
