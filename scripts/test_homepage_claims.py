"""Homepage claims gate (#465): counts, version, and pricing vs live truth."""
import json
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[1]
LADDER = ["Team $6,000", "Business $18,000", "Scale $36,000", "Enterprise $80,000"]


def test_homepage_counts_and_version_match_surface():
    surface = json.loads((ROOT / "docs/surface.json").read_text())
    tools = surface["cross_check"]["ast_tools"]
    domains = surface["cross_check"]["ast_domains"]
    version = (ROOT / "VERSION").read_text().strip()
    html = (ROOT / "docs/index.html").read_text()
    # Numbers render from docs/site-data.json via data-bind spans; compare
    # the visible text, not the markup.
    visible = re.sub(r"<[^>]+>", "", html)
    assert f"{tools} MCP tools across {domains} domains" in html  # meta
    assert f"{tools} tools across {domains} domains" in visible  # prose
    assert f"v{version}" in visible
    rows = re.findall(r"<tr><td>([\w-]+)</td><td>(\d+)</td></tr>", html)
    top = sorted(surface["domain_counts"].items(), key=lambda kv: -kv[1])[: len(rows)]
    assert [(name, int(n)) for name, n in rows] == top


def test_homepage_pricing_ladder():
    html = re.sub(r"<[^>]+>", "", (ROOT / "docs/index.html").read_text())
    sales = (ROOT / "web/src/views/Sales.tsx").read_text()
    for tier in LADDER:
        assert tier in html
        assert tier in sales


def test_no_stale_tool_count_in_web_views():
    for path in (ROOT / "web/src/views").glob("*.tsx"):
        assert "311 tools" not in path.read_text(), path
