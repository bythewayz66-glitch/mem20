"""Grounded seeds: dreams fed by real material, not random pairings.

The idle fleet's 442 random-seed dreams produced 0 inventions; all 9
inventions came from Jesse's two hand-seeded dreams. A random cue is a
collision of two words with no material behind it, and the panel can only
riff on the words themselves. A grounded seed carries substance: a real
thread from the series, a real claim from the estate's docs, a real project
from a neighboring repo, or a real skill listing from the Agensi marketplace.

Four source families feed one pool:

* ``series`` — the four series (THE Z CORPS comics, Mem20-naration's
  Chronicles, the Z Corps cartoon, Gabe's WaterShack live-action), re-read
  every turn from the estate so new material surfaces as it lands.
* ``estate`` — markdown across the estate (docs, roadmaps, READMEs), bounded
  and recency-preferring, so a new doc surfaces within a turn or two.
* ``github`` — any PUBLIC repository on GitHub, starting from the 40 public
  repos in ``neighbors.json``. Public only: private repos are never attempted.
* ``agensi`` — public Agensi marketplace listing pages (OpenClaw marketplace),
  read over plain HTTPS with no auth. Listings only: titles, creators,
  prices, descriptions, ratings. Never a skill body, never a purchase.

The pool rotates across the families weighted toward series, dedupes on an
issued ledger persisted in the idle state, and falls back to the old random
cue generator ONLY when every grounded source yields zero seeds. When the
sources are non-empty but everything has been issued, the pool raises
``SeedExhausted`` rather than repeating a seed.
"""

from __future__ import annotations

import base64
import copy
import hashlib
import json
import os
import re
import subprocess
import time
import urllib.error
import urllib.parse
import urllib.request
from dataclasses import dataclass, field
from html.parser import HTMLParser
from typing import Any

from . import estate, seeds

#: Rotation across the four families, weighted toward series: Jesse's
#: explicit priority. The pool walks this sequence from the persisted
#: pointer and takes the first family with an unissued seed.
ROTATION = ("series", "series", "series", "estate", "estate", "github", "agensi")

#: A harvest must take seconds, not minutes.
MAX_FILE_BYTES = 200_000
ESTATE_WALK_BUDGET_S = 15.0
ESTATE_FILES_SCANNED_CAP = 5000
ESTATE_FILES_READ_CAP = 120
ESTATE_SEEDS_CAP = 100
SERIES_SEEDS_PER_FILE = 3
SERIES_SEEDS_CAP = 150

#: Passage bounds. A seed needs substance: shorter than this is a heading
#: or a nav fragment, longer than this is a chapter, not a cue.
PASSAGE_MIN_CHARS = 120
PASSAGE_MAX_CHARS = 2000
EXCERPT_CHARS = 400
SEED_TEXT_CHARS = 1200

SKIP_DIRS = frozenset(
    {".git", ".venv", "venv", "node_modules", "__pycache__", ".sitemap", "secrets", "backups"}
)

#: The four series and the estate directories that carry them, relative to
#: the estate root. ``watershack`` has no directory in this checkout (the
#: episode lives on branch series/watershack, PR #497, not main): the
#: monitor records it empty rather than inventing material for it.
SERIES_SOURCES: dict[str, list[str]] = {
    "the-z-corps": ["docs/series/comic", "comics/the-z-corps"],
    "chronicles": ["docs/series/chronicles", "docs/app/narrative"],
    "cartoon": ["docs/series/cartoon", "comics/the-z-corps-cartoon"],
    "watershack": ["docs/series/watershack"],
}

#: Canon notes, one per series, drawn from the series bible
#: (~/workspace/your_files/z-corps-cartoon-series-bible.md, the source of
#: truth; the in-repo copy at comics/the-z-corps-cartoon/series-bible.md is
#: one sentence behind it — it lacks the three-realities-three-pipes rule —
#: so the note below, not the harvested file, carries the canon). A series
#: seed carries its note so the dreamer knows which rule the seed respects.
SERIES_CANON: dict[str, str] = {
    "the-z-corps": (
        "comics canon: the count, the counter, the record — what the issue "
        "says, not what the cartoon adds (bible section 1)"
    ),
    "chronicles": (
        "chronicles canon: Mem20-naration's serial record of what the "
        "repository actually did, measured against the tree (bible sources)"
    ),
    "cartoon": (
        "cartoon canon: the nightly shack ritual and the fixed 'I love you' "
        "closing beat hold every episode except the series finale, which "
        "ends on the shack at dawn with all the bongs on the counter; three "
        "realities, three pipes — mem20/Z Corps waterpipe, O-pen-code "
        "peacepipe, Claud's Curser the Cone (bible section 5)"
    ),
    "watershack": (
        "live-action canon: Gabe's WaterShack, the Zcorpse crew, the shack "
        "as home base (bible section 2, Gabe)"
    ),
}

#: The canon guard. The bible marks cartoon expansions the comics do not
#: say with [INVENTION]; a seed built from such material must never present
#: it as comics canon.
INVENTION_MARKER = "[INVENTION"
INVENTION_CANON = (
    "canon guard: this passage is marked [INVENTION] in the series bible — "
    "cartoon expansion for Jesse to approve, NEVER comics canon. Dream from "
    "it as an invention, never as established comics fact (bible section 2)"
)

#: Phrases that mark page chrome rather than series prose. HTML series pages
#: carry nav and hero boilerplate; a passage starting with one of these is
#: not material.
CHROME_PREFIXES = (
    "m mem20",
    "mem20 series",
    "the comicbook artist ·",
    "mem20-naration's chronicles ·",
    "z corps ·",
)


