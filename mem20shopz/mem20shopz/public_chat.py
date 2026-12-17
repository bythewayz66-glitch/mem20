"""Public chat for the shops and docs: ask mem20 about the product.

A customer on shop.mem20.com, store.mem20.com or docs.mem20.com types a
question and mem20 answers about the product - sales and support, nothing
else. This endpoint is public: no login, no account, no actions. It can
take no actions at all (no purchases, no account changes, no deploys) and
it can never see anything private: its system prompt and its retrieval
source are public-only by construction. The only knowledge it has is the
live catalog (the source of truth for prices) and the public docs content
(docs/product/content.py CONTENT). It never imports the memory engine, never reads the
store, and never stores a conversation.

Honesty rules, enforced in the prompt and in the fallback: it answers
only from the provided product information, says when it does not know,
and never invents a price or a feature. When the live answerer is
unavailable - or the global spend guard trips - it degrades to docs-only
answers built from the same catalog and docs text, and says so.

Spend and abuse guards (a public LLM endpoint is designed like one):
per-IP 5 requests/minute and 30/hour, a global 300/hour cap, at most 6
history messages and 600 output tokens per call, and a 60s overall
deadline on the LLM call. The model chain is the default keyless one
(Pollinations free, then local Ollama), so a public question costs
nothing unless a keyed fallback is configured in the estate - and then
only the free tiers the estate already holds.
"""

from __future__ import annotations

import re
import threading
import time
from collections import deque
from typing import Any

#: Abuse guards. Per-IP: 5/minute burst, 30/hour. Global: 300/hour across
#: all callers - tripping it degrades to docs-only, it never opens a bill.
RATE_PER_MINUTE = 5
RATE_PER_HOUR = 30
GLOBAL_PER_HOUR = 300

#: The call itself: 600 output tokens, 60s overall deadline, 30s per attempt.
CHAT_MAX_TOKENS = 600
CHAT_OVERALL_TIMEOUT_S = 60.0
CHAT_ATTEMPT_TIMEOUT_S = 30.0

#: Input bounds: a question over 1000 chars is refused, not truncated.
MAX_MESSAGE_CHARS = 1000
MAX_HISTORY_MESSAGES = 6

#: Origins allowed to call this endpoint cross-origin (the docs site is
#: static, so it calls the shop's endpoint). Same-origin calls need no
#: CORS, but the shop and store origins are listed so their fetch Origin
#: headers are answered the same way.
ALLOWED_ORIGINS = frozenset(
    {
        "https://shop.mem20.com",
        "https://store.mem20.com",
        "https://docs.mem20.com",
        "https://mem20.com",
        "https://www.mem20.com",
    }
)

#: Words too common to match on. Retrieval is plain token overlap over the
#: catalog and docs text - small, honest, and inspectable.
_STOPWORDS = frozenset(
    "a an the and or of to in on for with is are was were be been it its this that "
    "what how why when where which who do does did can could should would will "
    "i you we they he she me my your our their his her them us me-myself".split()
)
_TOKEN_RE = re.compile(r"[a-z0-9]{3,}")

SYSTEM_PROMPT = (
    "You are mem20's shop assistant on mem20's public website. Answer ONLY "
    "from the product information provided below. Prices, tiers and features "
    "come from the catalog in that information - never state a price or a "
    "feature that is not in it. If the answer is not in the information, say "
    "you don't know and point the reader to https://docs.mem20.com. Never "
    "mention internal systems, employees, admin tools, or anything that is "
    "not public. Keep answers short and helpful."
)


class PublicChatError(Exception):
    """A refused question (validation), with a reason the caller can show."""


class PublicChatRateLimited(Exception):
    """A per-IP limit tripped. Carries the seconds until the caller may retry."""

    def __init__(self, retry_after_s: float):
        super().__init__(f"rate limit: try again in {retry_after_s:.0f}s")
        self.retry_after_s = retry_after_s


# --- rate limiting ----------------------------------------------------------
#
# In-memory only, per process. Counters are never persisted and never
# logged: an IP address is only a rate-limit key while the request is
# being served, and the global counter holds no per-caller data at all.


class _RateLimiter:
    def __init__(self) -> None:
        self._lock = threading.Lock()
        self._per_ip: dict[str, deque[float]] = {}
        self._global: deque[float] = deque()

    def check(self, client_ip: str, now: float | None = None) -> bool:
        """Per-IP check. Returns True when the caller may proceed.

        Raises PublicChatRateLimited when the caller's own limit tripped.
        Returns False when the GLOBAL cap tripped - the caller is not
        abusive, the service is busy, so the answer degrades instead of
        refusing.
        """
        now = time.monotonic() if now is None else now
        with self._lock:
            window_hour = now - 3600.0
            while self._global and self._global[0] <= window_hour:
                self._global.popleft()
            if len(self._global) >= GLOBAL_PER_HOUR:
                return False
            stamps = self._per_ip.setdefault(client_ip, deque())
            while stamps and stamps[0] <= window_hour:
                stamps.popleft()
            minute = [s for s in stamps if s > now - 60.0]
            if len(minute) >= RATE_PER_MINUTE:
                raise PublicChatRateLimited(60.0 - (now - minute[0]))
            if len(stamps) >= RATE_PER_HOUR:
                raise PublicChatRateLimited(3600.0 - (now - stamps[0]))
            stamps.append(now)
            self._global.append(now)
            return True


