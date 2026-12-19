"""#461: finance-model surface derivation must reproduce the live surface.

The old derivation counted ``self.tools["..."]`` assignments per
``register_*_tools`` group and undercounted (539/145 vs live 602/146):
installer wrappers shadowed the real module, ``t = self.tools`` aliases and
``TOOLS``-list modules were invisible, server-owned job tools were missed,
and A2A was subtracted as "transport" though it is a real domain.
"""
import importlib.util
import json
import pathlib

import pytest

pytestmark = pytest.mark.unit

ROOT = pathlib.Path(__file__).resolve().parents[2]


def _load():
    spec = importlib.util.spec_from_file_location(
        "tier_price_derivation", ROOT / "docs/pricing/tier_price_derivation.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def test_derivation_reproduces_live_surface_manifest():
    mod = _load()
    tools, domains, errs = mod.derive_surface(ROOT)
    assert errs == []
    live = json.loads((ROOT / "docs/surface.json").read_text())
    # 146 since judyz/patriciaz merged into the gates domain (602 tools unchanged).
    assert (tools, domains) == (live["tools"], live["domains"]) == (602, 146)


def test_derivation_counts_alias_tools_list_and_installer_modules(tmp_path):
    pkg = tmp_path / "mcp"
    (pkg / "tools").mkdir(parents=True)
    (pkg / "server.py").write_text(
        "class Mem20MCPServer(AlphaToolsMixin):\n"
        "    def register_job_tools(self):\n"
        "        self.tools['job_a'] = mt.Tool(name='job_a')\n")
    # Alias registration style (schoolz) in a wired mixin module.
    (pkg / "tools" / "alpha_tools.py").write_text(
        "class AlphaToolsMixin:\n"
        "    def register_alpha_tools(self):\n"
        "        t = self.tools\n"
        "        t['alpha_a'] = mt.Tool(name='alpha_a')\n"
        "        t['alpha_a'] = mt.Tool(name='alpha_a')\n")
    # TOOLS dict-list style (temporal/webhook), wired via installer import.
    (pkg / "tools" / "__init__.py").write_text(
        "from tools.beta_tools import install\n")
    (pkg / "tools" / "beta_tools.py").write_text(
        "TOOLS = [{'name': 'beta_a'}, {'name': 'beta_b'}]\n"
        "def install(server):\n    return []\n")
    # Declared but unwired mixin: must not count.
    (pkg / "tools" / "gamma_tools.py").write_text(
        "class GammaToolsMixin:\n"
        "    def register_gamma_tools(self):\n"
        "        self.tools['gamma_a'] = mt.Tool(name='gamma_a')\n")
    mod = _load()
    tools, domains, errs = mod.derive_surface(tmp_path)
    assert errs == []
    # job_a (server->job) + alpha_a (deduped) + beta_a/beta_b = 4 tools,
    # domains job/alpha/beta = 3.
    assert (tools, domains) == (4, 3)