class NoGroundedSeeds(RuntimeError):
    """Every grounded source yielded zero seeds on this turn."""


class GitHubRateLimited(RuntimeError):
    """GitHub said the rate limit is spent; the harvest is skipped, not faked."""


class GitHubUnavailable(RuntimeError):
    """GitHub could not be read (network, auth, or an unexpected status)."""


class AgensiUnavailable(RuntimeError):
    """The Agensi marketplace page could not be read (HTTP error, block, timeout)."""


@dataclass
class GroundedSeed:
    """One grounded seed: a cue with its provenance attached.

    ``fingerprint`` is (kind, locator, sha256 of the normalized excerpt):
    the same material re-harvested later produces the same fingerprint, so
    the issued ledger never re-issues it.
    """

    text: str
    kind: str  # series | estate | github | agensi
    series: str = ""
    path: str = ""
    repo: str = ""
    excerpt: str = ""
    sha256: str = ""
    canon: str = ""
    fingerprint: str = ""

    def seed_source(self) -> dict[str, Any]:
        """The lineage record: how later analysis tells which sources invent."""
        source: dict[str, Any] = {
            "kind": self.kind,
            "path": self.path,
            "excerpt": self.excerpt[:EXCERPT_CHARS],
            "sha256": self.sha256,
        }
        if self.series:
            source["series"] = self.series
        if self.repo:
            source["repo"] = self.repo
        if self.canon:
            source["canon"] = self.canon
        return source


@dataclass
class HarvestResult:
    """What one family's harvest produced, including what it did not."""

    seeds: list[GroundedSeed] = field(default_factory=list)
    yielded: int = 0
    failures: list[str] = field(default_factory=list)
    empty: dict[str, str] = field(default_factory=dict)


def _normalize(text: str) -> str:
    return re.sub(r"\s+", " ", text).strip()


def _excerpt(text: str, cap: int = EXCERPT_CHARS) -> str:
    clean = _normalize(text)
    return clean if len(clean) <= cap else clean[: cap - 3].rstrip() + "..."


def _fingerprint(kind: str, locator: str, excerpt: str) -> tuple[str, str]:
    digest = hashlib.sha256(_normalize(excerpt).encode("utf-8")).hexdigest()
    return f"{kind}|{locator}|{digest}", digest


def _split_passages(text: str) -> list[str]:
    """Heading- or blank-line-delimited passages with substance.

    Markdown headings start a new passage; blank lines separate paragraphs.
    A passage shorter than the floor is a heading or a fragment, and one
    longer than the ceiling is a chapter — neither is a cue.
    """
    chunks: list[str] = []
    current: list[str] = []
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith("#") and current:
            chunks.append("\n".join(current))
            current = [line]
        elif not stripped and current:
            chunks.append("\n".join(current))
            current = []
        elif stripped:
            current.append(line)
    if current:
        chunks.append("\n".join(current))
    out: list[str] = []
    for chunk in chunks:
        clean = _normalize(chunk)
        if PASSAGE_MIN_CHARS <= len(clean) <= PASSAGE_MAX_CHARS:
            out.append(clean)
    return out


class _BlockTextParser(HTMLParser):
    """Block-level text from an HTML page, without nav/script/style chrome.

    Block elements (p, h1-h6, li, blockquote, td) delimit passages. Text
    inside <nav>, <script> or <style> is dropped: it is chrome, not prose.
    """

    BLOCK_TAGS = {"p", "h1", "h2", "h3", "h4", "h5", "h6", "li", "blockquote", "td"}
    SKIP_TAGS = {"nav", "script", "style", "head"}

    def __init__(self) -> None:
        super().__init__(convert_charrefs=True)
        self.blocks: list[str] = []
        self._current: list[str] = []
        self._skip_depth = 0
        self._in_block = False

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        if tag in self.SKIP_TAGS:
            self._skip_depth += 1
            return
        if self._skip_depth:
            return
        if tag in self.BLOCK_TAGS:
            self._flush()
            self._in_block = True

    def handle_endtag(self, tag: str) -> None:
        if tag in self.SKIP_TAGS:
            self._skip_depth = max(0, self._skip_depth - 1)
            return
        if self._skip_depth:
            return
        if tag in self.BLOCK_TAGS:
            self._flush()
            self._in_block = False

    def handle_data(self, data: str) -> None:
        if self._skip_depth or not self._in_block:
            return
        stripped = data.strip()
        if stripped:
            self._current.append(stripped)

    def _flush(self) -> None:
        if self._current:
            self.blocks.append(" ".join(self._current))
            self._current = []

    def text(self) -> str:
        self._flush()
        return "\n\n".join(self.blocks)


def _read_text_file(path: str) -> str:
    """Markdown as-is; HTML as block text; anything else is not prose."""
    _, ext = os.path.splitext(path)
    try:
        with open(path, encoding="utf-8", errors="replace") as handle:
            raw = handle.read(MAX_FILE_BYTES + 1)
    except OSError:
        return ""
    if len(raw) > MAX_FILE_BYTES:
        return ""
    if ext.lower() == ".html":
        parser = _BlockTextParser()
        try:
            parser.feed(raw)
        except Exception:  # noqa: BLE001 - a malformed page yields no seeds, not a crash
            return ""
        return parser.text()
    if ext.lower() == ".md":
        return raw
    return ""