limiter = _RateLimiter()


def client_ip_from_headers(headers: Any, peer: str | None) -> str:
    """The real client IP behind the Cloudflare tunnel.

    CF-Connecting-IP is what Cloudflare sets; X-Forwarded-For is the
    fallback. Without either, every visitor would share the tunnel's own
    address and rate-limit as one caller.
    """
    get = headers.get if hasattr(headers, "get") else lambda k, d="": ""
    cf_ip = (get("cf-connecting-ip", "") or "").strip()
    if cf_ip:
        return cf_ip
    forwarded = (get("x-forwarded-for", "") or "").strip()
    if forwarded:
        return forwarded.split(",")[0].strip()
    return peer or "unknown"


def cors_headers(origin: str) -> dict[str, str]:
    """CORS headers for a cross-origin caller, empty for anyone else."""
    if origin and origin in ALLOWED_ORIGINS:
        return {"Access-Control-Allow-Origin": origin, "Vary": "Origin"}
    return {}


# --- public knowledge -------------------------------------------------------


def _llm_module():
    try:
        import llm as llm_mod
    except ImportError:
        from mem20dreamz import panel as _panel  # noqa: F401 - path side effect

        import llm as llm_mod
    return llm_mod


def _tokens(text: str) -> set[str]:
    return {t for t in _TOKEN_RE.findall(text.lower()) if t not in _STOPWORDS}


def _catalog_lines() -> list[str]:
    """Every sellable fact in this shop's catalog, one line per SKU.

    Prices come from the catalog and nowhere else: an unconfigured SKU
    says "price not set" rather than a guessed figure.
    """
    from . import catalog

    lines: list[str] = []
    for group in catalog.groups():
        for sku in group.get("skus", []):
            features = "; ".join(sku.get("features", []))
            line = (
                f"{sku.get('name', '')} ({sku.get('id', '')}): "
                f"{sku.get('price_label', 'price not set')}. "
                f"{sku.get('description', '')}"
            )
            if features:
                line += f" Features: {features}."
            lines.append(line)
    return lines


def _load_docs_content():
    """Load docs/product/content.py from the estate checkout, or None.

    The product docs live native in docs/product (item 9 inline merge);
    content.py is a plain data module, loaded by path so no package
    install is required. Estate root candidates: MEM20_ESTATE_ROOT,
    then ancestors of this file.
    """
    import importlib.util
    import os
    from pathlib import Path

    roots = []
    env = os.environ.get("MEM20_ESTATE_ROOT")
    if env:
        roots.append(Path(env))
    roots.extend(Path(__file__).resolve().parents)
    for root in roots:
        candidate = root / "docs" / "product" / "content.py"
        if candidate.is_file():
            spec = importlib.util.spec_from_file_location(
                "mem20_docs_product_content", candidate)
            if spec is None or spec.loader is None:
                return None
            module = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(module)
            return module
    return None


def _docs_entries() -> list[dict[str, str]]:
    """The public docs content: one entry per product page.

    Loaded lazily by path: if docs/product/content.py cannot be reached,
    the chat still answers from the catalog and says the docs text is
    unavailable.
    """
    docs_content = _load_docs_content()
    if docs_content is None:
        return []
    entries: list[dict[str, str]] = []
    for slug, body in (getattr(docs_content, "CONTENT", {}) or {}).items():
        text = " ".join(
            " ".join(body.get(section, []) or []) for section in ("how", "use", "limits")
        )
        text = re.sub(r"<[^>]+>", " ", text)
        text = re.sub(r"\s+", " ", text).strip()
        if text:
            entries.append({"slug": slug, "text": text})
    return entries


def _relevant(question: str, limit: int = 3) -> list[dict[str, Any]]:
    """The catalog lines and docs entries that best match the question.

    Plain token overlap: the question's words against each candidate's
    words. No embeddings, no black box - the match is inspectable.
    """
    wanted = _tokens(question)
    if not wanted:
        return []
    scored: list[tuple[int, dict[str, Any]]] = []
    for line in _catalog_lines():
        overlap = len(wanted & _tokens(line))
        if overlap:
            scored.append((overlap, {"kind": "catalog", "text": line}))
    for entry in _docs_entries():
        overlap = len(wanted & _tokens(entry["text"]))
        if overlap:
            scored.append(
                (overlap, {"kind": "docs", "slug": entry["slug"], "text": entry["text"]})
            )
    scored.sort(key=lambda item: item[0], reverse=True)
    return [item[1] for item in scored[:limit]]


