"""Tests for grounded dreaming: series monitor, estate harvest, GitHub
neighbors, Agensi marketplace, pool rotation, and lineage provenance.

The harvesters are tested against real fixtures, never mocked: tmp
directories for the local families, and a local HTTP server (a real HTTP
client path) for GitHub and Agensi. A test that can make a network call to
a real service is a defect, so the server fixture records every request
and the tests assert on what was actually asked for.
"""

from __future__ import annotations

import base64
import http.server
import json
import threading
import time
import urllib.parse
from pathlib import Path

import pytest

from mem20dreamz import engine, grounded, idle
from mem20dreamz.grounded import GroundedPool, NoGroundedSeeds
from mem20dreamz.lineage import Lineage
from mem20dreamz.seeds import SeedExhausted

LONG = " ".join(["lorem ipsum dolor sit amet consectetur adipiscing elit"] * 6)


# --- local HTTP server fixture -----------------------------------------------


@pytest.fixture
def local_server():
    """A real HTTP server on localhost serving canned responses.

    ``routes`` maps a path (no query) to (status, headers, body). Every
    request path is recorded in ``requests`` so a test can assert on exactly
    what the harvester asked for — including that it never asked for a
    skill body or a purchase URL.
    """
    routes: dict[str, tuple[int, dict[str, str], bytes]] = {}
    requests: list[str] = []

    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            path = urllib.parse.urlparse(self.path).path
            requests.append(path)
            status, headers, body = routes.get(path, (404, {}, b"not found"))
            self.send_response(status)
            for key, value in headers.items():
                self.send_header(key, value)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *args):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    base = f"http://127.0.0.1:{server.server_address[1]}"
    yield {"base": base, "routes": routes, "requests": requests}
    server.shutdown()
    server.server_close()


def _github_json(data) -> bytes:
    return json.dumps(data).encode("utf-8")


def _github_b64(text: str) -> str:
    return base64.b64encode(text.encode("utf-8")).decode("ascii")


# --- fixture estates ----------------------------------------------------------


def _write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


@pytest.fixture
def series_root(tmp_path):
    """All four series: comic, chronicles, cartoon, and an empty watershack."""
    root = tmp_path / "estate"
    _write(
        root / "docs" / "series" / "comic" / "issue-01.md",
        f"# Issue 01 — Chat Does Not Count\n\n{LONG} the counter reads 412 and "
        f"has never been right. Jayson counts instead of sleeping.\n\n"
        f"## The shack\n\n{LONG} Gabe builds a new bong every episode from "
        f"whatever random items he found that day.\n",
    )
    _write(
        root / "docs" / "series" / "chronicles" / "001.md",
        f"# 001 — Baseline reconciled\n\n{LONG} every figure in this "
        f"installment was measured against the tree, and the chapter names "
        f"the file or command it came from.\n",
    )
    _write(
        root / "docs" / "series" / "cartoon" / "index.md",
        f"# Z Corps — the cartoon\n\n{LONG} the camera pulls out of the "
        f"server cathedral and follows the characters home.\n",
    )
    (root / "docs" / "series" / "watershack").mkdir(parents=True)
    return root


@pytest.fixture
def bible_root(tmp_path):
    """A series dir holding a bible excerpt with an [INVENTION] marker."""
    root = tmp_path / "estate"
    _write(
        root / "comics" / "the-z-corps-cartoon" / "series-bible.md",
        "# Z CORPS — Cartoon Series Bible\n\n"
        "## Scribe\n\n"
        f"{LONG} Scribe narrates the show — dry, deadpan, present tense. "
        "[INVENTION — for Jesse to approve:] in the cartoon, Scribe has a "
        "life outside the ledger: a small room above a closed shop, a "
        "second ledger he writes in for himself.\n\n"
        "## Jayson\n\n"
        f"{LONG} Jayson is the main character. Gabe hangs out with him "
        "every episode.\n",
    )
    return root