def _series_seed(series: str, relpath: str, passage: str) -> GroundedSeed:
    excerpt = _excerpt(passage)
    invented = INVENTION_MARKER in passage.upper()
    canon = INVENTION_CANON if invented else SERIES_CANON.get(series, "")
    fingerprint, digest = _fingerprint("series", f"{series}:{relpath}", excerpt)
    lines = []
    if invented:
        lines.append("[cartoon invention — not comics canon]")
    lines.append(f"[{series} — {relpath}]")
    lines.append(excerpt)
    lines.append("What does this thread leave open, and what happens next that nobody has written yet?")
    if canon:
        lines.append(f"Canon: {canon}")
    text = "\n".join(lines)[:SEED_TEXT_CHARS]
    return GroundedSeed(
        text=text,
        kind="series",
        series=series,
        path=relpath,
        excerpt=excerpt,
        sha256=digest,
        canon=canon,
        fingerprint=fingerprint,
    )


def harvest_series(
    root: str | None = None,
    series_sources: dict[str, list[str]] | None = None,
) -> HarvestResult:
    """Re-read current series state and yield seeds from real series material.

    Cheap by design: a small file set, re-read every turn, so a new episode
    or a changed bible surfaces as new seeds. An empty or missing series
    directory yields NO seeds and is recorded in ``empty`` — never faked.
    """
    base = root or estate.ESTATE_ROOT
    sources = series_sources if series_sources is not None else SERIES_SOURCES
    result = HarvestResult()
    for series, dirs in sorted(sources.items()):
        found_any = False
        missing: list[str] = []
        for rel in dirs:
            directory = os.path.join(base, rel)
            if not os.path.isdir(directory):
                missing.append(rel)
                continue
            try:
                names = sorted(os.listdir(directory))
            except OSError as exc:
                result.failures.append(f"{series}/{rel}: unreadable: {exc}")
                continue
            for name in names:
                path = os.path.join(directory, name)
                if not os.path.isfile(path):
                    continue
                if os.path.splitext(name)[1].lower() not in (".md", ".html"):
                    continue
                found_any = True
                text = _read_text_file(path)
                if not text:
                    continue
                relpath = os.path.relpath(path, base)
                for passage in _split_passages(text)[:SERIES_SEEDS_PER_FILE]:
                    lowered = passage.lower()
                    if lowered.startswith(CHROME_PREFIXES):
                        continue
                    result.seeds.append(_series_seed(series, relpath, passage))
                    if len(result.seeds) >= SERIES_SEEDS_CAP:
                        break
                if len(result.seeds) >= SERIES_SEEDS_CAP:
                    break
            if len(result.seeds) >= SERIES_SEEDS_CAP:
                break
        if not found_any:
            if missing:
                result.empty[series] = (
                    "no readable series files in this checkout "
                    f"(missing: {', '.join(missing)})"
                )
            else:
                result.empty[series] = "no readable series files in this checkout"
    result.yielded = len(result.seeds)
    return result


# --- estate -----------------------------------------------------------------


def _estate_seed(relpath: str, passage: str) -> GroundedSeed:
    excerpt = _excerpt(passage)
    fingerprint, digest = _fingerprint("estate", relpath, excerpt)
    text = "\n".join(
        [
            f"[{relpath}]",
            excerpt,
            "What claim or question here is still open, and what would settle it?",
        ]
    )[:SEED_TEXT_CHARS]
    return GroundedSeed(
        text=text,
        kind="estate",
        path=relpath,
        excerpt=excerpt,
        sha256=digest,
        fingerprint=fingerprint,
    )


def harvest_estate(root: str | None = None) -> HarvestResult:
    """Read markdown across the estate: docs, roadmaps, READMEs.

    Bounded so a harvest takes seconds: the walk is capped by file count
    and a time budget, files over ~200KB are skipped, and only the most
    recently modified files are read — so new docs surface first. Skips
    .git, node_modules, __pycache__, .venv, secrets, and anything under
    secrets/.
    """
    base = root or estate.ESTATE_ROOT
    result = HarvestResult()
    deadline = time.monotonic() + ESTATE_WALK_BUDGET_S
    found: list[tuple[float, str]] = []
    scanned = 0
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = sorted(d for d in dirnames if d not in SKIP_DIRS and not d.startswith("."))
        if time.monotonic() > deadline or scanned >= ESTATE_FILES_SCANNED_CAP:
            result.failures.append(
                f"estate walk capped at {scanned} files scanned "
                f"({ESTATE_WALK_BUDGET_S:.0f}s budget)"
            )
            break
        for name in sorted(filenames):
            if not name.endswith(".md"):
                continue
            full = os.path.join(dirpath, name)
            rel = os.path.relpath(full, base)
            parts = rel.split(os.sep)
            if not (
                parts[0] in ("docs", "roadmaps") or name.lower() == "readme.md"
            ):
                continue
            scanned += 1
            try:
                found.append((os.path.getmtime(full), full))
            except OSError:
                continue
    if not found:
        result.empty["estate"] = "no markdown found under docs/, roadmaps/, or READMEs"
        return result
    # Recently modified first, so new docs surface; then read only the head.
    found.sort(key=lambda item: (-item[0], item[1]))
    skipped_oversize = 0
    for _, full in found[:ESTATE_FILES_READ_CAP]:
        try:
            if os.path.getsize(full) > MAX_FILE_BYTES:
                skipped_oversize += 1
                continue
        except OSError:
            continue
        text = _read_text_file(full)
        if not text:
            continue
        relpath = os.path.relpath(full, base)
        for passage in _split_passages(text)[:2]:
            result.seeds.append(_estate_seed(relpath, passage))
            if len(result.seeds) >= ESTATE_SEEDS_CAP:
                break
        if len(result.seeds) >= ESTATE_SEEDS_CAP:
            break
    if skipped_oversize:
        result.failures.append(f"{skipped_oversize} file(s) over the {MAX_FILE_BYTES}-byte cap, skipped")
    result.yielded = len(result.seeds)
    return result