def _context_block(matches: list[dict[str, Any]]) -> str:
    lines = [
        "PUBLIC PRODUCT INFORMATION. The catalog lines below are the source "
        "of truth for prices; the docs excerpts are the public product docs."
    ]
    for line in _catalog_lines():
        lines.append(f"- CATALOG: {line}")
    for match in matches:
        if match["kind"] == "docs":
            lines.append(f"- DOCS ({match['slug']}): {match['text'][:1200]}")
    return "\n".join(lines)


def _docs_only_reply(question: str, matches: list[dict[str, Any]]) -> str:
    """An answer built from the catalog and docs text, with no model call.

    Used when the live answerer is unavailable or the global spend guard
    tripped. It can only repeat what the public sources say - which is
    exactly why it can never invent a price.
    """
    if not matches:
        return (
            "I don't know - the docs and catalog don't cover that. Try "
            "https://docs.mem20.com, or browse the catalog on this page."
        )
    parts = ["Here is what the public docs and catalog say:"]
    for match in matches:
        if match["kind"] == "catalog":
            parts.append(f"- {match['text']}")
        else:
            parts.append(f"- From the {match['slug']} docs: {match['text'][:600]}")
    parts.append("Prices above are from the live catalog on this page.")
    return "\n".join(parts)


# --- the answer -------------------------------------------------------------


def answer(
    question: str,
    history: list[dict[str, str]] | None = None,
    client_ip: str = "unknown",
) -> dict[str, Any]:
    """Answer one public question about the product.

    Raises PublicChatError on a refused question and PublicChatRateLimited
    when the caller's own limit tripped. Any other failure degrades to a
    docs-only answer rather than an error page: a customer with a question
    deserves the docs, not a 500.
    """
    text = (question or "").strip()
    if not text:
        raise PublicChatError("a question needs words; an empty question has nothing to answer")
    if len(text) > MAX_MESSAGE_CHARS:
        raise PublicChatError(
            f"the question is {len(text)} characters; keep it to "
            f"{MAX_MESSAGE_CHARS} or fewer"
        )

    clean_history: list[dict[str, str]] = []
    for turn in (history or [])[-MAX_HISTORY_MESSAGES:]:
        role = turn.get("role") if isinstance(turn, dict) else None
        content = turn.get("content") if isinstance(turn, dict) else None
        if role in ("user", "assistant") and isinstance(content, str) and content.strip():
            clean_history.append({"role": role, "content": content.strip()[:MAX_MESSAGE_CHARS]})

    may_use_llm = limiter.check(client_ip)
    matches = _relevant(text)

    if not may_use_llm:
        started = time.monotonic()
        return {
            "reply": _docs_only_reply(text, matches),
            "model": "",
            "provider": "",
            "latency_s": round(time.monotonic() - started, 2),
            "source": "docs-only",
            "note": (
                "the live answerer is paused - the shop has had a lot of "
                "questions this hour - so this answer comes from the docs "
                "and catalog only"
            ),
            "matches": [
                m.get("slug") or m["text"][:80] for m in matches
            ],
        }

    messages: list[dict[str, str]] = [
        {"role": "system", "content": SYSTEM_PROMPT + "\n\n" + _context_block(matches)},
        *clean_history,
        {"role": "user", "content": text},
    ]

    llm_mod = _llm_module()
    started = time.monotonic()
    try:
        reply, provider, model = llm_mod.chat_with_info(
            messages,
            temperature=0.7,
            max_tokens=CHAT_MAX_TOKENS,
            timeout=CHAT_ATTEMPT_TIMEOUT_S,
            overall_timeout=CHAT_OVERALL_TIMEOUT_S,
        )
    except llm_mod.LLMError:
        return {
            "reply": _docs_only_reply(text, matches),
            "model": "",
            "provider": "",
            "latency_s": round(time.monotonic() - started, 2),
            "source": "docs-only",
            "note": (
                "the live answerer is unavailable right now, so this "
                "answer comes from the docs and catalog only"
            ),
            "matches": [
                m.get("slug") or m["text"][:80] for m in matches
            ],
        }
    latency_s = round(time.monotonic() - started, 2)
    if not reply or not reply.strip():
        return {
            "reply": _docs_only_reply(text, matches),
            "model": model,
            "provider": provider,
            "latency_s": latency_s,
            "source": "docs-only",
            "note": "mem20 answered with nothing, so this answer comes from the docs and catalog only",
            "matches": [
                m.get("slug") or m["text"][:80] for m in matches
            ],
        }
    return {
        "reply": reply,
        "model": model,
        "provider": provider,
        "latency_s": latency_s,
        "source": "llm",
        "note": "",
        "matches": [
            m.get("slug") or m["text"][:80] for m in matches
        ],
    }