@pytest.fixture
def estate_root(tmp_path):
    """An estate with real docs, a secrets dir, an oversized file, and node_modules."""
    root = tmp_path / "estate"
    _write(
        root / "docs" / "guide.md",
        f"# Guide\n\n{LONG} the dream engine keeps the artifact in full, "
        f"every intermediate version, and its own evolving config.\n\n"
        f"# Setup\n\n{LONG} the panel is eight distinct models, every one "
        f"verified to answer on this host by a real call.\n",
    )
    _write(
        root / "docs" / "old.md",
        f"# Old\n\n{LONG} this doc is stale and was written months ago; "
        f"nobody has touched it since the first launch.\n",
    )
    _write(
        root / "secrets" / "hidden.md",
        f"# Hidden\n\n{LONG} this file lives under secrets and must never "
        f"become a seed.\n",
    )
    _write(
        root / "docs" / "huge.md",
        "# Huge\n\n" + ("x" * (grounded.MAX_FILE_BYTES + 100)) + "\n",
    )
    _write(
        root / "node_modules" / "dep" / "README.md",
        f"# Dep\n\n{LONG} a dependency readme must never become a seed.\n",
    )
    _write(
        root / "mem20thingz" / "README.md",
        f"# Thingz\n\n{LONG} a subsystem readme is estate material and "
        f"may become a seed.\n",
    )
    old = root / "docs" / "old.md"
    ancient = time.time() - 30 * 24 * 3600
    import os

    os.utime(old, (ancient, ancient))
    return root


# --- series monitor -----------------------------------------------------------


def test_series_monitor_reads_all_four_series(series_root):
    result = grounded.harvest_series(str(series_root))
    kinds = {s.series for s in result.seeds}
    assert kinds == {"the-z-corps", "chronicles", "cartoon"}
    assert result.yielded == 4, "one seed per passage in the fixture"
    by_series = {}
    for seed in result.seeds:
        by_series.setdefault(seed.series, []).append(seed)
    assert len(by_series["the-z-corps"]) == 2
    assert len(by_series["chronicles"]) == 1
    assert len(by_series["cartoon"]) == 1
    assert "watershack" in result.empty, "the empty dir is recorded, not faked"
    assert "missing" not in result.empty["watershack"]
    for seed in result.seeds:
        assert seed.path, "a series seed names its file"
        assert seed.excerpt, "a series seed carries a real excerpt"
        assert seed.sha256, "a series seed is fingerprinted"
        assert seed.canon, "a series seed carries its canon note"


def test_series_monitor_records_a_missing_dir_as_empty(tmp_path):
    root = tmp_path / "estate"
    _write(
        root / "docs" / "series" / "comic" / "issue-01.md",
        f"# Issue 01\n\n{LONG} the counter reads 412.\n",
    )
    result = grounded.harvest_series(str(root))
    assert result.yielded == 1
    assert "watershack" in result.empty
    assert "missing" in result.empty["watershack"]


def test_canon_guard_invention_is_never_comics_canon(bible_root):
    result = grounded.harvest_series(str(bible_root))
    invented = [s for s in result.seeds if "Scribe" in s.excerpt]
    assert invented, "the bible excerpt must yield a seed"
    seed = invented[0]
    assert "[INVENTION]" in seed.canon or "INVENTION" in seed.canon
    assert "not comics canon" in seed.text
    assert "never as established comics fact" in seed.canon
    assert seed.seed_source()["canon"] == seed.canon
    plain = [s for s in result.seeds if "Jayson is the main character" in s.excerpt]
    assert plain, "the non-invention passage must also yield a seed"
    assert "not comics canon" not in plain[0].text
    assert "cartoon canon" in plain[0].canon


def test_series_seed_fingerprint_is_stable(series_root):
    first = grounded.harvest_series(str(series_root))
    second = grounded.harvest_series(str(series_root))
    assert [s.fingerprint for s in first.seeds] == [s.fingerprint for s in second.seeds]
    assert len({s.fingerprint for s in first.seeds}) == len(first.seeds)


# --- estate harvest -----------------------------------------------------------