# --- github neighbors -------------------------------------------------------

#: Public repos only. Private repos are never attempted: GitHub does not
#: grant access to private repos the owner does not hold, and this build
#: does not ask.
GITHUB_CACHE_TTL_S = 24 * 3600
GITHUB_FILES_PER_REPO = 3
GITHUB_SEEDS_PER_REPO = 6
GITHUB_TIMEOUT_S = 30


def load_neighbors(path: str | None = None) -> list[dict[str, Any]]:
    """The public neighbor list, parsed from neighbors.json next to this file."""
    here = os.path.dirname(os.path.abspath(__file__))
    target = path or os.path.join(here, "neighbors.json")
    try:
        with open(target, encoding="utf-8") as handle:
            data = json.load(handle)
    except (OSError, ValueError):
        return []
    entries = data.get("neighbors") if isinstance(data, dict) else None
    if not isinstance(entries, list):
        return []
    out: list[dict[str, Any]] = []
    for entry in entries:
        if not isinstance(entry, dict):
            continue
        owner, repo = str(entry.get("owner") or ""), str(entry.get("repo") or "")
        if owner and repo:
            out.append(
                {
                    "owner": owner,
                    "repo": repo,
                    "description": str(entry.get("description") or ""),
                }
            )
    return out


def _github_api_base() -> str:
    """Overridable for tests: a local fixture server instead of api.github.com."""
    return os.environ.get("MEM20DREAM_GITHUB_API_BASE") or "https://api.github.com"


def _rate_limit_remaining(headers: dict[str, str]) -> int | None:
    for key, value in headers.items():
        if key.lower() == "x-ratelimit-remaining":
            try:
                return int(value)
            except (TypeError, ValueError):
                return None
    return None


def _github_get(path: str) -> tuple[int, dict[str, str], Any]:
    """GET one GitHub API path. Returns (status, headers, parsed JSON).

    Prefers ``gh api`` (authenticated as bythewayz66-glitch, 5,000 req/hr)
    when no API-base override is set; falls back to unauthenticated
    api.github.com when gh is missing or its invocation fails. An HTTP
    status from gh is used as-is — a 403 is a real answer, not a reason to
    silently downgrade to the 60/hr unauthenticated quota.
    """
    if os.environ.get("MEM20DREAM_GITHUB_API_BASE"):
        return _github_get_urllib(path)
    try:
        proc = subprocess.run(
            ["gh", "api", "--include", path.lstrip("/")],
            capture_output=True,
            text=True,
            timeout=GITHUB_TIMEOUT_S,
        )
    except (OSError, subprocess.TimeoutExpired):
        return _github_get_urllib(path)
    if proc.returncode != 0:
        # gh itself failed (bad path, auth problem at the CLI level): the
        # unauthenticated endpoint is still a legitimate read for public
        # repos, so try it rather than failing the harvest outright.
        return _github_get_urllib(path)
    raw = proc.stdout
    head, _, body = raw.partition("\r\n\r\n")
    if not body:
        head, _, body = raw.partition("\n\n")
    headers: dict[str, str] = {}
    for line in head.splitlines()[1:]:
        if ":" in line:
            key, value = line.split(":", 1)
            headers[key.strip()] = value.strip()
    status = 0
    first = head.splitlines()[0] if head.splitlines() else ""
    match = re.search(r"HTTP/\S+\s+(\d{3})", first)
    if match:
        status = int(match.group(1))
    try:
        data = json.loads(body) if body.strip() else None
    except ValueError:
        data = None
    return status, headers, data


def _github_get_urllib(path: str) -> tuple[int, dict[str, str], Any]:
    url = _github_api_base().rstrip("/") + "/" + path.lstrip("/")
    request = urllib.request.Request(
        url,
        headers={
            "Accept": "application/vnd.github+json",
            "User-Agent": "mem20dreamz-grounded-harvester",
        },
        method="GET",
    )
    try:
        with urllib.request.urlopen(request, timeout=GITHUB_TIMEOUT_S) as response:
            return (
                response.status,
                dict(response.headers.items()),
                json.loads(response.read() or b"null"),
            )
    except urllib.error.HTTPError as exc:
        try:
            payload = json.loads(exc.read() or b"null")
        except ValueError:
            payload = None
        return exc.code, dict(exc.headers.items()), payload
    except (urllib.error.URLError, TimeoutError, OSError) as exc:
        raise GitHubUnavailable(f"github request failed: {type(exc).__name__}: {exc}") from exc


def _github_seed(repo: str, path: str, passage: str) -> GroundedSeed:
    excerpt = _excerpt(passage)
    fingerprint, digest = _fingerprint("github", f"{repo}:{path}", excerpt)
    text = "\n".join(
        [
            f"[{repo} — {path}]",
            excerpt,
            "What does this project do that mem20 does not, and what would it look like here?",
        ]
    )[:SEED_TEXT_CHARS]
    return GroundedSeed(
        text=text,
        kind="github",
        path=path,
        repo=repo,
        excerpt=excerpt,
        sha256=digest,
        fingerprint=fingerprint,
    )


def harvest_github(
    state: dict[str, Any],
    neighbors: list[dict[str, Any]] | None = None,
) -> HarvestResult:
    """Read one neighbor repo's markdown via the GitHub API.

    One repo per harvest (round-robin pointer in state), file list cached
    ~24h so an hourly turn does not re-list every repo, at most three files
    read. Respects rate limits: a 403 with X-RateLimit-Remaining 0 is an
    honest skip, logged, never a faked harvest. Public repos only.
    """
    result = HarvestResult()
    pool = neighbors if neighbors is not None else load_neighbors()
    if not pool:
        result.failures.append("no neighbor repos configured")
        return result
    index = int(state.get("grounded_github_repo_index", 0)) % len(pool)
    state["grounded_github_repo_index"] = index + 1
    entry = pool[index]
    key = f"{entry['owner']}/{entry['repo']}"
    now = time.time()
    cache = state.setdefault("grounded_github_cache", {})
    cached = cache.get(key) if isinstance(cache, dict) else None
    files: list[str] | None = None
    if isinstance(cached, dict) and now - float(cached.get("at", 0)) < GITHUB_CACHE_TTL_S:
        files = [str(p) for p in cached.get("files", []) if isinstance(p, str)]
    if files is None:
        try:
            status, headers, data = _github_get(
                f"/repos/{entry['owner']}/{entry['repo']}/git/trees/HEAD?recursive=1"
            )
        except GitHubUnavailable as exc:
            result.failures.append(f"{key}: {exc}")
            return result
        remaining = _rate_limit_remaining(headers)
        if status == 403 and remaining == 0:
            result.failures.append(f"{key}: rate limited (X-RateLimit-Remaining 0); skipping")
            return result
        if status == 404:
            result.failures.append(f"{key}: not found (404)")
            return result
        if status != 200 or not isinstance(data, dict):
            result.failures.append(f"{key}: unexpected GitHub status {status}")
            return result
        tree = data.get("tree") or []
        files = sorted(
            str(item.get("path") or "")
            for item in tree
            if isinstance(item, dict)
            and str(item.get("type") or "") == "blob"
            and str(item.get("path") or "").endswith(".md")
        )[:200]
        cache[key] = {"at": now, "files": files}
    if not files:
        result.empty["github"] = f"{key} has no markdown files"
        return result
    chosen = [p for p in files if p.lower() == "readme.md"][:1]
    chosen += [p for p in files if p not in chosen][: GITHUB_FILES_PER_REPO - len(chosen)]
    for path in chosen:
        try:
            status, headers, data = _github_get(
                f"/repos/{entry['owner']}/{entry['repo']}/contents/{urllib.parse.quote(path)}"
            )
        except GitHubUnavailable as exc:
            result.failures.append(f"{key}/{path}: {exc}")
            continue
        remaining = _rate_limit_remaining(headers)
        if status == 403 and remaining == 0:
            result.failures.append(f"{key}: rate limited while fetching contents; skipping")
            return result
        if status != 200 or not isinstance(data, dict):
            result.failures.append(f"{key}/{path}: unexpected GitHub status {status}")
            continue
        content = str(data.get("content") or "")
        try:
            raw = base64.b64decode(content, validate=False).decode("utf-8", errors="replace")
        except Exception:  # noqa: BLE001 - a bad blob yields no seeds, not a crash
            continue
        if len(raw) > MAX_FILE_BYTES:
            continue
        for passage in _split_passages(raw)[:2]:
            result.seeds.append(_github_seed(key, path, passage))
            if len(result.seeds) >= GITHUB_SEEDS_PER_REPO:
                break
        if len(result.seeds) >= GITHUB_SEEDS_PER_REPO:
            break
    result.yielded = len(result.seeds)
    return result


# --- agensi: public marketplace pages ---------------------------------------

#: The public marketplace, read over plain HTTPS with no auth, no helper,
#: no OAuth. Verified live Dec 2, 2026: the pages load without any sign-in.
#: Listings only — titles, creators, prices, descriptions, uses, ratings.
#: The harvester only ever requests marketplace listing/category pages; it
#: never requests a skill body (SKILL.md contents load through the paid MCP
#: connection on use), a buy flow, or a checkout. Pulling full paid contents
#: without a purchase would be circumventing payment, so the URL allowlist
#: below refuses those paths by construction.
AGENSI_MARKETPLACE = os.environ.get("MEM20DREAM_AGENSI_MARKETPLACE") or "openclaw-marketplace"
AGENSI_CACHE_TTL_S = 24 * 3600
AGENSI_RETRY_AFTER_S = 3600
AGENSI_FETCH_TIMEOUT_S = 15
AGENSI_USER_AGENT = "mem20dreamz-grounded-harvester"
AGENSI_MAX_SKILLS_CACHED = 60


def _agensi_base() -> str:
    return os.environ.get("MEM20DREAM_AGENSI_BASE") or "https://www.agensi.io"


def _agensi_allowed_url(url: str) -> bool:
    """The listings-only boundary, enforced before any request is made.

    Allowed: the marketplace home page and category pages under it. Refused:
    skill detail pages (/skills/...), skill bodies, buy/checkout flows, and
    anything off the marketplace host.
    """
    try:
        parsed = urllib.parse.urlparse(url)
    except ValueError:
        return False
    base = urllib.parse.urlparse(_agensi_base())
    if parsed.scheme != base.scheme or parsed.netloc != base.netloc:
        return False
    path = parsed.path.rstrip("/") or "/"
    home = f"/{AGENSI_MARKETPLACE}"
    if path == home:
        return True
    if not path.startswith(home + "/"):
        return False
    rest = path[len(home) + 1 :]
    if not rest or "/" in rest or rest in ("all-skills",):
        return False
    if not re.fullmatch(r"[a-z0-9-]+", rest):
        return False
    lowered = url.lower()
    if any(token in lowered for token in ("/skills/", "skill.md", "buy", "checkout", "purchase", "cart")):
        return False
    return True