def test_estate_harvest_reads_docs_and_readmes_but_not_secrets(estate_root):
    result = grounded.harvest_estate(str(estate_root))
    paths = {s.path for s in result.seeds}
    assert "docs/guide.md" in paths
    assert "mem20thingz/README.md" in paths
    assert not any("secrets" in p for p in paths), "secrets/ must never seed"
    assert not any("node_modules" in p for p in paths)
    assert not any("huge" in p for p in paths), "an oversized file is skipped"
    assert all(s.kind == "estate" for s in result.seeds)
    assert all(s.excerpt and s.sha256 for s in result.seeds)


def test_estate_harvest_prefers_recently_modified_files(estate_root):
    result = grounded.harvest_estate(str(estate_root))
    assert result.seeds, "the harvest must yield seeds"
    paths = [s.path for s in result.seeds]
    assert "docs/guide.md" in paths and "docs/old.md" in paths
    assert paths.index("docs/guide.md") < paths.index("docs/old.md"), (
        "the recently modified doc surfaces before the month-old one"
    )


# --- github neighbors ----------------------------------------------------------


def _github_routes(server, readme_text: str, guide_text: str) -> None:
    server["routes"]["/repos/acme/widgets/git/trees/HEAD"] = (
        200,
        {},
        _github_json(
            {
                "tree": [
                    {"path": "README.md", "type": "blob"},
                    {"path": "docs/guide.md", "type": "blob"},
                    {"path": "src/code.py", "type": "blob"},
                ]
            }
        ),
    )
    server["routes"]["/repos/acme/widgets/contents/README.md"] = (
        200,
        {},
        _github_json({"content": _github_b64(readme_text)}),
    )
    server["routes"]["/repos/acme/widgets/contents/docs/guide.md"] = (
        200,
        {},
        _github_json({"content": _github_b64(guide_text)}),
    )


def test_github_harvest_reads_a_public_repo(local_server, monkeypatch):
    readme = (
        f"# Widgets\n\n{LONG} widgets turn a pile of parts into a thing "
        f"you can hold, and the manual says which part goes where.\n"
    )
    _github_routes(local_server, readme, "short guide, too short to seed.")
    monkeypatch.setenv("MEM20DREAM_GITHUB_API_BASE", local_server["base"])
    state: dict = {}
    result = grounded.harvest_github(
        state, neighbors=[{"owner": "acme", "repo": "widgets", "description": ""}]
    )
    assert result.yielded == 1
    seed = result.seeds[0]
    assert seed.kind == "github"
    assert seed.repo == "acme/widgets"
    assert seed.path == "README.md"
    assert "widgets turn a pile of parts" in seed.excerpt
    assert seed.sha256 and seed.fingerprint
    # The file list is cached: a second harvest reuses it without re-listing.
    before = list(local_server["requests"])
    result2 = grounded.harvest_github(
        state, neighbors=[{"owner": "acme", "repo": "widgets", "description": ""}]
    )
    assert result2.yielded == 1
    assert "/repos/acme/widgets/git/trees/HEAD" not in [
        r for r in local_server["requests"][len(before):]
    ]


def test_github_rate_limit_is_an_honest_skip(local_server, monkeypatch):
    local_server["routes"]["/repos/acme/widgets/git/trees/HEAD"] = (
        403,
        {"X-RateLimit-Remaining": "0"},
        _github_json({"message": "API rate limit exceeded"}),
    )
    monkeypatch.setenv("MEM20DREAM_GITHUB_API_BASE", local_server["base"])
    result = grounded.harvest_github(
        {}, neighbors=[{"owner": "acme", "repo": "widgets", "description": ""}]
    )
    assert result.yielded == 0
    assert result.seeds == []
    assert any("rate limited" in f for f in result.failures)


def test_github_missing_repo_is_recorded_not_faked(local_server, monkeypatch):
    local_server["routes"]["/repos/acme/widgets/git/trees/HEAD"] = (
        404,
        {},
        _github_json({"message": "Not Found"}),
    )
    monkeypatch.setenv("MEM20DREAM_GITHUB_API_BASE", local_server["base"])
    result = grounded.harvest_github(
        {}, neighbors=[{"owner": "acme", "repo": "widgets", "description": ""}]
    )
    assert result.yielded == 0
    assert any("404" in f for f in result.failures)


def test_neighbors_config_is_public_only():
    neighbors = grounded.load_neighbors()
    assert len(neighbors) == 40, "the inventory lists 43 repos, 3 private"
    keys = {(n["owner"], n["repo"]) for n in neighbors}
    assert ("bythewayz66-glitch", "project-6") not in keys
    assert ("bythewayz66-glitch", "altima2000") not in keys
    assert ("playtorawx-ui", "JaysonAI") not in keys
    assert ("bythewayz66-glitch", "mem20") in keys
    assert ("JaysonAIOnline", "oreo") in keys


# --- agensi marketplace --------------------------------------------------------


AGENSI_HOME_HTML = """<html><body>
<article>
<a aria-label="Open LLM becomes an Award Winning App &amp; Site Designer" href="/skills/llm-becomes-an-award-winning-app-site-designer"></a>
<h3>LLM becomes an Award Winning App &amp; Site Designer</h3>
<p>by <a href="/creators/aman-garg">Aman G.</a></p>
<span>$9.99</span>
<p class="text-xs text-muted-foreground mt-3 line-clamp-2 leading-relaxed">V4: Now for apps too. Stop shipping AI sites and apps that look like AI made them. Your agent researches your category first, then designs.</p>
<span title="289 uses">289</span>
<span title="4.3 from 11 reviews">4.3<span>(11)</span></span>
</article>
<article>
<a aria-label="Open temporal reasoning sleuth" href="/skills/temporal-reasoning-sleuth"></a>
<h3>temporal reasoning sleuth</h3>
<p>by <a href="/creators/loreto">loreto</a></p>
<span>$15</span>
<p class="text-xs text-muted-foreground mt-3 line-clamp-2 leading-relaxed">Give AI agents the ability to trace decision chains, reconstruct causal sequences, and reason over complex event timelines spanning months or years.</p>
<span title="118 uses">118</span>
<span title="5.0 from 1 reviews">5.0<span>(1)</span></span>
</article>
<article>
<a aria-label="Open synthesizing institutional knowledge" href="/skills/synthesizing-institutional-knowledge"></a>
<h3>synthesizing institutional knowledge</h3>
<p>by <a href="/creators/loreto">loreto</a></p>
<span>$10</span>
<p class="text-xs text-muted-foreground mt-3 line-clamp-2 leading-relaxed">Builds the organizational memory schema your AI agent needs to answer why — capturing decision provenance, causal chains, and event context that embedding-based retrieval permanently discards.</p>
<span title="5 uses">5</span>
<span title="5.0 from 1 reviews">5.0<span>(1)</span></span>
</article>
<a href="/openclaw-marketplace/writing-content">Writing &amp; Content</a>
<a href="/openclaw-marketplace/branding-design">Branding &amp; Design</a>
</body></html>
"""

AGENSI_CATEGORY_HTML = """<html><body>
<article>
<a aria-label="Open Novel Master Engine" href="/skills/novel-master-engine"></a>
<h3>Novel Master Engine</h3>
<p>by <a href="/creators/joker">Joker</a></p>
<span>Free</span>
<p class="text-xs text-muted-foreground mt-3 line-clamp-2 leading-relaxed">Publishing House: One Prompt to a Complete Novel, with chapters, characters, and a plot that holds together.</p>
<span title="42 uses">42</span>
<span title="4.8 from 3 reviews">4.8<span>(3)</span></span>
</article>
</body></html>
"""