def _agensi_fetch(url: str) -> str:
    """One polite GET of a marketplace page. Raises AgensiUnavailable."""
    if not _agensi_allowed_url(url):
        raise AgensiUnavailable(f"refused non-listing URL: {url[:120]}")
    request = urllib.request.Request(
        url, headers={"User-Agent": AGENSI_USER_AGENT}, method="GET"
    )
    try:
        with urllib.request.urlopen(request, timeout=AGENSI_FETCH_TIMEOUT_S) as response:
            if response.status != 200:
                raise AgensiUnavailable(f"marketplace returned HTTP {response.status}")
            return response.read().decode("utf-8", errors="replace")
    except urllib.error.HTTPError as exc:
        raise AgensiUnavailable(
            f"marketplace returned HTTP {exc.code}; backing off, not retrying"
        ) from exc
    except (urllib.error.URLError, TimeoutError, OSError) as exc:
        raise AgensiUnavailable(f"marketplace unreachable: {type(exc).__name__}: {exc}") from exc


class _AgensiListingParser(HTMLParser):
    """Skill cards from a marketplace page's server-rendered HTML.

    Each card is an <article> holding: a link to /skills/<slug>, an <h3>
    title, a byline link to /creators/<name>, a price span ($N.NN or Free),
    a line-clamped description paragraph, a uses span (title="N uses") and
    a rating span (title="X from N reviews"). A card without a title and a
    listing URL is not a listing and is dropped.
    """

    def __init__(self, page_url: str, category: str) -> None:
        super().__init__(convert_charrefs=True)
        self.page_url = page_url
        self.category = category
        self.listings: list[dict[str, Any]] = []
        self._card: dict[str, Any] | None = None
        self._field: str | None = None
        self._buf: list[str] = []

    def handle_starttag(self, tag: str, attrs: list[tuple[str, str | None]]) -> None:
        attrs_d = dict(attrs)
        if tag == "article":
            self._card = {
                "title": "",
                "creator": "",
                "price": "",
                "description": "",
                "uses": 0,
                "rating": "",
                "reviews": 0,
                "url": "",
                "category": self.category,
            }
            return
        if self._card is None:
            return
        if tag == "a":
            href = attrs_d.get("href") or ""
            if href.startswith("/skills/") and not self._card["url"]:
                self._card["url"] = href
            elif href.startswith("/creators/") and not self._card["creator"]:
                self._field = "creator"
                self._buf = []
        elif tag == "h3":
            self._field = "title"
            self._buf = []
        elif tag == "p" and "line-clamp-2" in (attrs_d.get("class") or ""):
            self._field = "description"
            self._buf = []
        elif tag == "span":
            title = attrs_d.get("title") or ""
            uses = re.fullmatch(r"(\d+) uses", title)
            if uses:
                self._card["uses"] = int(uses.group(1))
                return
            rating = re.fullmatch(r"([\d.]+) from (\d+) reviews", title)
            if rating:
                self._card["rating"] = rating.group(1)
                self._card["reviews"] = int(rating.group(2))
                return
            self._field = "price"
            self._buf = []

    def handle_endtag(self, tag: str) -> None:
        if tag == "article":
            if self._card and self._card["title"] and self._card["url"]:
                self.listings.append(self._card)
            self._card = None
            self._field = None
            return
        if self._card is None or self._field is None:
            return
        if tag in ("h3", "p", "span", "a"):
            text = _normalize(" ".join(self._buf))
            if self._field == "price":
                if re.fullmatch(r"\$\d+(\.\d{1,2})?|Free", text):
                    self._card["price"] = text
            elif text:
                self._card[self._field] = text
            self._field = None
            self._buf = []

    def handle_data(self, data: str) -> None:
        if self._card is not None and self._field is not None:
            stripped = data.strip()
            if stripped:
                self._buf.append(stripped)


def parse_agensi_listings(html_text: str, page_url: str, category: str) -> list[dict[str, Any]]:
    """Parse skill listings out of one marketplace page's HTML."""
    parser = _AgensiListingParser(page_url, category)
    try:
        parser.feed(html_text)
    except Exception:  # noqa: BLE001 - a malformed page yields no listings, not a crash
        return []
    return parser.listings


def parse_agensi_category_links(html_text: str) -> list[str]:
    """Category page slugs discovered from the marketplace home page.

    Categories are read off the page itself, never hardcoded: the page
    states its own inventory, and hardcoding a count or a slug list would
    go stale the moment the marketplace changes.
    """
    found: list[str] = []
    for match in re.finditer(
        rf'href="/{re.escape(AGENSI_MARKETPLACE)}/([a-z0-9-]+)"', html_text
    ):
        slug = match.group(1)
        if slug != "all-skills" and slug not in found:
            found.append(slug)
    return found


def _agensi_seed(listing: dict[str, Any]) -> GroundedSeed:
    title = str(listing.get("title") or "")
    creator = str(listing.get("creator") or "")
    price = str(listing.get("price") or "")
    category = str(listing.get("category") or "")
    description = str(listing.get("description") or "")
    rating = str(listing.get("rating") or "")
    reviews = int(listing.get("reviews") or 0)
    uses = int(listing.get("uses") or 0)
    url = _agensi_base().rstrip("/") + str(listing.get("url") or "")
    excerpt = _excerpt(description) if description else _excerpt(title)
    fingerprint, digest = _fingerprint("agensi", str(listing.get("url") or title), excerpt)
    head = f"[Agensi — {category}] {title} by {creator or 'unknown creator'}"
    details = ", ".join(
        part
        for part in (
            price,
            f"★{rating} from {reviews} reviews" if rating else "",
            f"{uses} uses" if uses else "",
        )
        if part
    )
    lines = [head]
    if details:
        lines.append(details)
    lines.append(excerpt)
    lines.append("What would a method like this let mem20 do that it cannot do today?")
    text = "\n".join(lines)[:SEED_TEXT_CHARS]
    seed = GroundedSeed(
        text=text,
        kind="agensi",
        path=url,
        excerpt=excerpt,
        sha256=digest,
        fingerprint=fingerprint,
    )
    return seed