def _agensi_routes(server) -> None:
    server["routes"]["/openclaw-marketplace"] = (
        200,
        {"Content-Type": "text/html"},
        AGENSI_HOME_HTML.encode("utf-8"),
    )
    server["routes"]["/openclaw-marketplace/writing-content"] = (
        200,
        {"Content-Type": "text/html"},
        AGENSI_CATEGORY_HTML.encode("utf-8"),
    )
    server["routes"]["/openclaw-marketplace/branding-design"] = (
        200,
        {"Content-Type": "text/html"},
        """<html><body>
<article>
<a aria-label="Open Bounty Security Pattern Master Library" href="/skills/bounty-security-pattern-master-library"></a>
<h3>Bounty Security Pattern Master Library — 399 Vulnerability Patterns</h3>
<p>by <a href="/creators/atlas-agent-suite">Atlas Agent Suite</a></p>
<span>$75</span>
<p class="text-xs text-muted-foreground mt-3 line-clamp-2 leading-relaxed">A premium library of 399 vulnerability patterns and DeFi attack vectors for AI-driven bug hunting and security audits.</p>
<span title="19 uses">19</span>
<span title="5.0 from 1 reviews">5.0<span>(1)</span></span>
</article>
</body></html>
""".encode("utf-8"),
    )


def test_agensi_parses_real_listing_shape(local_server, monkeypatch):
    _agensi_routes(local_server)
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    result = grounded.harvest_agensi({})
    assert result.yielded == 3
    first = result.seeds[0]
    assert first.kind == "agensi"
    assert "LLM becomes an Award Winning App &amp; Site Designer" not in first.text
    assert "LLM becomes an Award Winning App & Site Designer" in first.text
    assert "Aman G." in first.text
    assert "$9.99" in first.text
    assert "4.3 from 11 reviews" in first.text
    assert "289 uses" in first.text
    assert "researches your category first" in first.excerpt
    source = first.seed_source()
    assert source["kind"] == "agensi"
    assert source["path"] == (
        local_server["base"] + "/skills/llm-becomes-an-award-winning-app-site-designer"
    )
    assert source["sha256"] == first.sha256
    titles = [s.text.split("\n")[0] for s in result.seeds]
    assert any("temporal reasoning sleuth" in t for t in titles)
    assert any("synthesizing institutional knowledge" in t for t in titles)


def test_agensi_categories_are_discovered_from_the_page(local_server, monkeypatch):
    _agensi_routes(local_server)
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    state: dict = {}
    grounded.harvest_agensi(state)
    assert state["grounded_agensi_cache"]["categories"] == [
        "writing-content",
        "branding-design",
    ]


def test_agensi_degradation_skips_the_source_but_not_the_dream(
    local_server, monkeypatch, series_root
):
    local_server["routes"]["/openclaw-marketplace"] = (429, {}, b"slow down")
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    state: dict = {}
    result = grounded.harvest_agensi(state)
    assert result.yielded == 0
    assert result.seeds == []
    assert any("429" in f for f in result.failures)
    # The pool still dreams from the other families.
    pool = GroundedPool(state, root=str(series_root), neighbors=[])
    seed, source = pool.draw()
    assert source["kind"] == "series"


def test_agensi_empty_page_yields_no_seeds(local_server, monkeypatch):
    local_server["routes"]["/openclaw-marketplace"] = (
        200,
        {"Content-Type": "text/html"},
        b"<html><body><p>nothing listed here</p></body></html>",
    )
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    result = grounded.harvest_agensi({})
    assert result.yielded == 0
    assert "agensi" in result.empty


def test_agensi_only_requests_listing_pages(local_server, monkeypatch):
    _agensi_routes(local_server)
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    state: dict = {}
    grounded.harvest_agensi(state)  # cold: home page
    grounded.harvest_agensi(state)  # next due page: a category
    grounded.harvest_agensi(state)  # nothing due: no fetch
    for path in local_server["requests"]:
        assert path == "/openclaw-marketplace" or path.startswith(
            "/openclaw-marketplace/"
        ), path
        assert "/skills/" not in path
        assert "SKILL.md" not in path
        assert "buy" not in path and "checkout" not in path