def harvest_agensi(state: dict[str, Any]) -> HarvestResult:
    """Read public Agensi marketplace listings: ideas only, never purchases.

    At most ONE fetch per turn: the next due page in rotation (the
    marketplace home first, then category pages discovered from it), each
    page at most once per ~24h, with an hour's backoff after a failure.
    Repeat turns reuse the ~24h cache with zero fetches. A failed fetch is
    logged in stats and the source is skipped for that turn — a 429 or a
    block never fails a dream run, and the harvester never hammers the site
    or fakes listings. No auth, no helper, no sign-in: the marketplace is
    publicly browsable.
    """
    result = HarvestResult()
    now = time.time()
    cache = state.setdefault("grounded_agensi_cache", {})
    if not isinstance(cache, dict):
        cache = state["grounded_agensi_cache"] = {}
    skills = cache.setdefault("skills", [])
    pages = cache.setdefault("pages", {})
    if not isinstance(skills, list) or not isinstance(pages, dict):
        skills = cache["skills"] = []
        pages = cache["pages"] = {}
    log = state.setdefault("grounded_agensi_fetch_log", [])
    if not isinstance(log, list):
        log = state["grounded_agensi_fetch_log"] = []

    base = _agensi_base().rstrip("/")
    home = f"{base}/{AGENSI_MARKETPLACE}"
    categories = [str(c) for c in cache.get("categories", []) if isinstance(c, str)]
    rotation = [home] + [f"{base}/{AGENSI_MARKETPLACE}/{slug}" for slug in categories]
    pointer = int(state.get("grounded_agensi_page_index", 0))

    due_url: str | None = None
    for offset in range(len(rotation)):
        url = rotation[(pointer + offset) % len(rotation)]
        record = pages.get(url)
        if not isinstance(record, dict):
            due_url = url
            break
        last_ok = float(record.get("at", 0))
        last_fail = float(record.get("failed_at", 0))
        if now - last_ok >= AGENSI_CACHE_TTL_S and now - last_fail >= AGENSI_RETRY_AFTER_S:
            due_url = url
            break
    if due_url is not None:
        state["grounded_agensi_page_index"] = (rotation.index(due_url) + 1) % len(rotation)
        category = "popular" if due_url == home else due_url.rsplit("/", 1)[-1]
        try:
            html_text = _agensi_fetch(due_url)
        except AgensiUnavailable as exc:
            pages.setdefault(due_url, {})["failed_at"] = now
            failures = pages[due_url].get("failures", 0)
            pages[due_url]["failures"] = int(failures) + 1
            log.append({"at": now, "url": due_url, "status": "failed", "reason": str(exc)[:200]})
            del log[: -20]
            result.failures.append(f"agensi: {exc}")
            return result
        listings = parse_agensi_listings(html_text, due_url, category)
        if due_url == home:
            discovered = parse_agensi_category_links(html_text)
            if discovered:
                cache["categories"] = discovered
        seen = {str(s.get("url") or s.get("title")) for s in skills if isinstance(s, dict)}
        added = 0
        for listing in listings:
            key = listing["url"] or listing["title"]
            if key in seen:
                continue
            seen.add(key)
            skills.append(listing)
            added += 1
        if len(skills) > AGENSI_MAX_SKILLS_CACHED:
            del skills[: len(skills) - AGENSI_MAX_SKILLS_CACHED]
        pages[due_url] = {"at": now, "count": len(listings), "added": added}
        log.append(
            {"at": now, "url": due_url, "status": "ok", "listings": len(listings)}
        )
        del log[: -20]
        if not listings and not skills:
            result.empty["agensi"] = f"marketplace page {due_url} parsed to zero listings"
            return result
    for skill in skills:
        if not isinstance(skill, dict) or not skill.get("title"):
            continue
        result.seeds.append(_agensi_seed(skill))
    result.yielded = len(result.seeds)
    return result


# --- pool -------------------------------------------------------------------