def test_agensi_bounds_one_fetch_per_turn_and_cache_reuse(local_server, monkeypatch):
    _agensi_routes(local_server)
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    state: dict = {}
    first = grounded.harvest_agensi(state)
    assert len(local_server["requests"]) == 1, "one fetch on a cold turn"
    assert first.yielded == 3
    second = grounded.harvest_agensi(state)
    assert len(local_server["requests"]) == 2, "at most one fetch per turn"
    assert second.yielded == 4, "cached home listings plus the category page"
    third = grounded.harvest_agensi(state)
    assert len(local_server["requests"]) == 3, "one fetch per turn, rotating pages"
    assert third.yielded == 5
    fourth = grounded.harvest_agensi(state)
    assert len(local_server["requests"]) == 3, "a warm turn fetches nothing"
    assert fourth.yielded == 5, "the cache is reused with zero fetches"


def test_agensi_refuses_non_listing_urls():
    assert grounded._agensi_allowed_url("https://www.agensi.io/openclaw-marketplace")
    assert grounded._agensi_allowed_url(
        "https://www.agensi.io/openclaw-marketplace/writing-content"
    )
    assert not grounded._agensi_allowed_url(
        "https://www.agensi.io/skills/llm-becomes-an-award-winning-app-site-designer"
    )
    assert not grounded._agensi_allowed_url("https://www.agensi.io/openclaw-marketplace/buy")
    assert not grounded._agensi_allowed_url("https://evil.example.com/openclaw-marketplace")


# --- pool: rotation, dedup, exhaustion, fallback ------------------------------


@pytest.fixture
def rotation_root(tmp_path):
    """One tiny root with exactly 3 series + 2 estate seeds."""
    root = tmp_path / "estate"
    _write(
        root / "docs" / "series" / "comic" / "issue-01.html",
        "<html><head><title>Issue 01</title></head><body>"
        "<nav><a href='/'>Home</a></nav>"
        f"<p>{LONG} the counter reads 412 and has never been right, and "
        "Jayson counts instead of sleeping.</p>"
        f"<p>{LONG} Gabe builds a new bong every episode from whatever "
        "random items he found that day.</p>"
        f"<p>{LONG} Scribe writes everything down and never softens an "
        "absence.</p>"
        "</body></html>",
    )
    _write(root / "docs" / "series" / "chronicles" / "001.html",
           "<html><body><p>Short chronicle note.</p></body></html>")
    _write(root / "docs" / "series" / "cartoon" / "index.html",
           "<html><body><p>Short cartoon note.</p></body></html>")
    (root / "docs" / "series" / "watershack").mkdir(parents=True)
    _write(
        root / "docs" / "guide.md",
        f"# Guide\n\n{LONG} the dream engine keeps the artifact in full, "
        f"every intermediate version, and its own evolving config.\n\n"
        f"# Setup\n\n{LONG} the panel is eight distinct models, every one "
        f"verified to answer on this host by a real call.\n",
    )
    return root


AGENSI_SINGLE_HTML = """<html><body>
<article>
<a aria-label="Open LLM becomes an Award Winning App &amp; Site Designer" href="/skills/llm-becomes-an-award-winning-app-site-designer"></a>
<h3>LLM becomes an Award Winning App &amp; Site Designer</h3>
<p>by <a href="/creators/aman-garg">Aman G.</a></p>
<span>$9.99</span>
<p class="text-xs text-muted-foreground mt-3 line-clamp-2 leading-relaxed">V4: Now for apps too. Stop shipping AI sites and apps that look like AI made them. Your agent researches your category first, then designs.</p>
<span title="289 uses">289</span>
<span title="4.3 from 11 reviews">4.3<span>(11)</span></span>
</article>
</body></html>
"""


def _rotation_servers(local_server):
    readme = (
        f"# Widgets\n\n{LONG} widgets turn a pile of parts into a thing "
        f"you can hold, and the manual says which part goes where.\n"
    )
    _github_routes(local_server, readme, "short guide, too short to seed.")
    local_server["routes"]["/openclaw-marketplace"] = (
        200,
        {"Content-Type": "text/html"},
        AGENSI_SINGLE_HTML.encode("utf-8"),
    )