class GroundedPool:
    """The four families as one pool, with rotation, dedup, and a ledger.

    The pool owns no persistence of its own: the caller's idle state dict is
    mutated in place (issued fingerprints, rotation pointer, harvest
    caches), and the caller saves it. A preview therefore works on a copy
    of the state and consumes nothing.
    """

    def __init__(
        self,
        state: dict[str, Any],
        root: str | None = None,
        neighbors: list[dict[str, Any]] | None = None,
    ) -> None:
        self.state = state
        self.root = root or estate.ESTATE_ROOT
        self.neighbors = neighbors
        self._harvested: dict[str, HarvestResult] = {}

    # --- harvesting ---------------------------------------------------------

    def harvest(self, family: str) -> HarvestResult:
        """Harvest one family, memoized for the life of this pool object."""
        if family in self._harvested:
            return self._harvested[family]
        if family == "series":
            result = harvest_series(self.root)
        elif family == "estate":
            result = harvest_estate(self.root)
        elif family == "github":
            result = harvest_github(self.state, self.neighbors)
        elif family == "agensi":
            result = harvest_agensi(self.state)
        else:
            raise ValueError(f"unknown grounded family: {family!r}")
        self._harvested[family] = result
        self.state.setdefault("grounded_last_harvest", {})[family] = {
            "at": time.time(),
            "yielded": result.yielded,
            "failures": result.failures,
            "empty": result.empty,
        }
        return result

    def harvest_all(self) -> dict[str, HarvestResult]:
        return {family: self.harvest(family) for family in ("series", "estate", "github", "agensi")}

    # --- drawing ------------------------------------------------------------

    def _issued(self) -> set[str]:
        return set(self.state.get("grounded_issued") or [])

    def _unissued(self, family: str) -> list[GroundedSeed]:
        issued = self._issued()
        return [s for s in self.harvest(family).seeds if s.fingerprint not in issued]

    def _pick(self, consume: bool) -> tuple[GroundedSeed, dict[str, Any]] | None:
        """Walk the rotation from the persisted pointer.

        Returns None when no family has an unissued seed. ``consume``
        marks the fingerprint issued and advances the pointer; a preview
        does neither.
        """
        pointer = int(self.state.get("grounded_rotation", 0)) % len(ROTATION)
        for offset in range(len(ROTATION)):
            family = ROTATION[(pointer + offset) % len(ROTATION)]
            unissued = self._unissued(family)
            if not unissued:
                continue
            seed = unissued[0]
            if consume:
                issued = self._issued()
                issued.add(seed.fingerprint)
                self.state["grounded_issued"] = sorted(issued)
                self.state["grounded_rotation"] = (pointer + offset + 1) % len(ROTATION)
            return seed, seed.seed_source()
        return None

    def draw(self) -> tuple[str, dict[str, Any]]:
        """Draw the next grounded seed, marking it issued.

        Raises NoGroundedSeeds when every family yielded zero seeds (the
        caller falls back to the random cue generator), and SeedExhausted
        when the families yielded seeds but every one has already been
        issued (the caller must not silently repeat one).
        """
        picked = self._pick(consume=True)
        if picked is not None:
            seed, source = picked
            return seed.text, source
        total_yielded = sum(self.harvest(f).yielded for f in ("series", "estate", "github", "agensi"))
        if total_yielded == 0:
            empties = {
                f: self.harvest(f).empty for f in ("series", "estate", "github", "agensi")
            }
            failures = [
                f"{f}: {'; '.join(self.harvest(f).failures)}"
                for f in ("series", "estate", "github", "agensi")
                if self.harvest(f).failures
            ]
            detail = "; ".join(
                [f"empty={empties}"] + failures
            )
            raise NoGroundedSeeds(
                "all four grounded sources yielded zero seeds; " + detail[:400]
            )
        raise seeds.SeedExhausted(
            "every grounded seed has already been issued; "
            "add new series material, docs, neighbors, or marketplace "
            "listings rather than repeating one"
        )

    def peek(self) -> tuple[str, dict[str, Any]] | None:
        """The next grounded seed without consuming it (preview)."""
        picked = self._pick(consume=False)
        if picked is None:
            return None
        seed, source = picked
        return seed.text, source

    # --- stats --------------------------------------------------------------

    def stats(self) -> dict[str, Any]:
        """Per-source pool stats: available/issued, last harvest, failures, empties."""
        harvested = self.harvest_all()
        issued = self._issued()
        per_family: dict[str, Any] = {}
        for family, result in harvested.items():
            available = [s for s in result.seeds if s.fingerprint not in issued]
            last = (self.state.get("grounded_last_harvest") or {}).get(family, {})
            per_family[family] = {
                "available": len(available),
                "yielded": result.yielded,
                "issued_total": len(issued),
                "last_harvest": last.get("at"),
                "failures": result.failures,
                "empty": result.empty,
            }
        per_family["github"]["repo_index"] = int(
            self.state.get("grounded_github_repo_index", 0)
        )
        per_family["github"]["neighbors"] = len(
            self.neighbors if self.neighbors is not None else load_neighbors()
        )
        per_family["agensi"]["cached_skills"] = len(
            (self.state.get("grounded_agensi_cache") or {}).get("skills", [])
        )
        per_family["agensi"]["fetch_log"] = list(
            self.state.get("grounded_agensi_fetch_log", [])
        )[-5:]
        return {
            "families": per_family,
            "rotation": ROTATION,
            "rotation_pointer": int(self.state.get("grounded_rotation", 0)) % len(ROTATION),
            "issued_total": len(issued),
            "random_fallback_count": int(self.state.get("random_fallback_count", 0)),
            "random_fallbacks": list(self.state.get("random_fallbacks", []))[-5:],
        }


def next_grounded_seed(
    state: dict[str, Any],
    root: str | None = None,
    neighbors: list[dict[str, Any]] | None = None,
) -> tuple[str, dict[str, Any]]:
    """Draw one grounded seed from the pool, updating the state ledger."""
    return GroundedPool(state, root=root, neighbors=neighbors).draw()


def peek_grounded_seed(
    state: dict[str, Any],
    root: str | None = None,
    neighbors: list[dict[str, Any]] | None = None,
) -> tuple[str, dict[str, Any]] | None:
    """Preview the next grounded seed without consuming it or mutating state."""
    return GroundedPool(copy.deepcopy(state), root=root, neighbors=neighbors).peek()


def grounded_stats(
    state: dict[str, Any],
    root: str | None = None,
    neighbors: list[dict[str, Any]] | None = None,
) -> dict[str, Any]:
    """Pool stats without consuming anything or mutating state."""
    return GroundedPool(copy.deepcopy(state), root=root, neighbors=neighbors).stats()