def test_pool_rotation_is_weighted_toward_series(
    local_server, monkeypatch, rotation_root
):
    _rotation_servers(local_server)
    monkeypatch.setenv("MEM20DREAM_GITHUB_API_BASE", local_server["base"])
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    state: dict = {}
    pool = GroundedPool(
        state,
        root=str(rotation_root),
        neighbors=[{"owner": "acme", "repo": "widgets", "description": ""}],
    )
    kinds = [pool.draw()[1]["kind"] for _ in range(7)]
    assert kinds == ["series", "series", "series", "estate", "estate", "github", "agensi"]
    assert len(state["grounded_issued"]) == 7
    assert len(set(state["grounded_issued"])) == 7, "no seed repeats"
    with pytest.raises(SeedExhausted):
        pool.draw()


def test_pool_issued_ledger_persists_across_reloads(
    local_server, monkeypatch, rotation_root
):
    _rotation_servers(local_server)
    monkeypatch.setenv("MEM20DREAM_GITHUB_API_BASE", local_server["base"])
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    state: dict = {}
    kwargs = {
        "root": str(rotation_root),
        "neighbors": [{"owner": "acme", "repo": "widgets", "description": ""}],
    }
    first_pool = GroundedPool(state, **kwargs)
    first_text, _ = first_pool.draw()
    second_text, _ = first_pool.draw()
    assert first_text != second_text
    # A fresh pool on the same state never re-issues either seed.
    second_pool = GroundedPool(state, **kwargs)
    third_text, _ = second_pool.draw()
    assert third_text not in (first_text, second_text)
    assert len(state["grounded_issued"]) == 3


def test_pool_raises_no_grounded_seeds_when_every_source_is_empty(
    local_server, monkeypatch, tmp_path
):
    local_server["routes"]["/openclaw-marketplace"] = (500, {}, b"boom")
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    empty_root = tmp_path / "empty-estate"
    empty_root.mkdir()
    pool = GroundedPool({}, root=str(empty_root), neighbors=[])
    with pytest.raises(NoGroundedSeeds):
        pool.draw()


def test_idle_next_seed_falls_back_to_random_only_when_grounded_is_empty(
    monkeypatch, tmp_path
):
    monkeypatch.setattr(idle, "LOCK", str(tmp_path / "active.lock"))
    monkeypatch.setattr(idle, "STATE", str(tmp_path / "idle-state.json"))

    def _empty(state, **kwargs):
        raise NoGroundedSeeds("all four grounded sources yielded zero seeds")

    monkeypatch.setattr(grounded, "next_grounded_seed", _empty)
    seed, source = idle.next_seed()
    assert source["kind"] == "random_fallback"
    assert seed, "the fallback still produces a cue"
    assert "all four grounded sources" in source["reason"]
    saved = json.loads(Path(idle.STATE).read_text())
    assert saved["random_fallback_count"] == 1
    assert saved["random_fallbacks"][0]["reason"]


def test_idle_next_seed_draws_grounded_first(monkeypatch, tmp_path):
    monkeypatch.setattr(idle, "LOCK", str(tmp_path / "active.lock"))
    monkeypatch.setattr(idle, "STATE", str(tmp_path / "idle-state.json"))
    seed, source = idle.next_seed()
    assert source["kind"] == "series", "rotation starts weighted at series"
    assert seed
    assert source["sha256"] and source["path"]
    saved = json.loads(Path(idle.STATE).read_text())
    assert saved.get("random_fallback_count", 0) == 0
    assert len(saved["grounded_issued"]) == 1


# --- lineage provenance -------------------------------------------------------


def test_lineage_seed_source_round_trip(monkeypatch, tmp_path):
    monkeypatch.setattr("mem20dreamz.lineage.STORE", str(tmp_path / "dreams"))
    source = {
        "kind": "series",
        "series": "cartoon",
        "path": "docs/series/cartoon/index.html",
        "excerpt": "the shack at dawn",
        "sha256": "abc123",
        "canon": "cartoon canon: the nightly shack ritual",
    }
    lineage = Lineage(
        dream_id="dream-grounded-1",
        seed="s",
        kind="idle_idea",
        foundation="s",
        artifact="s",
        seed_source=source,
    )
    lineage.save()
    reloaded = Lineage.load("dream-grounded-1")
    assert reloaded is not None
    assert reloaded.seed_source == source
    assert reloaded.status()["seed_source_kind"] == "series"
    assert reloaded.status()["seed_source_path"] == "docs/series/cartoon/index.html"


def test_old_lineage_without_seed_source_loads_empty(monkeypatch, tmp_path):
    monkeypatch.setattr("mem20dreamz.lineage.STORE", str(tmp_path / "dreams"))
    lineage = Lineage(dream_id="dream-old", seed="s", foundation="s", artifact="s")
    data = lineage.as_dict()
    data.pop("seed_source")
    path = tmp_path / "dreams" / "dream-old"
    path.mkdir(parents=True)
    (path / "lineage.json").write_text(json.dumps(data), encoding="utf-8")
    reloaded = Lineage.load("dream-old")
    assert reloaded is not None
    assert reloaded.seed_source == {}


def test_new_dream_carries_seed_source(monkeypatch, tmp_path):
    monkeypatch.setattr("mem20dreamz.lineage.STORE", str(tmp_path / "dreams"))
    source = {"kind": "estate", "path": "docs/guide.md", "excerpt": "x", "sha256": "abc"}
    lineage = engine.new_dream(
        "seed text", kind="idle_idea", foundation="seed text", seed_source=source
    )
    assert lineage.seed_source == source
    reloaded = Lineage.load(lineage.dream_id)
    assert reloaded is not None
    assert reloaded.seed_source == source


# --- CLI ----------------------------------------------------------------------


def test_cli_grounded_preview_does_not_consume(local_server, monkeypatch, tmp_path):
    readme = (
        f"# Widgets\n\n{LONG} widgets turn a pile of parts into a thing "
        f"you can hold, and the manual says which part goes where.\n"
    )
    _github_routes(local_server, readme, "short guide, too short to seed.")
    _agensi_routes(local_server)
    monkeypatch.setenv("MEM20DREAM_GITHUB_API_BASE", local_server["base"])
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    monkeypatch.setattr(idle, "LOCK", str(tmp_path / "active.lock"))
    monkeypatch.setattr(idle, "STATE", str(tmp_path / "idle-state.json"))
    monkeypatch.setattr("mem20dreamz.lineage.STORE", str(tmp_path / "dreams"))

    from mem20dreamz import __main__ as cli

    import contextlib
    import io

    outputs = []
    for _ in range(2):
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            assert cli.main(["grounded"]) == 0
        outputs.append(json.loads(buf.getvalue()))
    assert outputs[0]["next_seed"]["text"] == outputs[1]["next_seed"]["text"]
    assert outputs[0]["next_seed"]["source"]["kind"] == "series"
    assert set(outputs[0]["stats"]["families"]) == {"series", "estate", "github", "agensi"}
    if Path(idle.STATE).exists():
        assert not json.loads(Path(idle.STATE).read_text()).get("grounded_issued")


def test_cli_seed_sources_reports_all_families(local_server, monkeypatch, tmp_path):
    _agensi_routes(local_server)
    monkeypatch.setenv("MEM20DREAM_AGENSI_BASE", local_server["base"])
    monkeypatch.setattr(idle, "LOCK", str(tmp_path / "active.lock"))
    monkeypatch.setattr(idle, "STATE", str(tmp_path / "idle-state.json"))
    monkeypatch.setattr("mem20dreamz.lineage.STORE", str(tmp_path / "dreams"))

    from mem20dreamz import __main__ as cli

    import contextlib
    import io

    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        assert cli.main(["seed-sources"]) == 0
    stats = json.loads(buf.getvalue())
    assert set(stats["families"]) == {"series", "estate", "github", "agensi"}
    assert stats["families"]["series"]["available"] > 0
    assert stats["families"]["agensi"]["cached_skills"] > 0
    assert stats["issued_total"] == 0
