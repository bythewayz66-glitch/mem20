#!/usr/bin/env python3
"""
Hermes Agent — first-class tiered memory system.

Design
------
Injected context is tiny and hard-capped (MEMORY.md ~2200 chars, USER.md ~1375
chars). Real knowledge lives in an UNCAPPED deep store so nothing is lost to
compression. An append-only ledger gives you a chronological, tamper-evident
audit trail of every fact learned, decision, and correction.

Tiers
-----
1. INJECTED  : MEMORY.md (my notes) + USER.md (user profile) — lean indexes,
               always in context, hand-maintained to stay under the caps.
2. DEEP STORE: store/entries/<topic>.md — one file per knowledge domain,
               uncapped, full detail, rebuilt from the ledger at any time.
3. LEDGER    : store/ledger.jsonl — append-only event log (the source of
               truth). Every remember() append a line; rebuild() re-derives
               the deep-store index.

4. VECTOR INDEX: store/vector_index.faiss + store/vector_meta.jsonl —
               semantic embeddings for hybrid retrieval (Step 1 feature).

Usage (run from anywhere; paths are derived from this file's location):
    python3 memory.py remember --topic thestack.topology \
        --content "..." [--tags a,b,c] [--priority high]
    python3 memory.py recall [--topic thestack.topology] [--tags cli] [--k 5]
    python3 memory.py recall_semantic --query "find similar concepts" --k 5
    python3 memory.py ledger [--k 20] [--since 2026-08-17]
    python3 memory.py rebuild            # re-derive store/INDEX.md from ledger
    python3 memory.py rebuild_vectors    # rebuild vector index from ledger
    python3 memory.py backup             # timestamped + 7-day rotation + mirror
    python3 memory.py status             # caps, counts, last events
    python3 memory.py prune              # consolidate superseded facts

The module is importable too:
    from memory import remember, recall, recall_semantic
"""
from __future__ import annotations

import ast as _ast

import argparse
import copy
import json
import os
import random
import re
import shutil
import sys
import time
import glob
import re
import hashlib
import math
from datetime import datetime, timezone, timedelta
from dataclasses import dataclass

# The vector half has two independent optional dependencies: a numerical index
# (faiss) and a neural embedder (sentence-transformers). Treating them as a
# single import meant a checkout with faiss installed but no torch/transformers
# lost semantic retrieval entirely, even though a deterministic embedder can
# serve the same interface. They are detected separately now, and the embedder
# used is reported so a caller never mistakes the fallback for the neural model.
try:
    import faiss
except ImportError:  # pragma: no cover - exercised by the no-faiss environment
    faiss = None

try:
    from sentence_transformers import SentenceTransformer
    EMBEDDER_BACKEND = "sentence-transformers"
except ImportError:
    SentenceTransformer = None
    EMBEDDER_BACKEND = "hashing-fallback"

# numpy is used by the BM25 half of recall_hybrid (np.argsort), not only by the
# vector half. Importing it inside the vector try-block above meant that a store
# with rank_bm25 installed but no sentence-transformers/faiss raised NameError
# at np.argsort, which the bare `except Exception: pass` in recall_hybrid
# swallowed -- so hybrid search returned zero hits while reporting itself as
# working. Import it independently.
try:
    import numpy as np
except ImportError:  # pragma: no cover - numpy is a hard dep of rank_bm25
    np = None

# Semantic retrieval needs an index and a numeric stack. The embedder is optional
# because _HashingEmbedder below is a real, deterministic implementation.
VECTOR_AVAILABLE = np is not None and faiss is not None

try:
    from rank_bm25 import BM25Okapi
    BM25_AVAILABLE = True
except ImportError:
    BM25_AVAILABLE = False

try:
    from sentence_transformers import CrossEncoder
    CROSS_ENCODER_AVAILABLE = True
except ImportError:
    CrossEncoder = None
    CROSS_ENCODER_AVAILABLE = False

# Cross-encoder configuration
#
# Reranking is on by default when the dependency is installed, and it is not
# cheap: measured on this host, hybrid retrieval with reranking runs at ~158ms
# p50 against ~15ms for the vector half alone, because every candidate pair goes
# through a second transformer pass. That is a large, silent tax on latency
# paid for a quality gain that is not always wanted.
#
# MEM20_RERANK=0 turns it off without uninstalling anything, so an operator can
# trade quality for latency and measure the difference rather than guess.
USE_CROSS_ENCODER = CROSS_ENCODER_AVAILABLE and \
    os.environ.get("MEM20_RERANK", "1").strip().lower() not in ("0", "false", "no", "off")
CROSS_ENCODER_MODEL = os.environ.get(
    "MEM20_RERANK_MODEL", "cross-encoder/ms-marco-MiniLM-L-6-v2")
_CROSS_ENCODER = None

def _get_cross_encoder():
    """Lazy-load the cross-encoder model."""
    global _CROSS_ENCODER
    if not CROSS_ENCODER_AVAILABLE:
        raise RuntimeError("Cross-encoder dependencies not installed")
    if _CROSS_ENCODER is None:
        _CROSS_ENCODER = CrossEncoder(CROSS_ENCODER_MODEL)
    return _CROSS_ENCODER

HERE = os.path.dirname(os.path.abspath(__file__))

# Data store location. Defaults to a portable, user-local dir so the engine code
# can live anywhere (e.g. inside the repo) while user memory stays in one place.
# Override with MEM20_STORE_PATH (used by the live deployment and tests).
STORE_DIR = os.environ.get("MEM20_STORE_PATH") or os.path.expanduser("~/.mem20/store")
MEM_DIR = os.path.dirname(STORE_DIR)        # parent of the store (holds MEMORY.md/USER.md)
LEDGER = os.path.join(STORE_DIR, "ledger.jsonl")
# Rotation threshold for the live ledger (mem20 #476): past this many lines
# the live file is archived to backups/ledger_<ts>.jsonl. Raised from 2,000
# to 20,000 — and _load_ledger reads the archives too, so rotation can no
# longer make facts unrecallable.
LEDGER_MAX_LINES = 20000
ENTRIES = os.path.join(STORE_DIR, "entries")
INDEX = os.path.join(STORE_DIR, "INDEX.md")
BACKUP_DIR = os.path.join(STORE_DIR, "backups")
VECTOR_INDEX = os.path.join(STORE_DIR, "vector_index.faiss")
VECTOR_META = os.path.join(STORE_DIR, "vector_meta.jsonl")
BM25_INDEX = os.path.join(STORE_DIR, "bm25_index.pkl")
BM25_CORPUS = os.path.join(STORE_DIR, "bm25_corpus.jsonl")
# Entity/edge index, written at remember() time. See _add_to_graph_index and
# _graph_extract_entities for why it cannot be rebuilt on demand from a query.
GRAPH_INDEX = os.path.join(STORE_DIR, "memory_graph.json")

# Step 7.4 — separate partition for SIMULATED / imagined content (never touches the
# grounded ledger or the vector/BM25 indexes), plus its decay window.
SIMULATED_LEDGER = os.path.join(STORE_DIR, "simulated_ledger.jsonl")
SIM_TTL_DAYS = int(os.environ.get("MEM20_SIM_TTL_DAYS", "30"))

# Recall content cap (issue #480): evidence turns average ~1,206 chars, so
# the old 500-char recall truncation cut values mid-number ("$400,000" ->
# "$400,0"). Jesse ordered 500 -> 5000 (dadc399); the cap stays configurable
# via MEM20_RECALL_CONTENT_LIMIT (0 or negative = unlimited) and truncation
# is never silent: results carry content_truncated/content_length so a
# reader can tell a cut fact from a complete one.
RECALL_CONTENT_LIMIT = int(os.environ.get("MEM20_RECALL_CONTENT_LIMIT", "5000"))


def _recall_content_fields(content):
    """Content fields for a recall result, with explicit truncation state."""
    text = content or ""
    limit = RECALL_CONTENT_LIMIT
    if limit and limit > 0 and len(text) > limit:
        return {"content": text[:limit], "content_truncated": True,
                "content_length": len(text)}
    return {"content": text, "content_truncated": False,
            "content_length": len(text)}

# Step 7.4 hardening — external attestation for prediction-error promotions.
# A careless/compromised caller can no longer force promotion with just a boolean
# flag + free-text note. Register a verifier that confirms a real prediction error
# resolved in the simulated fact's favor. If unset, a *structured evidence* payload
# is mandatory instead (see promote_simulated_to_grounded).
PREDICTION_ERROR_VERIFIER = None  # callable(sim_id, resolution_note, evidence) -> bool


def set_prediction_error_verifier(fn) -> None:
    """Register an external attestation hook for prediction-error promotions.

    `fn(sim_id, resolution_note, evidence) -> bool` must return True only when a
    genuine, externally-verifiable prediction error resolved in the fact's favor.
    """
    global PREDICTION_ERROR_VERIFIER
    PREDICTION_ERROR_VERIFIER = fn


# Required keys in the structured evidence payload when no verifier is registered.
_PREDICTION_ERROR_EVIDENCE_REQUIRED = ("prediction_ref", "observed_outcome")
MIRROR_CANDIDATES = [
    os.path.expanduser("~/TheStack/mirror/opt/thestack/memory"),
    "/root/TheStack/mirror/opt/thestack/memory",
]

# Injected-file caps (from config.yaml memory.memory_char_limit / user_char_limit)
MEM_CAP = 2200
USER_CAP = 1375
SUPERSEDED = "[SUPERSEEDED]"


# =============================================================================
# Core Pinned Blocks & Secret Scrubbing (Criterion 4)
# =============================================================================

PINNED_FILE = os.path.join(STORE_DIR, "pinned_blocks.json")
def _not_pure_hex(text: str) -> bool:
    """A 40-char run of hex is overwhelmingly a git SHA-1 or content hash, not a secret."""
    stripped = text.strip()
    if len(stripped) != 40:
        return False
    return not all(c in "0123456789abcdefABCDEF" for c in stripped)


def _not_pure_alpha(text: str) -> bool:
    stripped = text.strip()
    if len(stripped) != 40:
        return False
    return not stripped.isalpha()


def _has_mixed_charset(text: str) -> bool:
    stripped = text.strip()
    return (
        any(c.islower() for c in stripped)
        and any(c.isupper() for c in stripped)
        and any(c.isdigit() for c in stripped)
    )


_PATH_SEGMENT = re.compile(r"^[A-Za-z][A-Za-z0-9_-]*$")


def _looks_like_dir_and_uppercase_file(text: str) -> bool:
    """``lowercase_dir/UPPERCASE_FILE`` is a path, not a secret.

    This box logs file lists constantly, and the 40-character base64 pattern
    accepts ``/`` in its body, so two adjacent path segments are exactly 40
    legal characters and satisfy every other check: not hex, not pure alpha,
    and mixed case once an UPPERCASE filename sits on the right of the slash.
    Redaction was eating real memory.

    Deliberately narrow: it fires only on the lowercase-dir/uppercase-file
    shape that produced the corruption. A base64 key is random, so requiring
    *both* halves to be single-cased would also reject genuine keys, which is
    how an earlier, broader version of this check caused a miss.
    """
    if "/" not in text:
        return False
    left, _, right = text.rpartition("/")
    return bool(left) and bool(right) and left.islower() and right.isupper()


def _digit_count_at_least(text: str, minimum: int = 4) -> bool:
    """Real base64 is uniform over its alphabet, so it carries ~6 digits in 40.

    Identifiers and path segments carry one or two. This is the discriminator
    that separates them without caring about separators at all.
    """
    return sum(1 for c in text if c.isdigit()) >= minimum


def _value_carries_digit(text: str) -> bool:
    """An assignment whose value has no digit is prose, not a credential.

    ``password: rotating MEM20_CONTROL_PASSWORD`` is an instruction to rotate a
    variable, not a password. Requiring a digit keeps ``password = hunter2000``
    and ``api_key: 9f83bd2kQ1`` while dropping the instruction.
    """
    return any(c.isdigit() for c in text)


_TB = r"(?<![A-Za-z0-9+/_-])"
_TA = r"(?![A-Za-z0-9+/_-])"
_TB_ALNUM = r"(?<![A-Za-z0-9])"
_TA_ALNUM = r"(?![A-Za-z0-9])"

SECRET_PATTERNS = [
    (r"sk-ant-" + _TB_ALNUM + r"[A-Za-z0-9_\-]{80,140}" + _TA, "Anthropic API key", "high", None),
    (r"sk-proj-" + _TB_ALNUM + r"[A-Za-z0-9_\-]{40,120}" + _TA, "OpenAI project API key", "high", None),
    (r"sk-" + _TB_ALNUM + r"[A-Za-z0-9]{32,64}" + _TA, "OpenAI-style API key", "high", None),
    (r"ghp_" + _TB_ALNUM + r"[A-Za-z0-9]{36}" + _TA, "GitHub Personal Access Token", "high", None),
    (r"ghs_" + _TB_ALNUM + r"[A-Za-z0-9]{36}" + _TA, "GitHub Secret", "high", None),
    (r"gho_" + _TB_ALNUM + r"[A-Za-z0-9]{36}" + _TA, "GitHub OAuth Token", "high", None),
    (r"github_pat_" + _TB_ALNUM + r"[A-Za-z0-9_]{50,100}" + _TA, "GitHub fine-grained PAT", "high", None),
    (r"xoxb-[0-9]{11}-[0-9]{11}-[A-Za-z0-9]{24}" + _TA, "Slack Bot Token", "high", None),
    (r"xoxp-[0-9]{11}-[0-9]{11}-[A-Za-z0-9]{24}" + _TA, "Slack User Token", "high", None),
    (r"(?<![A-Za-z0-9])AKIA[0-9A-Z]{16}" + _TA, "AWS Access Key ID", "high", None),
    (r"(?<![A-Za-z0-9])AIza[0-9A-Za-z_\-]{35}" + _TA, "Google API Key", "high", None),
    (r"Bearer\s+[A-Za-z0-9\-._~+/]{16,}={0,2}", "Bearer token", "medium", None),
    (
        _TB + r"[A-Za-z0-9+/]{40}" + _TA,
        "AWS Secret Access Key (base64)",
        "low",
        lambda t: _not_pure_hex(t)
        and _not_pure_alpha(t)
        and _has_mixed_charset(t)
        and not _looks_like_dir_and_uppercase_file(t)
        and _digit_count_at_least(t),
    ),
    (r"(?i)\bpassword\s*[=:]\s*[\"']?[^\s\"']{6,}[\"']?", "Password assignment", "low", _value_carries_digit),
    (r"(?i)\bsecret\s*[=:]\s*[\"']?[^\s\"']{6,}[\"']?", "Secret assignment", "low", _value_carries_digit),
    (r"(?i)\bapi[_-]?key\s*[=:]\s*[\"']?[^\s\"']{6,}[\"']?", "API key assignment", "low", _value_carries_digit),
]

_CONFIDENCE_RANK = {"low": 0, "medium": 1, "high": 2}


@dataclass(frozen=True)
class SecretFinding:
    label: str
    confidence: str
    offset: int
    preview: str


def detect_secrets(content: str, min_confidence: str = "low") -> list[SecretFinding]:
    """Detect secrets in content. Pure inspection: never mutates or returns a modified string."""
    floor = _CONFIDENCE_RANK.get(min_confidence, 0)
    seen: set[tuple[int, int]] = set()
    findings: list[SecretFinding] = []
    for pattern, label, confidence, validator in SECRET_PATTERNS:
        if _CONFIDENCE_RANK[confidence] < floor:
            continue
        for match in re.finditer(pattern, content):
            text = match.group(0)
            if validator is not None and not validator(text):
                continue
            span = match.span()
            if span in seen:
                continue
            seen.add(span)
            findings.append(
                SecretFinding(
                    label=label,
                    confidence=confidence,
                    offset=span[0],
                    preview=text[:8] + "..." if len(text) > 8 else "...",
                )
            )
    findings.sort(key=lambda f: f.offset)
    return findings


def redact_secrets(content: str, min_confidence: str = "low") -> tuple[str, list[SecretFinding]]:
    """Return (redacted_copy, findings). For producing safe OUTPUT only.

    Storage paths must use detect_secrets() and keep the caller's original text;
    silently rewriting stored content corrupts real data.
    """
    findings = detect_secrets(content, min_confidence)
    if not findings:
        return content, []
    spans: list[tuple[int, int, str]] = []
    for pattern, label, confidence, validator in SECRET_PATTERNS:
        if _CONFIDENCE_RANK[confidence] < _CONFIDENCE_RANK.get(min_confidence, 0):
            continue
        for match in re.finditer(pattern, content):
            text = match.group(0)
            if validator is not None and not validator(text):
                continue
            spans.append((match.start(), match.end(), f"[REDACTED {label}]"))
    spans.sort(key=lambda s: (s[0], -s[1]))
    merged: list[tuple[int, int, str]] = []
    for start, end, label in spans:
        if merged and start < merged[-1][1]:
            continue
        merged.append((start, end, label))
    out: list[str] = []
    cursor = 0
    for start, end, label in merged:
        out.append(content[cursor:start])
        out.append(label)
        cursor = end
    out.append(content[cursor:])
    return "".join(out), findings


def _load_pinned() -> dict:
    if not os.path.exists(PINNED_FILE):
        return {"blocks": {}, "order": []}
    try:
        with open(PINNED_FILE, "r", encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return {"blocks": {}, "order": []}


def _save_pinned(data: dict) -> None:
    os.makedirs(STORE_DIR, exist_ok=True)
    with open(PINNED_FILE, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)


def _scrub_secrets(content: str) -> tuple[str, list[str]]:
    """Backwards-compatible redaction helper. Returns (redacted_copy, detected_labels).

    Retained for explicit redact-on-output callers (e.g. memory_scan_pii).
    Store paths must NOT use this — they use detect_secrets() and persist the
    caller's original text unchanged.
    """
    redacted, findings = redact_secrets(content)
    return redacted, [f"{f.label}: {f.preview}" for f in findings]


def _detect_only(content: str) -> list[str]:
    """Non-destructive detection for store paths. Returns human-readable labels."""
    findings = detect_secrets(content)
    if not findings:
        return []
    labels: list[str] = []
    for finding in findings:
        entry = f"{finding.label}: {finding.preview} ({finding.confidence})"
        if entry not in labels:
            labels.append(entry)
    return labels


def pin_block(block_id: str, content: str, reason: str = "", actor: str = "agent",
              origin: str = "grounded", store: str = "grounded",
              epistemic_status: str = "user_stated", source: str | None = None) -> dict:
    """Pin a memory block as a core reference (immune to pruning/supersede).

    A pinned block is a grounded retrieval surface: it is injected at session
    start, and because it is immune to pruning and supersede it is never
    corrected in place. It therefore carries the same grounded/simulated
    firewall as the vector, BM25 and graph indexes, and records the provenance
    the audit needs to tell an authored block from a copied one.

    The firewall can only enforce *declared* provenance - no text-level check at
    write time can know that a string came from the simulated partition. The
    complementary half is audit_contamination(), which compares pinned block
    content against the simulated ledger and reports matches non-destructively.
    """
    _assert_grounded({"id": f"pin:{block_id}", "origin": origin, "store": store}, "pinned")

    data = _load_pinned()
    if block_id in data["blocks"]:
        raise ValueError(f"Block {block_id} already pinned")

    data["blocks"][block_id] = {
        "content": content,
        "reason": reason,
        "pinned_ts": _now(),
        "actor": actor,
        "origin": origin,
        "store": store,
        "epistemic_status": epistemic_status,
        "source": source,
        "content_hash": hashlib.md5(content.encode()).hexdigest()[:16],
    }
    data["order"].append(block_id)
    _save_pinned(data)
    return {"block_id": block_id, "pinned": True, "origin": origin,
            "epistemic_status": epistemic_status}


def unpin_block(block_id: str, actor: str = "agent") -> dict:
    """Unpin a previously pinned block."""
    data = _load_pinned()
    if block_id not in data["blocks"]:
        raise ValueError(f"Block {block_id} not found")
    
    del data["blocks"][block_id]
    data["order"] = [b for b in data["order"] if b != block_id]
    _save_pinned(data)
    return {"block_id": block_id, "pinned": False}


def list_pinned_blocks(actor: str = "agent") -> dict:
    """List all pinned blocks."""
    data = _load_pinned()
    return {"pinned_blocks": data["blocks"], "order": data["order"]}


def get_pinned_block(block_id: str, actor: str = "agent") -> dict:
    """Get a specific pinned block."""
    data = _load_pinned()
    if block_id not in data["blocks"]:
        return {"error": f"Block {block_id} not found"}
    return {"block_id": block_id, **data["blocks"][block_id]}


# Vector config
# Vector config
EMBEDDING_MODEL = "sentence-transformers/all-MiniLM-L6-v2"
EMBEDDING_DIM = 384


def _now() -> str:
    return datetime.now(timezone.utc).isoformat()


# How a record's valid_from came to be. The distinction matters to any bi-temporal
# reader: "we learned this now" and "this became true now" are different claims,
# and when a caller supplies no event time the store can only record the second by
# ASSUMPTION. Marking the basis keeps that assumption visible instead of letting an
# inferred timestamp be read later as an authoritative event time.
EVENT_TIME_DECLARED = "declared"
EVENT_TIME_ASSUMED = "assumed_ingestion"
# Sanity bounds for a caller-supplied event time. These reject typos ("2026" instead
# of "2026-10-07") and impossible futures; they do NOT reject old history, because
# remembering something from years ago is legitimate.
EVENT_TIME_MAX_PAST_DAYS = 365 * 50
EVENT_TIME_MAX_FUTURE_SKEW_MINUTES = 5


def _validate_event_date(event_date: str) -> str:
    """Validate a YYYY-MM-DD event date, returning it unchanged.

    Raises ValueError on anything that is not a real calendar date in
    that shape. The event date is metadata (which day the fact is about);
    the bi-temporal axis still lives on valid_from, so this never
    normalises a timestamp or invents a time of day.
    """
    if not isinstance(event_date, str) or not re.fullmatch(
            r"\d{4}-\d{2}-\d{2}", event_date):
        raise ValueError(
            f"event_date must be a YYYY-MM-DD date, got {event_date!r}")
    try:
        datetime.strptime(event_date, "%Y-%m-%d")
    except ValueError as exc:
        raise ValueError(
            f"event_date must be a real calendar date, got {event_date!r}"
        ) from exc
    return event_date


def _event_date_of(rec: dict) -> str | None:
    """The day a stored record is about, or None when it claims none.

    Preference order is the stored event_date (set by callers that know
    the day, e.g. the atomic ingest pass), then the valid_from date when
    the event time was actually declared (a defaulted valid_from is the
    ingestion day, not the event day, and must not be read as one), then
    the date anchor parsed from a stored-turn prefix, else None.
    """
    if rec.get("event_date"):
        return rec["event_date"]
    if rec.get("event_time_basis") == EVENT_TIME_DECLARED and rec.get("valid_from"):
        return str(rec["valid_from"])[:10] or None
    turn = parse_stored_turn(rec.get("content", ""))
    return turn["turn_date"]


def _parse_event_date_filter(value: str | None, name: str):
    """Parse a YYYY-MM-DD recall filter bound, or None when unset.

    Raises ValueError on an unparseable value: a date filter that cannot
    be read must refuse the query, never silently return unfiltered facts.
    """
    if value is None:
        return None
    if not isinstance(value, str):
        raise ValueError(f"{name} must be a YYYY-MM-DD date, got {value!r}")
    try:
        return datetime.strptime(value, "%Y-%m-%d").date()
    except ValueError as exc:
        raise ValueError(
            f"{name} must be a YYYY-MM-DD date, got {value!r}") from exc


def _event_time_basis(valid_from: str | None) -> str:
    return EVENT_TIME_DECLARED if valid_from else EVENT_TIME_ASSUMED


def validate_event_time(valid_from: str, now: str | None = None) -> str:
    """Validate a caller-supplied event time, returning it normalised.

    Raises rather than silently coercing: a wrong event time is worse than a
    refused one, because it lands on the valid axis and quietly corrupts every
    as-of answer that spans it.
    """
    reference = now or _now()
    try:
        declared = datetime.fromisoformat(valid_from.replace("Z", "+00:00"))
    except (ValueError, AttributeError) as exc:
        raise ValueError(
            f"valid_from must be an ISO-8601 timestamp, got {valid_from!r}"
        ) from exc
    if declared.tzinfo is None:
        raise ValueError(
            f"valid_from must carry a timezone, got {valid_from!r}; refusing to "
            f"assume one, since a fact whose event time is uncertain to within "
            f"hours cannot be placed on the valid axis honestly"
        )
    now_dt = datetime.fromisoformat(reference)
    if declared > now_dt + timedelta(minutes=EVENT_TIME_MAX_FUTURE_SKEW_MINUTES):
        raise ValueError(
            f"valid_from {valid_from} is in the future (now is {reference}); a "
            f"claim cannot be valid before it is true"
        )
    if declared < now_dt - timedelta(days=EVENT_TIME_MAX_PAST_DAYS):
        raise ValueError(
            f"valid_from {valid_from} is more than {EVENT_TIME_MAX_PAST_DAYS} days "
            f"before now ({reference}); check for a typo such as a missing century"
        )
    return declared.astimezone(timezone.utc).isoformat()


# =============================================================================
# EPISTEMIC VOCABULARY — what kind of claim is this?
# =============================================================================
# A stored fact is only trustworthy if a reader can tell WHAT KIND of claim it is.
# Before this vocabulary existed the field defaulted to None, and measured on the
# live store 393 of 447 grounded facts carried no label at all (87.9%). Worse, a
# missing label was the MOST trusted state: epistemic_veto() only fired on
# imagined/hypothesis/agent_generated, so an unlabeled fact - or a fact ID that
# did not exist at all - silently passed the "may I rely on this?" gate.
#
# The six declared statuses say how the claim came to be known. UNLABELED is the
# seventh and is deliberately honest rather than convenient: it marks a claim
# whose basis was never established. Backfilling legacy records to `observed`
# would manufacture provenance that nobody witnessed, which is precisely the
# failure this vocabulary exists to prevent.
#
# Promotion evidence strength decides which status a promoted simulation gets,
# so fiction cannot launder itself into an observation through one line of text.
EPISTEMIC_STATUSES = ["observed", "inferred", "imagined", "user_stated",
                      "hypothesis", "agent_generated"]
UNLABELED = "unlabeled"

# Statuses that may NOT be relied on without further validation. UNLABELED is in
# this set because "we never established the basis" is not the same as "verified".
UNVALIDATED_STATUSES = {"imagined", "hypothesis", "agent_generated", UNLABELED}


def validate_epistemic_status(status: str | None, *, required: bool = True,
                              context: str = "remember") -> str:
    """Return a validated epistemic status, or raise.

    Raises rather than defaulting. A silently-defaulted label is indistinguishable
    from an asserted one at every later read, so the whole point of the field is
    lost at exactly the moment it matters most.
    """
    if status is None:
        if not required:
            return UNLABELED
        raise ValueError(
            f"{context}() requires an explicit epistemic_status. Declare how this "
            f"claim was learned; one of {EPISTEMIC_STATUSES + [UNLABELED]}. Refusing "
            "an unlabeled write rather than storing a fact nobody can vouch for. "
            f"Use epistemic_status='{UNLABELED}' if the basis is genuinely unknown."
        )
    if status not in EPISTEMIC_STATUSES and status != UNLABELED:
        raise ValueError(
            f"Invalid epistemic_status {status!r}. Must be one of: "
            f"{EPISTEMIC_STATUSES + [UNLABELED]}"
        )
    return status


def _slug(topic: str) -> str:
    return topic.replace(" ", "_").replace("/", "_").replace(":", "_").lower()


# The entries/ mirror writes one "<slug>.md" per topic, so the filename has to fit
# the filesystem's NAME_MAX. The ledger itself is JSONL and has no such limit, so a
# long topic is storable in the ledger but was previously unwriteable to the mirror
# and raised a bare [Errno 36] that surfaced to the caller as a crash.
#
# Identities are the worst case: a caller that passes the identity *sentence* where
# a short key was expected produces keys of 274-427 characters. Rather than reject
# those writes, bound the filename and keep the digest so distinct long topics can
# never collide onto one file.
#
# Existing short slugs are untouched: the bound only applies past the limit, so no
# already-written mirror is renamed or orphaned.
_MIRROR_NAME_MAX = 255 - len(".md")


def _mirror_filename(topic: str) -> str:
    """Return a filesystem-safe '<name>.md' for a topic's entries/ mirror.

    Short topics keep their historical name exactly. Long topics are truncated and
    given a stable sha256 prefix so two different long topics never share a file.
    """
    slug = _slug(topic)
    if len(slug) <= _MIRROR_NAME_MAX:
        return f"{slug}.md"
    digest = hashlib.sha256(slug.encode("utf-8")).hexdigest()[:16]
    keep = _MIRROR_NAME_MAX - len(digest) - 1  # "-" separator
    return f"{slug[:keep]}-{digest}.md"



def _validate_partition_tags(rec: dict) -> None:
    """Issue #3: assert the origin/store tags at the lowest write path.

    Hard separation is otherwise only conventional (set by the two writers). This
    binds each write action to its expected partition tags, so a future refactor
    that writes a simulated record with grounded tags (or vice versa) is caught
    immediately rather than discovered later by the audit.
    """
    # Records that carry partition tags must be internally consistent...
    origin = rec.get("origin")
    store = rec.get("store")
    if origin is not None or store is not None:
        if (origin, store) not in {("grounded", "grounded"), ("simulated", "simulated")}:
            raise ValueError(
                f"Partition tag mismatch: origin={origin!r} store={store!r}. "
                "A record must be (origin=grounded, store=grounded) or "
                "(origin=simulated, store=simulated).")
    # ...and the write action must match the partition it claims.
    expected = {"remember": ("grounded", "grounded"),
                "simulate": ("simulated", "simulated")}
    act = rec.get("action")
    if act in expected:
        exp_o, exp_s = expected[act]
        if rec.get("origin") != exp_o or rec.get("store") != exp_s:
            raise ValueError(
                f"Partition violation: action={act!r} must carry "
                f"origin={exp_o!r}, store={exp_s!r}; got origin={origin!r}, store={store!r}.")


def _append_ledger(rec: dict) -> None:
    _validate_partition_tags(rec)
    os.makedirs(STORE_DIR, exist_ok=True)
    with open(LEDGER, "a", encoding="utf-8") as f:
        f.write(json.dumps(rec, ensure_ascii=False) + "\n")
    # keep the ledger itself bounded but never lose events:
    # rotate to timestamped archive if it exceeds LEDGER_MAX_LINES
    try:
        with open(LEDGER, "r", encoding="utf-8") as f:
            lines = f.readlines()
        if len(lines) > LEDGER_MAX_LINES:
            os.makedirs(BACKUP_DIR, exist_ok=True)
            arch = os.path.join(BACKUP_DIR, f"ledger_{int(time.time())}.jsonl")
            shutil.move(LEDGER, arch)
            open(LEDGER, "w").close()
    except Exception:
        pass




class IndexDriftError(RuntimeError):
    """Raised when a retrieval index and the ledger describe different worlds.

    The indexes are append-only; the ledger is not. When the two disagree, a
    search silently returns fewer results than the caller asked for and reports
    nothing. That is the failure this exception exists to stop.
    """


def _ledger_remember_by_id() -> dict:
    """Map of grounded `remember` id -> record, for O(1) content resolution.

    recall_semantic and recall_hybrid both used to call _load_ledger() inside
    their per-result loops and then linear-scan it for a matching id, which is
    a full ledger read per candidate. One pass, one dict.
    """
    out = {}
    for r in _load_ledger():
        if r.get("action") == "remember" and r.get("id"):
            out[r["id"]] = r
    return out


def _index_drift(kind: str, meta: list[dict],
                 index_ntotal: int | None = None) -> dict:
    """Measure how far an index has drifted from the ledger.

    An index entry whose id has no ledger record is a pointer to a record that
    no longer exists: the search will find it, fail to resolve its content, and
    drop it. Counting these is the difference between "no results" and "no
    results because your index is stale".

    Two independent kinds of drift are reported:

      * ledger drift -- an indexed id with no ledger record.
      * metadata drift -- the vector index and its sidecar disagree with each
        other. FAISS holds positional vectors and vector_meta.jsonl holds the
        parallel id list; if those files were written at different times, a
        vector can be returned for an id that belongs to a different record.
        Checking only ledger drift would call that store healthy.
    """
    by_id = _ledger_remember_by_id()
    meta_ids = [m.get("id") for m in meta if m.get("id")]
    resolvable = sum(1 for i in meta_ids if i in by_id)
    missing = len(meta_ids) - resolvable

    drift = {
        "index": kind,
        "indexed": len(meta_ids),
        "resolvable": resolvable,
        "missing_from_ledger": missing,
        "ledger_records": len(by_id),
        "healthy": missing == 0,
    }

    if index_ntotal is not None:
        meta_matches = (index_ntotal == len(meta))
        drift["index_ntotal"] = index_ntotal
        drift["meta_matches_index"] = meta_matches
        drift["healthy"] = drift["healthy"] and meta_matches
        if not meta_matches:
            drift["metadata_mismatch"] = (
                f"index holds {index_ntotal} vectors but metadata has "
                f"{len(meta)} rows; a returned id may belong to another record")
    return drift


def index_health() -> dict:
    """Report whether every retrieval index still matches the ledger.

    Callers use this to decide whether search results can be trusted at all.
    """
    out = {"store": STORE_DIR, "indexes": {}}

    ledger_n = len(_ledger_remember_by_id())
    out["ledger_records"] = ledger_n

    try:
        meta = _load_vector_meta()
        if not os.path.exists(VECTOR_INDEX):
            out["indexes"]["vector"] = {"index": "vector", "present": False,
                                        "healthy": False}
        else:
            idx = _get_vector_index()
            d = _index_drift("vector", meta, index_ntotal=int(idx.ntotal))
            d["present"] = True
            d["faiss_ntotal"] = int(idx.ntotal)
            out["indexes"]["vector"] = d
    except Exception as e:
        out["indexes"]["vector"] = {"index": "vector", "error": str(e),
                                    "healthy": False}

    try:
        corpus = _load_bm25_corpus()
        if not os.path.exists(BM25_INDEX):
            out["indexes"]["bm25"] = {"index": "bm25", "present": False,
                                      "healthy": False}
        else:
            d = _index_drift("bm25", corpus)
            d["present"] = True
            d["healthy"] = d["healthy"] and (d["indexed"] > 0 or ledger_n == 0)
            out["indexes"]["bm25"] = d
    except Exception as e:
        out["indexes"]["bm25"] = {"index": "bm25", "error": str(e),
                                  "healthy": False}

    if os.path.exists(GRAPH_INDEX):
        g = _load_graph()
        fact_ids = {fid for n in g["nodes"].values() for fid in n["facts"]}
        out["indexes"]["graph"] = {
            "index": "graph", "present": True,
            "entities": len(g["nodes"]),
            "edges": len(g["edges"]) // 2,
            "facts_referenced": len(fact_ids),
            "healthy": True,
        }
    else:
        out["indexes"]["graph"] = {"index": "graph", "present": False,
                                   "healthy": False}

    out["healthy"] = all(i.get("healthy") for i in out["indexes"].values())
    return out


def _ledger_files() -> list[str]:
    """Live ledger plus its rotated archives, oldest first.

    Archives are named ``ledger_<unix_ts>.jsonl`` by _append_ledger, so
    sorting by name is chronological. The live file comes last: it holds
    everything written since the most recent rotation. (mem20 #476 — before
    this, _load_ledger read only the live file, so every fact that had
    rotated into backups/ became unrecallable.)
    """
    files = []
    if os.path.isdir(BACKUP_DIR):
        files.extend(sorted(
            os.path.join(BACKUP_DIR, name)
            for name in os.listdir(BACKUP_DIR)
            if name.startswith("ledger_") and name.endswith(".jsonl")
        ))
    if os.path.exists(LEDGER):
        files.append(LEDGER)
    return files


def _load_ledger() -> list[dict]:
    out = []
    for path in _ledger_files():
        with open(path, "r", encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line:
                    continue
                try:
                    out.append(json.loads(line))
                except Exception:
                    continue
    return out


def recall(topic: str | None = None, tags: list[str] | None = None,
           k: int = 5, include_simulated: bool = False) -> list[dict]:
    """Recall facts, optionally filtered by topic/tags. Returns most recent first.

    By default simulated content is EXCLUDED (Step 7.4 hard separation); pass
    include_simulated=True to also surface active simulated records.
    """
    return recall_at(as_of=None, topic=topic, tags=tags, k=k, include_simulated=include_simulated)


def _correction_axes(recs: list[dict]) -> tuple[dict, dict]:
    """Map superseded record id -> (known_to, valid_to) from supersede markers.

    `supersede()` writes a marker row carrying the OLD fact's validity window
    and leaves the original `remember` row on disk untouched. The original
    therefore still reads `valid_to: null` and looks current forever. A
    single-axis reader has only two options, both wrong: hide the original
    (history unreachable) or show it beside its replacement (two answers to one
    question).

    Splitting the axes resolves it. The original's valid interval ends at the
    correction because the world changed; its known interval ends at the same
    instant because our belief changed. They coincide here, but they are
    independent axes and only the known axis would move if a belief were merely
    retracted. See mem20temporaldatabasefabricz.temporal for the general engine.
    """
    known_to: dict[str, str] = {}
    valid_to: dict[str, str] = {}
    for r in recs:
        if r.get("action") == "supersede" and r.get("supersedes_id"):
            target = str(r["supersedes_id"])
            if r.get("valid_to"):
                valid_to[target] = r["valid_to"]
                known_to[target] = r["valid_to"]
            elif r.get("ts"):
                known_to[target] = r["ts"]
    return known_to, valid_to


def recall_at(as_of: str | None = None, topic: str | None = None, 
              tags: list[str] | None = None, k: int = 5,
              include_simulated: bool = False) -> list[dict]:
    """Recall facts as they existed, and were known, at a specific instant.

    Args:
        as_of: ISO timestamp to query state as of that moment (None = now)
        topic: Filter by topic
        tags: Filter by tags
        k: Maximum results
        include_simulated: if True, also surface active simulated records

    With `as_of` set, both axes are resolved: the record must have been VALID at
    that instant AND still be one we BELIEVED then. A fact corrected afterwards
    is therefore returned, because it was the truth we held at the time asked
    about; the correction itself is returned for any later instant.

    This is additive. With `as_of=None` the current view is byte-identical to
    before: superseded rows stay hidden, because the present has one answer.
    """
    recs = _load_ledger()
    superseded_known_to, superseded_valid_to = _correction_axes(recs)

    if as_of is not None:
        # An as-of query must see the version that was current at that instant,
        # including one superseded later. Only the non-temporal view hides history.
        candidates = [r for r in recs if r.get("action") == "remember"
                      and SUPERSEDED not in r.get("content", "")]
        recs = [r for r in candidates
                if _visible_as_of(r, as_of, superseded_known_to, superseded_valid_to)]
    else:
        superseded_ids = set(superseded_known_to)
        recs = [r for r in recs if r.get("action") == "remember"
                and SUPERSEDED not in r.get("content", "")
                and str(r.get("id")) not in superseded_ids]

    if include_simulated:
        sim = [r for r in _load_simulated_ledger()
               if r.get("action") == "simulate" and not r.get("quarantined")
               and (r.get("valid_to") is None or r.get("valid_to") >= _now())]
        recs = recs + sim

    if topic:
        recs = [r for r in recs if topic.lower() in r.get("topic", "").lower()]
    if tags:
        recs = [r for r in recs
                if any(t in (r.get("tags") or []) for t in tags)]
    # The original grounded record is stamped directly by set_epistemic_status, so no
    # extra event-sourced resolution is needed here.
    recs = list(reversed(recs))
    return recs[:k]


def _visible_as_of(rec: dict, as_of: str, known_to: dict, valid_to: dict) -> bool:
    """Was this record both true and still believed at `as_of`? Half-open."""
    rid = str(rec.get("id"))
    start = rec.get("valid_from") or rec.get("ts") or ""
    if not start or start > as_of:
        return False
    end = valid_to.get(rid)
    if end is None:
        end = rec.get("valid_to")
    if end is not None and end <= as_of:
        return False
    # If we had already stopped believing it by then, it is not what we held.
    learned = rec.get("ts") or ""
    if learned and learned > as_of:
        return False
    stopped = known_to.get(rid)
    if stopped is not None and stopped <= as_of:
        return False
    return True


def rebuild_index() -> str:
    """Re-derive store/INDEX.md (a compact table of all topics) from ledger."""
    recs = _load_ledger()
    topics: dict[str, dict] = {}
    for r in recs:
        if r.get("action") != "remember":
            continue
        t = r.get("topic", "unknown")
        if t not in topics:
            topics[t] = {"count": 0, "last": r.get("ts", ""),
                         "tags": set(r.get("tags") or []),
                         "pri": r.get("priority", "normal")}
        topics[t]["count"] += 1
        topics[t]["last"] = r.get("ts", topics[t]["last"])
        topics[t]["tags"].update(r.get("tags") or [])
        if r.get("priority") == "high":
            topics[t]["pri"] = "high"

    lines = ["# Memory Store Index", "",
             f"_auto-generated {_now()} — {len(topics)} topics, "
             f"{len(recs)} events_", "",
             "## Topics", ""]
    for t in sorted(topics):
        meta = topics[t]
        lines.append(
            f"- **{t}** — {meta['count']} entries, last {meta['last'][:10]}, "
            f"pri={meta['pri']}, tags={sorted(meta['tags'])}")
    lines.append("")
    lines.append("## How to use")
    lines.append("- `python3 memory.py recall --topic <name>` to read full detail")
    lines.append("- `python3 memory.py remember --topic <name> --content \"...\"` to add")
    lines.append("- Deep detail per topic lives in `entries/<topic>.md`")
    text = "\n".join(lines)
    with open(INDEX, "w", encoding="utf-8") as f:
        f.write(text + "\n")
    return text


def backup() -> str:
    os.makedirs(BACKUP_DIR, exist_ok=True)
    stamp = datetime.now().strftime("%Y%m%d_%H%M%S")
    dest = os.path.join(BACKUP_DIR, f"mem_{stamp}")
    shutil.copytree(STORE_DIR, dest, ignore=shutil.ignore_patterns("backups"))
    # 7-day rotation
    cutoff = time.time() - 7 * 86400
    for d in glob.glob(os.path.join(BACKUP_DIR, "mem_*")):
        if os.path.getmtime(d) < cutoff:
            shutil.rmtree(d, ignore_errors=True)
    # optional mirror to project (first existing candidate wins)
    mirrored = False
    MIRROR = next((m for m in MIRROR_CANDIDATES if os.path.isdir(m)), None)
    if MIRROR:
        try:
            os.makedirs(MIRROR, exist_ok=True)
            for fn in ("MEMORY.md", "USER.md"):
                src = os.path.join(MEM_DIR, fn)
                if os.path.exists(src):
                    shutil.copy2(src, os.path.join(MIRROR, fn))
            idx = os.path.join(STORE_DIR, "INDEX.md")
            if os.path.exists(idx):
                shutil.copy2(idx, os.path.join(MIRROR, "INDEX.md"))
            mirrored = True
        except Exception:
            mirrored = False
    return f"backed up to {dest} (mirror={'yes' if mirrored else 'n/a'})"


def status() -> str:
    recs = _load_ledger()
    mem = open(os.path.join(MEM_DIR, "MEMORY.md"), encoding="utf-8").read() \
        if os.path.exists(os.path.join(MEM_DIR, "MEMORY.md")) else ""
    user = open(os.path.join(MEM_DIR, "USER.md"), encoding="utf-8").read() \
        if os.path.exists(os.path.join(MEM_DIR, "USER.md")) else ""
    out = []
    out.append(f"ledger events : {len(recs)}")
    out.append(f"deep entries  : {len(glob.glob(os.path.join(ENTRIES, '*.md')))}")
    out.append(f"MEMORY.md     : {len(mem)}/{MEM_CAP} chars "
               f"{'OK' if len(mem) <= MEM_CAP else 'OVER CAP!'}")
    out.append(f"USER.md       : {len(user)}/{USER_CAP} chars "
               f"{'OK' if len(user) <= USER_CAP else 'OVER CAP!'}")
    out.append(f"last event    : {recs[-1]['ts'] if recs else 'none'}")
    return "\n".join(out)


def ledger_view(k: int = 20, since: str | None = None) -> str:
    recs = _load_ledger()
    if since:
        recs = [r for r in recs if r.get("ts", "") >= since]
    recs = list(reversed(recs))[:k]
    out = []
    for r in recs:
        out.append(f"[{r.get('ts','?')[:19]}] {r.get('action')} "
                   f"topic={r.get('topic','-')} pri={r.get('priority','-')}")
        c = r.get("content", "")
        out.append("    " + (c[:200] + ("…" if len(c) > 200 else "")))
    return "\n".join(out) if out else "(empty)"


# =============================================================================
# Vector Embedding Functions (Step 1: Hybrid Retrieval)
# =============================================================================

class _HashingEmbedder:
    """Deterministic offline embedder for checkouts without sentence-transformers.

    This is NOT a neural encoder and does not pretend to be one: it matches
    shared vocabulary (word unigrams/bigrams and character trigrams), so a query
    that paraphrases with entirely different words will not match. It exists so
    the vector half is genuinely functional and reproducible on a clean clone,
    where downloading torch plus a model is not always possible, and every
    caller can see which backend produced the ranking via `embedder_backend()`.

    Implements the slice of the SentenceTransformer interface the engine uses:
    ``encode(texts, convert_to_numpy=True)`` returning an ``(n, dim)`` float32
    array of L2-normalised rows.
    """

    backend = "hashing-fallback"

    def __init__(self, dim: int):
        self.dim = int(dim)

    @staticmethod
    def _features(text: str):
        """Yield (feature, weight) pairs; weights favour whole words."""
        words = re.findall(r"[a-z0-9_]+", (text or "").lower())
        for w in words:
            yield w, 1.0
            if len(w) > 4:
                for i in range(len(w) - 2):
                    yield "#" + w[i:i + 3], 0.35
        for a, b in zip(words, words[1:]):
            yield a + "_" + b, 0.5

    def encode(self, texts, convert_to_numpy: bool = True,
               batch_size: int = 32, show_progress_bar: bool = False):
        if isinstance(texts, str):
            texts = [texts]
        out = np.zeros((len(texts), self.dim), dtype=np.float32)
        for row, text in enumerate(texts):
            for feature, weight in self._features(str(text)):
                digest = hashlib.blake2b(feature.encode("utf-8"), digest_size=8).digest()
                idx = int.from_bytes(digest[:4], "little") % self.dim
                sign = 1.0 if digest[4] & 1 else -1.0
                out[row, idx] += sign * weight
        norms = np.linalg.norm(out, axis=1, keepdims=True)
        norms[norms == 0] = 1.0
        return out / norms


_EMBEDDER = None


def embedder_backend() -> str:
    """Name of the embedder semantic recall will use in this process."""
    return "sentence-transformers" if SentenceTransformer is not None else "hashing-fallback"


def _get_embedder():
    """Lazy-load the embedding model, falling back to the offline hashed encoder."""
    global _EMBEDDER
    if not VECTOR_AVAILABLE:
        raise RuntimeError("Vector dependencies not installed. Run: pip install faiss-cpu")
    if _EMBEDDER is None:
        if SentenceTransformer is not None:
            _EMBEDDER = SentenceTransformer(EMBEDDING_MODEL)
        else:
            _EMBEDDER = _HashingEmbedder(EMBEDDING_DIM)
    return _EMBEDDER


def _load_vector_meta() -> list[dict]:
    """Load vector metadata (parallel to FAISS index)."""
    if not os.path.exists(VECTOR_META):
        return []
    out = []
    with open(VECTOR_META, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                out.append(json.loads(line))
            except Exception:
                continue
    return out


def _save_vector_meta(meta: list[dict]) -> None:
    """Save vector metadata."""
    with open(VECTOR_META, "w", encoding="utf-8") as f:
        for m in meta:
            f.write(json.dumps(m, ensure_ascii=False) + "\n")


def _get_vector_index():
    """Load or create FAISS index."""
    if not VECTOR_AVAILABLE:
        raise RuntimeError("Vector dependencies not installed")
    
    if os.path.exists(VECTOR_INDEX):
        return faiss.read_index(VECTOR_INDEX)
    else:
        return faiss.IndexFlatIP(EMBEDDING_DIM)  # cosine similarity via normalized vectors


def _normalize(vectors: np.ndarray) -> np.ndarray:
    """Normalize vectors for cosine similarity."""
    norms = np.linalg.norm(vectors, axis=1, keepdims=True)
    norms[norms == 0] = 1
    return vectors / norms


def _assert_grounded(rec: dict, index_kind: str) -> None:
    """Runtime firewall: grounded retrieval indexes MUST never hold simulated IDs.

    A future refactor that accidentally routes a simulated/imagined record into
    the vector or BM25 index will be rejected here at write time (not merely
    caught later by the audit). The origin/store tags are immutable, so this
    check is independent of any type-system guarantees.
    """
    origin = rec.get("origin")
    store = rec.get("store")
    if origin not in (None, "grounded") or store not in (None, "grounded"):
        raise ValueError(
            f"Refusing to add record {rec.get('id')!r} to the {index_kind} index: "
            f"origin={origin!r} store={store!r}. Only grounded records may be indexed; "
            f"simulated content is confined to the simulated partition."
        )


def _add_to_vector_index(rec: dict) -> None:
    """Add a record to the FAISS vector index."""
    if not VECTOR_AVAILABLE:
        return

    _assert_grounded(rec, "vector")

    embedder = _get_embedder()
    index = _get_vector_index()
    meta = _load_vector_meta()
    
    # Create embedding from content + topic + tags
    text = f"{rec['topic']}: {rec['content']}"
    if rec.get('tags'):
        text += " " + " ".join(rec['tags'])
    
    embedding = embedder.encode([text], convert_to_numpy=True)[0]
    embedding = _normalize(embedding.reshape(1, -1)).astype(np.float32)
    
    # Add to FAISS index
    index.add(embedding)
    
    # Add metadata
    meta_entry = {
        "id": rec["id"],
        "ts": rec["ts"],
        "topic": rec["topic"],
        "tags": rec["tags"],
        "priority": rec["priority"],
        "content_hash": hashlib.md5(rec["content"].encode()).hexdigest()[:16],
    }
    meta.append(meta_entry)
    
    # Save both
    faiss.write_index(index, VECTOR_INDEX)
    _save_vector_meta(meta)


# =============================================================================
# BM25 Index Functions (Hybrid Search)
# =============================================================================

import pickle

def _get_bm25_index():
    """Load or create BM25 index."""
    if not BM25_AVAILABLE:
        return None
    
    if os.path.exists(BM25_INDEX):
        try:
            with open(BM25_INDEX, "rb") as f:
                return pickle.load(f)
        except Exception:
            pass
    return None


def _save_bm25_index(bm25) -> None:
    """Save BM25 index."""
    if not BM25_AVAILABLE:
        return
    with open(BM25_INDEX, "wb") as f:
        pickle.dump(bm25, f)


def _load_bm25_corpus() -> list[dict]:
    """Load BM25 corpus metadata."""
    if not os.path.exists(BM25_CORPUS):
        return []
    out = []
    with open(BM25_CORPUS, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                out.append(json.loads(line))
            except Exception:
                continue
    return out


def _save_bm25_corpus(corpus: list[dict]) -> None:
    """Save BM25 corpus metadata."""
    with open(BM25_CORPUS, "w", encoding="utf-8") as f:
        for m in corpus:
            f.write(json.dumps(m, ensure_ascii=False) + "\n")


def _add_to_bm25_index(rec: dict) -> None:
    """Add a record to the BM25 index."""
    if not BM25_AVAILABLE:
        return

    _assert_grounded(rec, "bm25")

    # Load existing index and corpus
    bm25 = _get_bm25_index()
    corpus = _load_bm25_corpus()
    
    # Create tokenized text for BM25
    text = f"{rec['topic']} {rec['content']}"
    if rec.get('tags'):
        text += " " + " ".join(rec['tags'])
    tokens = text.lower().split()
    
    if bm25 is None:
        # Create new index
        bm25 = BM25Okapi([tokens])
        corpus = [{
            "id": rec["id"],
            "ts": rec["ts"],
            "topic": rec["topic"],
            "tags": rec["tags"],
            "priority": rec["priority"],
        }]
    else:
        # Add to existing index - need to rebuild (BM25Okapi doesn't support incremental add)
        # So we rebuild from corpus + new entry
        corpus.append({
            "id": rec["id"],
            "ts": rec["ts"],
            "topic": rec["topic"],
            "tags": rec["tags"],
            "priority": rec["priority"],
        })
        # Re-tokenize all corpus.
        # The persisted corpus is metadata-only (id/ts/topic/tags/priority), so
        # the previous implementation's c.get('content', '') silently yielded ''
        # and re-tokenized every ALREADY-indexed record as topic+tags only --
        # dropping its content tokens from the index on every single write.
        # BM25Okapi has no incremental add, so the whole corpus is re-tokenized
        # regardless; the ledger is the source of truth that actually carries
        # content, and it is what rebuild_bm25() already uses.
        by_id = {r.get("id"): r for r in _load_ledger() if r.get("action") == "remember"}
        all_tokens = []
        for c in corpus:
            src = by_id.get(c.get("id"))
            if src is not None:
                t = f"{src['topic']}: {src['content']}"
                if src.get("tags"):
                    t += " " + " ".join(src["tags"])
            else:
                # Ledger entry unavailable (e.g. compacted). Fall back to
                # metadata rather than silently indexing an empty document.
                t = f"{c['topic']} {c.get('content', '')}"
                if c.get("tags"):
                    t += " " + " ".join(c["tags"])
            all_tokens.append(t.lower().split())
        bm25 = BM25Okapi(all_tokens)
    
    # Save both
    _save_bm25_index(bm25)
    _save_bm25_corpus(corpus)


def _bm25_tokens(text: str) -> list[str]:
    """Tokenize for BM25: lowercase, punctuation stripped.

    A plain ``text.lower().split()`` keeps the punctuation attached, so the
    query token ``hydrogen?`` never matches the indexed token ``hydrogen`` and
    every question-shaped probe misses its own record. Indexing and querying
    must use the same tokenizer, so both call this.
    """
    return re.findall(r"[a-z0-9]+", text.lower())


def rebuild_bm25() -> str:
    """Rebuild the BM25 index from all ledger entries."""
    if not BM25_AVAILABLE:
        return "BM25 dependencies not installed (need rank_bm25)"
    
    recs = _load_ledger()
    remember_recs = [r for r in recs if r.get("action") == "remember"
                     and SUPERSEDED not in r.get("content", "")]
    
    if not remember_recs:
        _save_bm25_index(None)
        _save_bm25_corpus([])
        return "BM25 index rebuilt (empty)"
    
    # Build corpus
    corpus = []
    all_tokens = []
    
    for rec in remember_recs:
        text = f"{rec['topic']}: {rec['content']}"
        if rec.get('tags'):
            text += " " + " ".join(rec['tags'])
        tokens = _bm25_tokens(text)
        all_tokens.append(tokens)
        
        corpus.append({
            "id": rec["id"],
            "ts": rec["ts"],
            "topic": rec["topic"],
            "tags": rec["tags"],
            "priority": rec["priority"],
        })
    
    bm25 = BM25Okapi(all_tokens)
    _save_bm25_index(bm25)
    _save_bm25_corpus(corpus)
    
    return f"BM25 index rebuilt with {len(remember_recs)} entries"


# =============================================================================
# Entity / edge graph index
# =============================================================================
#
# The graph is maintained at WRITE time rather than derived per query.
#
# The previous implementation rebuilt the whole graph inside every
# memory_recall_graph call, and it extracted entities by lowercasing the fact
# and then testing `clean[0].isupper()`. A lowercased character is never
# uppercase, so the entity set was always empty and the graph had zero nodes
# and zero edges for every store. Measured on this host's live ledger: 0
# entities, 0 edges; 1,051 candidate tokens before the lowercase, 0 after.
#
# Deriving per query was also the wrong shape independently of the bug. It
# re-read the whole ledger and re-extracted every entity on each call, and it
# could not be extended with edges learned after a fact was written.

# Words that carry no entity signal. Without this, "The" and "It" become graph
# nodes and every sentence collapses into one dense component.
# Filename-ish tokens: an extension, a path separator, or markdown emphasis.
# Used to stop adjacent filenames being glued into one fake entity name.
_GRAPH_FILENAMEISH = re.compile(
    r"\.(md|py|json|toml|yaml|yml|txt|sh|c|cpp|h|hpp|rs|js|ts|html|css|faiss|db)$",
    re.IGNORECASE)

_GRAPH_STOPWORDS = frozenset("""
a an the and or but if then than that this these those is are was were be been
being have has had do does did will would shall should can could may might must
it its he she they them his her their we you i me my our your not no nor so as
at by for from in into of on onto to with without about over under again further
once here there when where why how all any both each few more most other some
such only own same too very just also while during before after because between
out up down off through against among within
""".split())


def _graph_extract_entities(rec: dict) -> list[str]:
    """Extract entity names from a record's topic, tags, and content.

    Deliberately dependency-free. spaCy is used by the MCP entity_extract tool
    when the model is installed, but the graph must not silently degrade to an
    empty graph when it is not, which is exactly what happened before.

    Rules, in priority order:
      1. The topic, when it is not generic. Topics are the most reliable signal
         in this store because the author chose them deliberately.
      2. Every tag. Tags are explicit by definition.
      3. Proper-noun runs from the content: capitalised word sequences, checked
         BEFORE any case folding so that `isupper()` can actually be true.
    """
    out: list[str] = []
    seen: set[str] = set()

    def add(raw: str) -> None:
        name = raw.strip(" \t.,;:!?\"'()[]{}")
        if not name or len(name) < 2:
            return
        # Single capitalised words that are ordinary sentence starters are not
        # entities. A capitalised run of two or more words always is.
        if name.lower() in _GRAPH_STOPWORDS:
            return
        key = name.lower()
        if key in seen:
            return
        seen.add(key)
        out.append(name)

    topic = (rec.get("topic") or "").strip()
    if topic and topic.lower() not in _GRAPH_STOPWORDS:
        add(topic)

    for tag in rec.get("tags") or []:
        add(str(tag))

    # Proper-noun runs. Iterate the ORIGINAL string; folding case first is what
    # made this a no-op.
    content = rec.get("content") or ""
    run: list[str] = []

    def flush() -> None:
        if not run:
            return
        if len(run) == 1:
            add(run[0])
        else:
            # A run that contains two filename-like tokens is not one phrase.
            # "roadmap.md agents.md" is two files, and gluing them produced
            # entities that match no real name and never get queried. Split the
            # run at each filename-ish token and keep each piece on its own.
            if sum(1 for w in run if _GRAPH_FILENAMEISH.match(w)) >= 2:
                for w in run:
                    add(w)
            else:
                add(" ".join(run))

    for word in content.split():
        bare = word.strip(" \t.,;:!?\"'()[]{}")
        if not bare:
            continue
        # A filename is an entity whatever its case: "roadmap.md" is a real
        # named artifact even when lowercase, and excluding it because it does
        # not start with a capital is how the graph lost every path reference.
        is_file = bool(_GRAPH_FILENAMEISH.search(bare))
        if is_file:
            # A filename starts its own entity: it is a named artifact, never
            # part of a neighbouring phrase. Flush first so "Read roadmap.md"
            # does not become one entity, and split so "a.md b.md" does not
            # become another.
            flush()
            add(bare)
            run = []
            continue
        if bare[0].isupper() and bare.lower() not in _GRAPH_STOPWORDS:
            run.append(bare)
        else:
            flush()
            run = []
    flush()

    return out


def _load_graph() -> dict:
    """Load the persisted entity/edge graph."""
    if not os.path.exists(GRAPH_INDEX):
        return {"nodes": {}, "edges": {}}
    try:
        with open(GRAPH_INDEX, "r", encoding="utf-8") as f:
            g = json.load(f)
    except Exception:
        return {"nodes": {}, "edges": {}}
    g.setdefault("nodes", {})
    g.setdefault("edges", {})
    return g


def _save_graph(g: dict) -> None:
    tmp = GRAPH_INDEX + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(g, f, ensure_ascii=False)
    os.replace(tmp, GRAPH_INDEX)


def _add_to_graph_index(rec: dict) -> None:
    """Fold a record's entities into the persisted graph."""
    _assert_grounded(rec, "graph")

    ents = _graph_extract_entities(rec)
    if not ents:
        return

    g = _load_graph()
    rid = rec["id"]
    key = rec.get("content_hash") or hashlib.md5(
        rec["content"].encode()).hexdigest()[:16]

    for name in ents:
        nk = name.lower()
        node = g["nodes"].get(nk)
        if node is None:
            g["nodes"][nk] = {
                "name": name, "facts": {}, "topics": {}, "first_seen": rec["ts"]}
            node = g["nodes"][nk]
        node["facts"][rid] = key
        topic = rec.get("topic")
        if topic:
            node["topics"][topic] = node["topics"].get(topic, 0) + 1
        node["last_seen"] = rec["ts"]

    # Co-occurrence edges. Every pair of entities in one fact is related, so a
    # fact naming A and B means B is reachable from A and vice versa.
    for i, a in enumerate(ents):
        ak = a.lower()
        for b in ents[i + 1:]:
            bk = b.lower()
            ek = f"{ak}\x00{bk}"
            rev = f"{bk}\x00{ak}"
            g["edges"].setdefault(ek, {"a": ak, "b": bk, "facts": {}})
            g["edges"].setdefault(rev, {"a": bk, "b": ak, "facts": {}})
            g["edges"][ek]["facts"][rid] = key
            g["edges"][rev]["facts"][rid] = key

    _save_graph(g)


def recall_graph(entity: str, hops: int = 2, max_results: int = 20,
                 min_facts: int = 1, topic: str | None = None) -> dict:
    """Traverse the persisted entity graph from `entity`.

    Reads the graph built at write time (see _add_to_graph_index) instead of
    re-deriving entities per query. The old per-query implementation lowercased
    each fact and then tested `token[0].isupper()`, which is never true for a
    lowercased character, so the graph was always empty and this tool could not
    return a result for any input on any store.

    Returns a dict with `found`, `entities` (each with hop distance and the fact
    ids that support it), and `facts` resolved from the ledger.
    """
    if not entity:
        return {"found": False, "error": "entity is required", "entities": [],
                "facts": []}

    if not os.path.exists(GRAPH_INDEX):
        return {"found": False,
                "error": "graph index not built; run rebuild_graph()",
                "entities": [], "facts": [], "graph_present": False}

    g = _load_graph()
    key = entity.strip().lower()

    # Exact match, then case-insensitive, then substring on the node name so a
    # partial like "unity" still finds "Unity Editor".
    if key in g["nodes"]:
        start = key
    else:
        cands = [k for k in g["nodes"] if k == key or key in k]
        if not cands:
            return {"found": False,
                    "error": f"entity not found in graph: {entity!r}",
                    "known_entities": len(g["nodes"]), "entities": [], "facts": []}
        start = min(cands, key=lambda k: (abs(len(k) - len(key)), k))

    start_node = g["nodes"][start]
    if min_facts > 1 and len(start_node["facts"]) < min_facts:
        return {"found": False,
                "error": (f"entity {start_node['name']!r} has "
                          f"{len(start_node['facts'])} facts, "
                          f"fewer than min_facts={min_facts}"),
                "entities": [], "facts": []}

    # BFS over co-occurrence edges, recording the hop each entity was reached at.
    hop_of: dict[str, int] = {start: 0}
    frontier = [start]
    for hop in range(1, max(1, hops) + 1):
        nxt = []
        for k in frontier:
            for ek, e in g["edges"].items():
                if e["a"] != k:
                    continue
                nb = e["b"]
                if nb not in hop_of:
                    hop_of[nb] = hop
                    nxt.append(nb)
        frontier = nxt
        if not frontier:
            break

    by_id = _ledger_remember_by_id()
    entities_out = []
    fact_ids: list[str] = []
    for k, hop in sorted(hop_of.items(), key=lambda kv: (kv[1], kv[0])):
        n = g["nodes"][k]
        fids = sorted(n["facts"].keys())
        if topic and not any(topic.lower() in t.lower() for t in n["topics"]):
            continue
        entities_out.append({
            "entity": n["name"],
            "key": k,
            "hop": hop,
            "is_start": k == start,
            "fact_count": len(fids),
            "topics": sorted(n["topics"].keys()),
            "fact_ids": fids,
            "first_seen": n.get("first_seen"),
            "last_seen": n.get("last_seen"),
        })
        if k != start:
            fact_ids.extend(fids)

    facts_out = []
    seen = set()
    for fid in fact_ids:
        if fid in seen:
            continue
        seen.add(fid)
        r = by_id.get(fid)
        if r is None:
            continue
        facts_out.append({
            "id": fid, "ts": r.get("ts"), "topic": r.get("topic"),
            "tags": r.get("tags"), "priority": r.get("priority"),
            "epistemic_status": r.get("epistemic_status") or UNLABELED,
            **_recall_content_fields(r.get("content") or ""),
        })

    return {
        "found": True,
        "start": start_node["name"],
        "hops": hops,
        "entities": entities_out[:max_results],
        "facts": facts_out[:max_results],
        "entity_count": len(entities_out),
        "fact_count": len(facts_out),
        "graph_entities": len(g["nodes"]),
        "graph_edges": len(g["edges"]) // 2,
    }


def rebuild_graph() -> str:
    """Rebuild the entity/edge graph from the ledger.

    The graph is derived state, so the ledger stays the single source of truth.
    """
    recs = _load_ledger()
    remember_recs = [r for r in recs if r.get("action") == "remember"
                     and SUPERSEDED not in r.get("content", "")]

    g: dict = {"nodes": {}, "edges": {}}
    n_entities = 0
    for rec in remember_recs:
        ents = _graph_extract_entities(rec)
        if not ents:
            continue
        n_entities += len(ents)
        rid = rec["id"]
        key = hashlib.md5(rec["content"].encode()).hexdigest()[:16]
        for name in ents:
            nk = name.lower()
            node = g["nodes"].setdefault(nk, {
                "name": name, "facts": {}, "topics": {},
                "first_seen": rec["ts"], "last_seen": rec["ts"]})
            node["facts"][rid] = key
            topic = rec.get("topic")
            if topic:
                node["topics"][topic] = node["topics"].get(topic, 0) + 1
            node["last_seen"] = rec["ts"]
        for i, a in enumerate(ents):
            for b in ents[i + 1:]:
                for ak, bk in ((a.lower(), b.lower()), (b.lower(), a.lower())):
                    e = g["edges"].setdefault(
                        f"{ak}\x00{bk}", {"a": ak, "b": bk, "facts": {}})
                    e["facts"][rid] = key

    _save_graph(g)
    return (f"Graph index rebuilt: {len(g['nodes'])} entities, "
            f"{len(g['edges']) // 2} undirected edges, "
            f"from {len(remember_recs)} facts ({n_entities} entity mentions)")


# =============================================================================
# Standing instructions (BEAM 100K instruction_following)
# =============================================================================
#
# The defect: a standing rule the user states in an early turn ("Always format
# all code snippets with syntax highlighting when I ask about implementation
# details.") is not retrievable by similarity search — the later question has
# zero overlap with it, and a generic second similarity pass found the source
# turn only 8.3% of the time (BEAM 100K re-test). The fix is to recognise a
# rule statement at ingest, tag it durably, and retrieve it by type.
#
# Detection is content-only and deliberately accept-list shaped. The BEAM data
# itself mislabels assistant acknowledgements as user turns, so neither a
# stored role nor a role prefix in the content can be trusted: "Got it! Just
# let me know what specific implementation details ... I'll make sure to
# format them with syntax highlighting." is filed as a user turn but states no
# rule. What separates a rule from an acknowledgement is the shape of the
# sentence: a rule is a standing directive ("Always ...", "Never ...",
# "From now on ...", "When I ask ..."), while an acknowledgement opens with
# agreement ("Got it!", "Thanks ...", "Sure ...") and promises in the first
# person future ("I'll make sure to ...", "I will always ...").
# Acknowledgements are rejected before any directive pattern is considered,
# so an echo of a rule never counts as the rule itself.
#
# Measured against the BEAM 100K instruction_following conversations (20
# conversations, 5,732 turns): the detector finds all 90 user turns that state
# a standing rule and tags no other turn — precision 1.000, recall 1.000,
# including all 40 instruction turns the 40 questions actually cite, and it
# rejects all 9 non-instruction turns those questions cite as evidence. The
# patterns are general (directive openers plus acknowledgement rejection),
# not BEAM strings: no instruction wording is hardcoded.

STANDING_INSTRUCTION_TAG = "standing-instruction"

# Openers that mark a turn as an agreement, a thanks, or a narrative reply
# rather than a rule statement. Checked on the first sentence only.
_STANDING_INSTRUCTION_ACK_OPENERS = (
    "got it", "thanks", "thank you", "sure", "yeah", "okay", "ok ",
    "sounds good", "great", "perfect", "understood", "noted", "will do",
    "you got it", "of course", "you're welcome", "you are welcome",
    "absolutely", "certainly", "hmm",
)

# First-person future commitment or narration: the speaker promises to follow
# a rule, or describes what they will do. A rule statement never opens this
# way; an assistant acknowledgement almost always does.
_STANDING_INSTRUCTION_PROMISE_RES = (
    re.compile(r"\bi['\u2019]ll\b"),
    re.compile(r"\bi will\b"),
    re.compile(r"\bi['\u2019]m going to\b"),
    re.compile(r"\bi['\u2019]m thinking\b"),
    re.compile(r"\bjust to confirm\b"),
    re.compile(r"\blet me know\b"),
    re.compile(r"\bi['\u2019]ve been\b"),
)

# Directive openers: the first sentence of a standing-rule statement. The
# "\bmake sure ... always" and "\bremember to always" forms are deliberately
# unanchored — "When I ask about X, make sure to always ..." is still a rule
# stated in its first sentence — while every other form must lead it.
_STANDING_INSTRUCTION_DIRECTIVE_RES = (
    re.compile(r"^always\b"),
    re.compile(r"^never\b"),
    re.compile(r"^from now on\b"),
    re.compile(r"^going forward\b"),
    re.compile(r"^from this point (on|forward)\b"),
    re.compile(r"^whenever\b"),
    re.compile(r"^when i ask\b"),
    re.compile(r"^when you (answer|respond|reply|write)\b"),
    re.compile(r"^if i ask\b"),
    re.compile(r"^every time i ask\b"),
    re.compile(r"^remember to (always|never)\b"),
    re.compile(r"^i want you to (always|never)\b"),
    re.compile(r"^you (should|must) (always|never)\b"),
    re.compile(r"^i (prefer|need) you to (always|never)\b"),
    re.compile(r"\bmake sure (you )?to? ?(always|never)\b"),
    re.compile(r"\bremember to (always|never)\b"),
)

# A stored turn may carry a "[100K-1 T54 March-15-2024] user: ..." storage
# prefix, or a bare "user: ..." / "assistant: ..." role label. The label is
# stripped for detection only — it is not evidence about who stated the rule.
_STANDING_INSTRUCTION_PREFIX_RE = re.compile(
    r"^(?:\[[^\]]*\]\s*)?(?:user|assistant|system)\s*:\s*", re.IGNORECASE)
# BEAM-style trailing annotation ("->-> 1,25") is ingest metadata, not words
# the user said.
_STANDING_INSTRUCTION_ANNOTATION_RE = re.compile(r"\s*->->.*$")


def standing_instruction_body(content: str) -> str:
    """The speakable body of a stored turn: storage prefix and trailing
    annotation removed, role label discarded (it is not trusted)."""
    text = (content or "").strip()
    text = _STANDING_INSTRUCTION_PREFIX_RE.sub("", text)
    text = _STANDING_INSTRUCTION_ANNOTATION_RE.sub("", text).strip()
    return text


def is_standing_instruction(content: str) -> bool:
    """True when `content` states a standing rule the user wants followed.

    Only the shape of the first sentence is judged: a standing directive
    ("Always ...", "Never ...", "From now on ...", "When I ask ...") counts,
    while an acknowledgement ("Got it! ..."), a thanks, a question, or a
    first-person promise ("I'll make sure to ...") does not — even when it
    echoes the rule's wording. A turn that merely mentions a rule later, or
    asks about one, is not a rule statement.
    """
    text = standing_instruction_body(content)
    if not text:
        return False
    first = re.split(r"(?<=[.!?])\s+", text, maxsplit=1)[0].strip()
    if not first:
        return False
    # A question asks for information; it never states a standing rule.
    if first.rstrip().endswith("?"):
        return False
    # A lone opener ("Always") with nothing after it states no rule: a
    # directive needs at least a verb phrase to direct.
    if len(first.split()) < 2:
        return False
    low = first.lower()
    # Acknowledgements and first-person promises are rejected before any
    # directive pattern is considered: an assistant echo ("Got it! I'll
    # always include ...") contains the rule words but states no rule.
    if low.startswith(_STANDING_INSTRUCTION_ACK_OPENERS):
        return False
    if any(p.search(low) for p in _STANDING_INSTRUCTION_PROMISE_RES):
        return False
    if low.startswith("please "):
        low = low[len("please "):]
    return any(p.search(low) for p in _STANDING_INSTRUCTION_DIRECTIVE_RES)


def recall_standing_instructions(k: int = 20, topic: str | None = None,
                                 tags: list[str] | None = None) -> list[dict]:
    """List standing instructions by type, with no similarity query at all.

    The instruction half of recall: reads the ledger directly for grounded
    facts carrying the standing-instruction tag, oldest first, so a rule
    stated in an early turn is returned regardless of how little it overlaps
    the current question. Superseded facts are excluded. Works with no search
    dependencies installed, because no index is consulted.
    """
    recs = [r for r in _load_ledger()
            if r.get("action") == "remember"
            and STANDING_INSTRUCTION_TAG in (r.get("tags") or [])
            and SUPERSEDED not in r.get("content", "")]
    if topic:
        recs = [r for r in recs if topic.lower() in r.get("topic", "").lower()]
    if tags:
        recs = [r for r in recs if any(t in (r.get("tags") or []) for t in tags)]
    recs.sort(key=lambda r: r.get("ts", ""))
    out = []
    for r in recs[:k]:
        out.append({
            "score": 1.0,
            "id": r["id"],
            "ts": r["ts"],
            "topic": r["topic"],
            "tags": r["tags"],
            "priority": r["priority"],
            "epistemic_status": r.get("epistemic_status") or UNLABELED,
            "confidence": r.get("confidence"),
            "source": r.get("source"),
            **_recall_content_fields(r.get("content", "")),
            "standing_instruction": True,
            "_retrieval": {"mode": "standing-instructions",
                           "vector_ran": False, "bm25_ran": False},
        })
    return out


# =============================================================================
# Decision rules (Decision Context: corrections as rules at the decision point)
# =============================================================================
#
# The defect: a correction arrives in the store as one more fact, competing
# with the stale fact it corrects. When the reader is handed both values
# with no rule for which wins, it cannot resolve the conflict: on the BEAM
# knowledge_update slice (180 questions, baseline nugget 0.307) the reader
# abstained on 82 questions (46%), and in 48 of those the updated turn WAS
# in the retrieved top 10 — it had the answer and abstained anyway. A
# further 42 scored 0.0 by answering with the OLD value ($35 instead of
# $50, $500 instead of $550, 5 hours instead of 4). The failure is at the
# decision point, not in storage or retrieval.
#
# The mechanism follows Decision Context (Vahdat & Vaezipoor, arXiv
# 2611.08644, Nov 2026): a correction is not a fact to retrieve, it is a
# rule about what to do next time, and it has to arrive as an instruction
# at the decision point, not as a paragraph in the context window. Their
# Forge system reaches 95% compliance against 55% for naive retrieval on
# DC-Bench by compiling corrections into imperative RULE directives and
# injecting them where they apply. Two honest limits of this
# implementation, measured before building it:
#
#  * No phrasing tagger for corrections is shipped. A regex detector for
#    "update turns" was measured against the BEAM knowledge_update turns
#    and cannot be certified: change-verbs ("adjusted to", "now reached",
#    "recently improved to") fire on ordinary turns as often as on
#    updates, and explicit markers ("actually", "to clarify") matched 15
#    turns across 90 conversations of which none was a genuine
#    correction. Decision Context compiles corrections with an LLM; this
#    engine's write path is LLM-free by design, so LLM compilation is a
#    separate decision, not smuggled in here.
#  * The rule shipped here is therefore the resolution procedure itself,
#    which needs no per-turn detection: when two retrieved memories state
#    different values for the same thing, the later one is current. It is
#    joined by the standing instructions already stored in the shop (the
#    tagged rules from the BEAM v5 work), retrieved by type, oldest
#    first. A correction phrased as a directive ("From now on, always
#    use X") is already caught by is_standing_instruction and arrives
#    here as a stored rule; a correction phrased as a new fact ("The
#    deadline is now March 15") is resolved by the recency rule without
#    any detection. The BEAM + LongMemEval knowledge_update re-tests
#    measure whether that is enough; if it is not, the next lever is
#    LLM compilation at ingest, not a regex.

DECISION_RULE_RECENCY = (
    "If two memories below state different values for the same thing, "
    "the one from the later turn or session is the current value. Use it. "
    "Do not report the earlier value as current, and do not abstain merely "
    "because an earlier memory disagrees."
)


def recall_decision_rules(k: int = 20, topic: str | None = None,
                          tags: list[str] | None = None) -> list[dict]:
    """Rules for the decision point, retrieved by type, not by similarity.

    Returns the standing recency rule first — it governs how every memory
    below it is to be used — followed by the stored standing instructions
    for the topic, oldest first (recall_standing_instructions). Each entry
    carries "rule_kind" ("recency" or "standing_instruction") and the
    speakable "rule" text, plus the stored record's id/ts for the stored
    rules so a caller can cite them. The recency rule is always present:
    a store with no stored rule still needs the conflict-resolution
    procedure, and the caller must be able to tell that from a store
    whose rules failed to load (which would return an error entry
    instead). No similarity query runs: a rule is applicable by type and
    topic, and the reader — not a word-overlap matcher — decides which
    stored rule fits the question (the BEAM v5 measurement showed word
    overlap picks the applicable rule only 14/40 times).
    """
    rules: list[dict] = [{
        "rule_kind": "recency",
        "rule": DECISION_RULE_RECENCY,
        "id": "decision-rule:recency",
        "ts": "",
        "topic": topic or "",
        "standing_instruction": False,
    }]
    for r in recall_standing_instructions(k=k, topic=topic, tags=tags):
        rules.append({
            "rule_kind": "standing_instruction",
            "rule": standing_instruction_body(r.get("content", "")),
            "id": r["id"],
            "ts": r["ts"],
            "topic": r.get("topic", ""),
            "standing_instruction": True,
        })
    return rules


def _stamp_entry_tags(topic: str, ts: str, tags: list[str]) -> None:
    """Mirror stamped tags into the deep-store entry's header line.

    The ledger is the source of truth; the mirror is display. A header whose
    tags disagree with the ledger would still mislead a human reader, so the
    header line for this exact timestamp gets the same tag list. A missing or
    unparsable header is left alone rather than rewritten blindly.
    """
    if not topic or not ts:
        return
    path = os.path.join(ENTRIES, _mirror_filename(topic))
    if not os.path.exists(path):
        return
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    pattern = re.compile(r"^(##\s+" + re.escape(ts) + r".*?tags=)\[[^\]]*\]",
                         re.MULTILINE)
    new_text, n = pattern.subn(lambda m: m.group(1) + repr(tags), text, count=1)
    if n:
        with open(path, "w", encoding="utf-8") as f:
            f.write(new_text)


def backfill_standing_instructions(actor: str = "agent",
                                   dry_run: bool = False) -> dict:
    """Tag standing instructions in a store ingested before detection existed.

    Scans the grounded ledger for rule statements the ingest-time detector
    would have tagged, and stamps the tag onto those records only. No fact is
    created, duplicated, or rewritten: content, topics, and ids are untouched,
    and the simulated partition is never read or written. The tag is stamped
    onto the ledger record, the deep-store header, and the vector/BM25
    metadata, and the BM25 index is rebuilt from the ledger so its tokens
    match the new tags. (Vector embeddings are not re-encoded: the tag token
    was not in the embedded text, which only slightly shifts similarity
    scores; type-based retrieval reads the ledger, not the embedding.)

    Idempotent: a record that already carries the tag is not a target, so a
    second run backfills zero.
    """
    recs = _load_ledger()
    targets = [r for r in recs
               if r.get("action") == "remember"
               and STANDING_INSTRUCTION_TAG not in (r.get("tags") or [])
               and SUPERSEDED not in r.get("content", "")
               and is_standing_instruction(r.get("content", ""))]
    if dry_run:
        return {"backfilled": 0, "would_backfill": len(targets),
                "dry_run": True, "tag": STANDING_INSTRUCTION_TAG,
                "ids": [r["id"] for r in targets]}

    by_id = {}
    for r in targets:
        new_tags = list(r.get("tags") or []) + [STANDING_INSTRUCTION_TAG]
        _stamp_grounded_record(r["id"], tags=new_tags)
        _stamp_entry_tags(r.get("topic", ""), r.get("ts", ""), new_tags)
        by_id[r["id"]] = new_tags

    if by_id:
        try:
            meta = _load_vector_meta()
            changed = False
            for m in meta:
                if m.get("id") in by_id:
                    m["tags"] = by_id[m["id"]]
                    changed = True
            if changed:
                _save_vector_meta(meta)
        except Exception as e:
            print(f"Warning: standing-instruction backfill could not update "
                  f"vector metadata: {e}", file=sys.stderr)
        if BM25_AVAILABLE:
            try:
                rebuild_bm25()
            except Exception as e:
                print(f"Warning: standing-instruction backfill could not "
                      f"rebuild the BM25 index: {e}", file=sys.stderr)

    return {
        "backfilled": len(targets),
        "tag": STANDING_INSTRUCTION_TAG,
        "ids": [r["id"] for r in targets],
        "note": ("Pre-existing rule statements tagged in place. No facts were "
                 "created, duplicated, or rewritten; only the tag was added."),
    }


def remember(topic: str, content: str, tags: list[str] | None = None,
             priority: str = "normal", actor: str = "agent",
             valid_from: str | None = None, valid_to: str | None = None,
             confidence: float | None = None, epistemic_status: str | None = None,
             source: str | None = None, scrub_secrets: bool = True,
             _allow_simulated: bool = False,
             event_date: str | None = None, session_id: str | None = None,
             turn_id: int | None = None, role: str | None = None,
             sub_fact_idx: int = 0, update_key: str | None = None) -> dict:
    """Append a GROUNDED fact to the ledger.

    Step 7.4 lock: simulated/imagined content MUST NOT enter here. The only
    sanctioned write path for simulation is remember_simulated(). An explicit
    `_allow_simulated=True` is rejected on purpose so no future refactor can
    silently route simulation through remember().

    Trust lock: `epistemic_status` is REQUIRED and validated. Before this, the
    field defaulted to None and 87.9% of the live store carried no label, while
    the veto treated a missing label as grounds for trust rather than doubt. A
    caller that genuinely does not know must say so with
    epistemic_status='unlabeled', which is honest and refused by the veto.

    Ordering / provenance fields (BEAM ordering + contradiction fix):
    `event_date` is the YYYY-MM-DD day the fact is about (validated, never
    derived from the ingestion timestamp); `event_sequence` is the ledger
    position of the new row among grounded `remember` records — the same
    basis _ledger_sequence_by_id() reports, so ordering by event_sequence
    and ordering by ledger sequence can never disagree. `session_id` /
    `turn_id` / `role` identify the conversation turn the fact came from;
    `sub_fact_idx` is 0 for an unsplit fact and 0, 1, 2, ... for the atomic
    facts one turn was split into (same session_id/turn_id, strictly
    increasing index). `update_key` names the updatable slot this fact
    fills; it is stored as a field and as the tag "update:<key>", so a
    later fact with the same key supersedes this one. `superseded_by` is
    None on a live fact and is stamped with the replacing fact's id by
    supersede().
    """
    if _allow_simulated:
        raise PermissionError(
            "remember() is grounded-only. Simulated content must use "
            "remember_simulated(); this call is refused to protect Step 7.4 separation.")
    epistemic_status = validate_epistemic_status(epistemic_status, context="remember")
    if event_date is not None:
        event_date = _validate_event_date(event_date)
    if turn_id is not None:
        try:
            turn_id = int(turn_id)
        except (TypeError, ValueError) as exc:
            raise ValueError(f"turn_id must be an integer, got {turn_id!r}") from exc
    try:
        sub_fact_idx = int(sub_fact_idx)
    except (TypeError, ValueError) as exc:
        raise ValueError(
            f"sub_fact_idx must be an integer, got {sub_fact_idx!r}") from exc
    if sub_fact_idx < 0:
        raise ValueError(f"sub_fact_idx must be >= 0, got {sub_fact_idx}")
    os.makedirs(ENTRIES, exist_ok=True)
    now = _now()

    # An explicit event time is validated and normalised; a missing one is
    # recorded as assumed rather than silently stored, so a bi-temporal reader
    # can tell a declared event time from a defaulted one. See
    # EVENT_TIME_DECLARED / EVENT_TIME_ASSUMED.
    if valid_from:
        valid_from = validate_event_time(valid_from, now=now)
    event_time_basis = _event_time_basis(valid_from)
    
    cleaned_content = content
    detected_secrets = _detect_only(content) if scrub_secrets else []
    if detected_secrets:
        print(
            f"Warning: {len(detected_secrets)} possible secret(s) detected; "
            "stored text left unmodified",
            file=sys.stderr,
        )
    
    # A standing rule stated in the fact itself is tagged at ingest, so it
    # can later be retrieved by type instead of by similarity to a question
    # that may share none of its words. The caller's tag list is copied, not
    # mutated, and non-instruction facts keep exactly the tags they were
    # given.
    rec_tags = list(tags) if tags else []
    if (is_standing_instruction(cleaned_content)
            and STANDING_INSTRUCTION_TAG not in rec_tags):
        rec_tags.append(STANDING_INSTRUCTION_TAG)
    if update_key and f"update:{update_key}" not in rec_tags:
        rec_tags.append(f"update:{update_key}")

    # event_sequence is the ledger position this row is about to take: the
    # count of grounded `remember` records already stored. _load_ledger()
    # reads the live ledger plus its rotated archives oldest first, so this
    # is exactly the position _ledger_sequence_by_id() will report for it.
    event_sequence = len(
        [r for r in _load_ledger() if r.get("action") == "remember"])

    rec = {
        "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": now,
        "actor": actor,
        "action": "remember",
        "topic": topic,
        "tags": rec_tags,
        "priority": priority,
        "content": cleaned_content,
        "valid_from": valid_from or now,
        # Declared or assumed. A reader must never mistake an event time that
        # was defaulted to ingestion time for one a caller actually supplied.
        "event_time_basis": event_time_basis,
        "valid_to": valid_to,
        "confidence": confidence,
        "epistemic_status": epistemic_status,
        "source": source,
        "event_date": event_date,
        "event_sequence": event_sequence,
        "session_id": session_id,
        "turn_id": turn_id,
        "role": role,
        "sub_fact_idx": sub_fact_idx,
        "update_key": update_key,
        "superseded_by": None,
        # Step 7.4 — immutable origin tag. Grounded facts ALWAYS carry
        # origin=="grounded"; simulated content is written through
        # remember_simulated() into a separate partition and can never
        # reach this ledger or the vector/BM25 indexes.
        "origin": "grounded",
        "store": "grounded",
        "secrets_detected": detected_secrets if detected_secrets else None,
    }
    _append_ledger(rec)

    path = os.path.join(ENTRIES, _mirror_filename(topic))
    header = f"\n\n## {now}  (pri={priority}, tags={rec_tags})\\\\n"
    if valid_from:
        header += f"  **Valid from:** {valid_from}\\\\n"
    if valid_to:
        header += f"  **Valid to:** {valid_to}\\\\n"
    if confidence is not None:
        header += f"  **Confidence:** {confidence:.2f}\\\\n"
    if epistemic_status:
        header += f"  **Epistemic status:** {epistemic_status}\\\\n"
    if source:
        header += f"  **Source:** {source}\\\\n"
    mode = "a" if os.path.exists(path) else "w"
    with open(path, mode, encoding="utf-8") as f:
        if mode == "w":
            f.write(f"# {topic}\\\\n")
        f.write(header + content.strip() + "\\\\n")

    # Add to vector index
    if VECTOR_AVAILABLE:
        try:
            _add_to_vector_index(rec)
        except Exception as e:
            # Don't fail the remember operation if vector indexing fails
            print(f"Warning: vector indexing failed: {e}", file=sys.stderr)

    # Add to BM25 index
    if BM25_AVAILABLE:
        try:
            _add_to_bm25_index(rec)
        except Exception as e:
            print(f"Warning: BM25 indexing failed: {e}", file=sys.stderr)

    # Fold entities into the graph. Derived state, so a failure here is
    # recoverable with rebuild_graph() and must not fail the write.
    try:
        _add_to_graph_index(rec)
    except Exception as e:
        print(f"Warning: graph indexing failed: {e}", file=sys.stderr)

    rebuild_index()
    return rec


def _supersede_stamp_valid_to(new_rec: dict, now: str) -> str:
    """The valid_to stamped onto a fact superseded by `new_rec`.

    When the replacing fact carries an event_date, the old value stopped
    being true on that day; otherwise it stopped being true when the
    correction was recorded. This is the display/valid axis only: the
    supersede marker row still carries valid_to=now, so recall_at's
    known-axis (what we believed, and when) keeps using the correction
    instant and an as-of query from before the supersede still returns
    the old version.
    """
    event_date = new_rec.get("event_date")
    if event_date:
        return f"{event_date}T00:00:00+00:00"
    return now


def supersede(old_id: str, new_content: str, tags: list[str] | None = None,
              priority: str = "normal", actor: str = "agent",
              epistemic_status: str | None = None,
              valid_from: str | None = None, valid_to: str | None = None,
              event_date: str | None = None, session_id: str | None = None,
              turn_id: int | None = None, role: str | None = None,
              sub_fact_idx: int = 0, update_key: str | None = None) -> dict:
    """Supersede an existing fact with new content. Old fact gets marked with SUPERSEDED.

    A correction is a new claim about the world, not a re-statement of the old one,
    so it is labelled independently. The supersede marker row inherits the OLD fact's
    status rather than the new one's: it is a statement about the old claim.

    Reverse link: after the new fact is stored, the OLD record itself is
    stamped in place (via _stamp_grounded_record, the sanctioned in-place
    stamp) with superseded_by=<new id> and valid_to=<new fact's event date,
    or now>. Read-time code can therefore label the old fact
    "[HISTORICAL / OVERWRITTEN on <date>]" in O(1) from the record alone,
    without re-scanning the ledger for a marker row. The marker row and
    _correction_axes() still drive recall_at/default-recall exclusion
    exactly as before, so stamping changes no recall behaviour — it only
    adds the reverse link.
    """
    recs = _load_ledger()
    old_rec = next((r for r in recs if r.get("id") == old_id), None)
    if not old_rec:
        raise ValueError(f"Fact with id {old_id} not found")
    epistemic_status = validate_epistemic_status(epistemic_status, context="supersede")
    old_status = old_rec.get("epistemic_status") or UNLABELED
    now = _now()

    # Mark old fact as superseded
    old_rec["content"] = SUPERSEDED + " " + old_rec.get("content", "")
    _append_ledger({
        "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": now,
        "actor": actor,
        "action": "supersede",
        "topic": old_rec.get("topic"),
        "tags": old_rec.get("tags", []),
        "priority": priority,
        "content": SUPERSEDED + " " + old_rec.get("content", ""),
        "supersedes_id": old_id,
        "epistemic_status": old_status,
        "valid_from": old_rec.get("valid_from"),
        "valid_to": now,
    })

    # Create new fact
    new_rec = remember(
        topic=old_rec.get("topic"),
        content=new_content,
        tags=tags or old_rec.get("tags", []),
        priority=priority,
        actor=actor,
        epistemic_status=epistemic_status,
        valid_from=valid_from,
        valid_to=valid_to,
        event_date=event_date,
        session_id=session_id,
        turn_id=turn_id,
        role=role,
        sub_fact_idx=sub_fact_idx,
        update_key=update_key,
    )
    _stamp_grounded_record(
        old_id,
        superseded_by=new_rec["id"],
        valid_to=_supersede_stamp_valid_to(new_rec, now),
    )
    return new_rec




_ATTRIBUTE_STATEMENT_RE = re.compile(
    r"(?:([A-Z][a-zA-Z]+(?:\s+[A-Z][a-zA-Z]+){0,2})'s\s+"
    r"|(?:^|[\s\[\(])my\s+)"
    r"([a-z][a-zA-Z]*(?:\s+[a-z][a-zA-Z]*){0,3})\s+"
    r"(?:changed to|is|was|now)(?:\s+now)?\s+(.+)$",
    re.IGNORECASE)


def _parse_attribute_statement(text: str) -> dict | None:
    """Parse a closed-form attribute statement, or None when it is not one.

    Covered forms only: "<Entity>'s <attribute> is/was/changed to/now
    <value>" (entity a proper-noun run of 1-3 capitalised words) and "my
    <attribute> is/was/changed to/now <value>" (the speaker, entity
    "__self__"). The attribute is a short noun phrase of 1-4 lowercase
    words; the value is the remainder of the sentence. Free-text update
    detection outside these patterns is NOT attempted: both facts stay
    live and the recency rule (decision_rules) handles it at read time.
    A stored-turn prefix ("[S1 T3 ...] user: ") is stripped before
    matching, so the same statement parses identically stored or bare.
    """
    body = (text or "").strip()
    body = re.sub(r"^\[[^\]]*\]\s*(?:user|assistant|system):\s*",
                  "", body, flags=re.IGNORECASE)
    body = re.sub(r"^\[[^\]]*\|\s*[^\]]*\]\s*", "", body)
    m = _ATTRIBUTE_STATEMENT_RE.search(body)
    if not m:
        return None
    if m.group(1) and not m.group(1)[0].isupper():
        # The entity must be a proper-noun run: with IGNORECASE the
        # pattern would otherwise accept "the dog's bed is ..." as an
        # entity, and a common noun is not an identity to supersede on.
        return None
    entity = (m.group(1) or "__self__").strip()
    attribute = re.sub(r"\s+", " ", m.group(2).strip().lower())
    value = re.sub(r"\s+", " ", m.group(3).strip())
    value = re.split(r"[.!?](?:\s|$)", value)[0].strip()
    value = value.rstrip(".!?").strip()
    if not attribute or not value:
        return None
    return {"entity": re.sub(r"\s+", " ", entity.lower()),
            "attribute": attribute,
            "value": value.lower()}


def _live_remember_records(topic: str | None = None) -> list[dict]:
    """Grounded `remember` records that are currently live, oldest first.

    A record is not live when a supersede marker names it, when it was
    stamped superseded_by, or when its content carries the SUPERSEDED
    marker. The marker and the stamp agree by construction (supersede()
    writes both); all three checks are kept so a record superseded by
    either path alone is still excluded.
    """
    recs = _load_ledger()
    known_to, _ = _correction_axes(recs)
    superseded_ids = set(known_to)
    live = []
    for r in recs:
        if r.get("action") != "remember":
            continue
        if str(r.get("id")) in superseded_ids:
            continue
        if r.get("superseded_by"):
            continue
        if SUPERSEDED in (r.get("content") or ""):
            continue
        if topic is not None and r.get("topic") != topic:
            continue
        live.append(r)
    return live


def _valid_to_passed(value) -> bool:
    """True when a validity window has ended: valid_to is a real instant
    strictly before now.

    A bare date ("2024-03-12") means valid through that day, so it only
    counts as passed once the day is over; a bare datetime is read as UTC.
    An unparseable value never counts as passed — an unreadable window
    fails open (the fact stays); it must never silently delete live facts.
    """
    if not value:
        return False
    text = str(value).strip()
    try:
        dt = datetime.fromisoformat(text.replace("Z", "+00:00"))
    except ValueError:
        return False
    if dt.tzinfo is None:
        if len(text) == 10:
            dt = dt.replace(hour=23, minute=59, second=59,
                            tzinfo=timezone.utc)
        else:
            dt = dt.replace(tzinfo=timezone.utc)
    return dt < datetime.now(timezone.utc)


def _record_is_superseded(rec: dict, superseded_ids: set) -> bool:
    """True when a ledger record must never be returned by hybrid recall.

    Three supersession signals, kept in parallel on purpose (the same
    triple _live_remember_records uses): a supersede marker row names the
    id, the record itself is stamped superseded_by, or its content carries
    the [SUPERSEEDED] marker. The marker and the stamp agree by
    construction in supersede(), but store_with_update_check stamps 2nd+
    conflicts with no marker row, so the stamp alone must exclude. A
    fourth signal is expiry: a valid_to that has passed. recall_at() is
    untouched by this — it keeps its own as-of/history behaviour, and the
    [HISTORICAL / OVERWRITTEN] label in _fact_line survives for exactly
    those history paths.
    """
    if not isinstance(rec, dict):
        return False
    if rec.get("superseded_by"):
        return True
    if str(rec.get("id")) in superseded_ids:
        return True
    if SUPERSEDED in (rec.get("content") or ""):
        return True
    return _valid_to_passed(rec.get("valid_to"))


def _drop_superseded(results: list[dict], by_id: dict,
                     superseded_ids: set) -> tuple[list[dict], int]:
    """Drop superseded/expired facts from a hybrid-recall candidate list.

    Returns (kept, n_dropped). A candidate whose id has no ledger record
    (drifted index entry) is kept: exclusion needs positive evidence of
    supersession, and unresolvable content is a drift problem handled
    elsewhere, not a supersession.
    """
    kept = []
    dropped = 0
    for r in results:
        if not isinstance(r, dict) or "error" in r:
            kept.append(r)
            continue
        rec = by_id.get(r.get("id")) or {}
        if _record_is_superseded(rec, superseded_ids):
            dropped += 1
            continue
        kept.append(r)
    return kept, dropped


def find_update_conflicts(topic: str, content: str,
                          update_key: str | None = None) -> list[dict]:
    """Live facts in `topic` that `content` directly replaces, oldest first.

    Two conservative triggers, both requiring an exact match — an
    entity-only match NEVER supersedes, or distinct facts about the same
    person would overwrite each other and tank single-hop recall:

    (a) explicit update_key: a live fact carrying the same key, as the
        "update_key" field or the "update:<key>" tag (so harness callers
        can use tags alone);
    (b) text matcher: the new fact and a live fact both parse as the same
        closed-form attribute statement (see _parse_attribute_statement)
        with the same entity and the same attribute but a different value.

    Candidate pool: the recall_hybrid top-3 for the entity (the ingest
    pass's lookup) union the live ledger records in the topic, so a
    direct conflict is never missed because ranking hid it. Returns []
    when nothing matches; the caller then stores normally and both facts
    stay live for the recency rule.
    """
    live = _live_remember_records(topic)
    conflicts: dict[str, dict] = {}
    if update_key:
        for r in live:
            if (r.get("update_key") == update_key
                    or f"update:{update_key}" in (r.get("tags") or [])):
                conflicts[str(r["id"])] = r
    stmt = _parse_attribute_statement(content)
    if stmt is not None:
        candidates: dict[str, dict] = {str(r["id"]): r for r in live}
        try:
            by_id = _ledger_remember_by_id()
            for hit in recall_hybrid(stmt["entity"], k=3, topic=topic) or []:
                if isinstance(hit, dict) and hit.get("id"):
                    full = by_id.get(hit["id"])
                    if full is not None:
                        candidates[str(full["id"])] = full
        except Exception:
            pass
        for old in candidates.values():
            if str(old.get("id")) in conflicts:
                continue
            if SUPERSEDED in (old.get("content") or "") or old.get("superseded_by"):
                continue
            old_stmt = _parse_attribute_statement(old.get("content", ""))
            if (old_stmt is not None
                    and old_stmt["entity"] == stmt["entity"]
                    and old_stmt["attribute"] == stmt["attribute"]
                    and old_stmt["value"] != stmt["value"]):
                conflicts[str(old["id"])] = old
    ordered = [r for r in live if str(r.get("id")) in conflicts]
    return ordered


def store_with_update_check(topic: str, content: str,
                            tags: list[str] | None = None,
                            priority: str = "normal", actor: str = "agent",
                            epistemic_status: str | None = None,
                            valid_from: str | None = None,
                            valid_to: str | None = None,
                            event_date: str | None = None,
                            session_id: str | None = None,
                            turn_id: int | None = None,
                            role: str | None = None,
                            sub_fact_idx: int = 0,
                            update_key: str | None = None) -> dict:
    """Store a fact, superseding any live fact it directly replaces first.

    Runs find_update_conflicts(); with no conflict this is exactly
    remember(). With conflicts, the oldest conflicting fact is replaced
    via supersede() — which stores the new fact and stamps the old one —
    and every further conflicting fact is stamped superseded_by the same
    new id, so one update never leaves two live values for one slot.
    A preference update flows through this same path as any other fact:
    same update_key, or same entity+attribute with a different value.
    """
    conflicts = find_update_conflicts(topic, content, update_key)
    if not conflicts:
        return remember(
            topic=topic, content=content, tags=tags, priority=priority,
            actor=actor, epistemic_status=epistemic_status,
            valid_from=valid_from, valid_to=valid_to,
            event_date=event_date, session_id=session_id, turn_id=turn_id,
            role=role, sub_fact_idx=sub_fact_idx, update_key=update_key)
    new_rec = supersede(
        conflicts[0]["id"], content, tags=tags, priority=priority,
        actor=actor, epistemic_status=epistemic_status,
        valid_from=valid_from, valid_to=valid_to, event_date=event_date,
        session_id=session_id, turn_id=turn_id, role=role,
        sub_fact_idx=sub_fact_idx, update_key=update_key)
    if len(conflicts) > 1:
        stamp_to = _supersede_stamp_valid_to(new_rec, _now())
        for old in conflicts[1:]:
            _stamp_grounded_record(
                old["id"], superseded_by=new_rec["id"], valid_to=stamp_to)
    return new_rec


def update_validity(fact_id: str, valid_from: str | None = None, 
                    valid_to: str | None = None, actor: str = "agent") -> dict:
    """Update the validity window of a fact.

    The event row restates an existing claim, so it inherits that claim's
    epistemic status. Changing WHEN a fact held is not a new claim about the
    world and must not silently acquire a label of its own.
    """
    recs = _load_ledger()
    old_rec = next((r for r in recs if r.get("id") == fact_id), None)
    if not old_rec:
        raise ValueError(f"Fact with id {fact_id} not found")
    
    new_valid_from = valid_from if valid_from is not None else old_rec.get("valid_from")
    new_valid_to = valid_to if valid_to is not None else old_rec.get("valid_to")
    
    _append_ledger({
        "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": _now(),
        "actor": actor,
        "action": "update_validity",
        "topic": old_rec.get("topic"),
        "tags": old_rec.get("tags", []),
        "priority": old_rec.get("priority", "normal"),
        "content": old_rec.get("content", ""),
        "epistemic_status": old_rec.get("epistemic_status") or UNLABELED,
        "valid_from": new_valid_from,
        "valid_to": new_valid_to,
        "updates_id": fact_id,
    })
    
    return {
        "id": fact_id,
        "valid_from": new_valid_from,
        "valid_to": new_valid_to,
    }


# =============================================================================
# Metacognitive & Epistemic Layer (Step 2: Metacognitive & Epistemic Layer)
# =============================================================================

def assess_confidence(fact_id: str, confidence: float, actor: str = "agent") -> dict:
    """Explicitly set or update confidence score for a fact.

    Confidence is a separate axis from epistemic status: how sure we are, versus
    what kind of claim it is. Re-stating the claim here inherits its status rather
    than acquiring a fresh one.
    """
    recs = _load_ledger()
    old_rec = next((r for r in _load_ledger() if r.get("id") == fact_id), None)
    if not old_rec:
        raise ValueError(f"Fact with id {fact_id} not found")
    
    _append_ledger({
        "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": _now(),
        "actor": actor,
        "action": "assess_confidence",
        "topic": old_rec.get("topic"),
        "tags": old_rec.get("tags", []),
        "priority": old_rec.get("priority", "normal"),
        "content": old_rec.get("content", ""),
        "epistemic_status": old_rec.get("epistemic_status") or UNLABELED,
        "confidence": confidence,
        "updates_id": fact_id,
    })
    
    return {"id": fact_id, "confidence": confidence}


def _stamp_grounded_record(fact_id: str, **fields) -> bool:
    """Step 7 follow-up: stamp fields (e.g. epistemic_status) directly onto the
    ORIGINAL grounded record. The ledger is otherwise append-only; this is the single
    sanctioned in-place update so set_epistemic_status is not merely event-sourced.

    Searches the live ledger AND its rotated archives (mem20 #476 follow-up):
    a fact that has rotated into backups/ is stamped in place in the archive
    file that holds it, and only that file is rewritten."""
    for path in _ledger_files():
        out_lines = []
        updated = False
        with open(path, "r", encoding="utf-8") as f:
            for line in f:
                s = line.strip()
                if not s:
                    out_lines.append(line)
                    continue
                try:
                    rec = json.loads(s)
                except Exception:
                    out_lines.append(line)
                    continue
                if rec.get("action") == "remember" and rec.get("id") == fact_id:
                    rec.update({k: v for k, v in fields.items() if v is not None})
                    updated = True
                    out_lines.append(json.dumps(rec, ensure_ascii=False) + "\n")
                else:
                    out_lines.append(line)
        if updated:
            with open(path, "w", encoding="utf-8") as f:
                f.writelines(out_lines)
            return True
    return False


def _stamp_entry_epistemic_status(topic: str, new_status: str) -> None:
    """Mirror the stamped status into the deep-store entry's Epistemic status header."""
    path = os.path.join(ENTRIES, _mirror_filename(topic))
    if not os.path.exists(path):
        return
    with open(path, "r", encoding="utf-8") as f:
        text = f.read()
    pattern = re.compile(r"\*\*Epistemic status:\*\*\s*\S+")
    matches = list(pattern.finditer(text))
    if matches:
        last = matches[-1]
        text = text[:last.start()] + f"**Epistemic status:** {new_status}" + text[last.end():]
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)


def set_epistemic_status(fact_id: str, epistemic_status: str, actor: str = "agent") -> dict:
    """Set the epistemic status tag on the ORIGINAL fact record.

    Accepted values: observed, inferred, imagined, user_stated, hypothesis,
    agent_generated, unlabeled. Stamps the field directly onto the grounded
    ledger entry and the deep-store header (no event-sourced workaround), so
    veto/audit/recall read the authoritative value.

    Re-labelling a SIMULATED record is refused. The simulated partition's
    `imagined` status is the firewall's anchor; letting it be rewritten would
    turn the one door that is supposed to be narrow into a revolving one.
    """
    epistemic_status = validate_epistemic_status(epistemic_status,
                                                 context="set_epistemic_status")
    sim = next((r for r in _load_simulated_ledger()
                if r.get("id") == fact_id and r.get("action") == "simulate"), None)
    if sim is not None:
        raise PermissionError(
            f"Fact {fact_id} lives in the simulated partition, where epistemic_status "
            "is immutable ('imagined'). To ground it, use promote_simulated_to_grounded() "
            "so the promotion and its evidence are recorded.")

    old_rec = next((r for r in _load_ledger() if r.get("id") == fact_id and r.get("action") == "remember"), None)
    if not old_rec:
        raise ValueError(f"Fact with id {fact_id} not found")
    if SUPERSEDED in (old_rec.get("content", "") or ""):
        raise ValueError(f"Fact with id {fact_id} is superseded; status cannot be changed")

    _stamp_grounded_record(fact_id, epistemic_status=epistemic_status)
    _stamp_entry_epistemic_status(old_rec.get("topic", ""), epistemic_status)
    return {"id": fact_id, "epistemic_status": epistemic_status}


def detect_knowledge_gaps(topic: str, threshold: float = 0.5) -> dict:
    """Detect knowledge gaps for a topic - find areas with low confidence or missing coverage."""
    recs = _load_ledger()
    topic_recs = [r for r in _load_ledger() 
                  if r.get("action") == "remember"
                  and SUPERSEDED not in r.get("content", "")
                  and topic.lower() in r.get("topic", "").lower()]
    
    if not topic_recs:
        return {"topic": topic, "gaps": ["No memories found for topic"], "coverage": 0.0}
    
    # Analyze confidence distribution
    confidences = [r.get("confidence") for r in topic_recs if r.get("confidence") is not None]
    avg_confidence = sum(confidences) / len(confidences) if confidences else 0.5
    
    # Identify subtopics (simple clustering by tags/keywords)
    all_tags = set()
    for r in topic_recs:
        all_tags.update(r.get("tags", []))
    
    # Find tags with low average confidence
    tag_confidences = {}
    for r in topic_recs:
        for tag in r.get("tags", []):
            if tag not in tag_confidences:
                tag_confidences[tag] = []
            if r.get("confidence") is not None:
                tag_confidences[tag].append(r["confidence"])
    
    low_confidence_tags = [tag for tag, confs in tag_confidences.items() 
                          if confs and sum(confs)/len(confs) < 0.5]
    
    gaps = []
    if avg_confidence < threshold:
        gaps.append(f"Overall low confidence ({avg_confidence:.2f}) for topic '{topic}'")
    if low_confidence_tags:
        gaps.append(f"Low confidence subtopics: {', '.join(low_confidence_tags)}")
    if len(topic_recs) < 5:
        gaps.append(f"Sparse coverage: only {len(topic_recs)} memories for topic")
    
    return {
        "topic": topic,
        "total_memories": len(topic_recs),
        "avg_confidence": avg_confidence,
        "gaps": gaps if gaps else ["No significant gaps detected"],
        "low_confidence_subtopics": low_confidence_tags,
        "coverage_score": min(1.0, len(topic_recs) / 20.0) * avg_confidence,
    }


def self_audit(fact_id: str = None, topic: str = None, actor: str = "agent") -> dict:
    """Self-audit: evaluate own knowledge quality, identify biases, improve future reasoning."""
    _append_ledger({
        "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": _now(),
        "actor": actor,
        "action": "self_audit",
        "topic": topic or "general",
        "tags": ["metacognitive", "self_audit"],
        "priority": "normal",
        "content": f"Self-audit initiated for {fact_id or topic or 'general knowledge'}",
        # The audit event is an observation about the store, not a claim about
        # the world, so it is labelled as such rather than left blank.
        "epistemic_status": "observed",
        "audit_target": fact_id,
    })
    
    audit_results = {}
    
    if fact_id:
        recs = _load_ledger()
        target_rec = next((r for r in _load_ledger() if r.get("id") == fact_id), None)
        if not target_rec:
            return {"error": f"Fact {fact_id} not found"}
        
        # Audit single fact
        issues = []
        conf = target_rec.get("confidence")
        if conf is None:
            issues.append("Missing confidence score")
        elif conf < 0.5:
            issues.append(f"Low confidence: {conf}")
        # The original grounded record is stamped directly by set_epistemic_status,
        # so self_audit reads the authoritative current value here.
        eff_status = target_rec.get("epistemic_status")

        if eff_status is None:
            issues.append("Missing epistemic status")
        if target_rec.get("source") is None:
            issues.append("Missing source attribution")
        if target_rec.get("valid_to") and target_rec.get("valid_to") < _now():
            issues.append("Fact has expired validity")
        
        audit_results = {
            "fact_id": fact_id,
            "content_preview": target_rec.get("content", "")[:200],
            "confidence": target_rec.get("confidence"),
            "epistemic_status": eff_status,
            "source": target_rec.get("source"),
            "issues_found": issues,
            "recommendations": [
                "Add confidence score" if target_rec.get("confidence") is None else None,
                "Set epistemic status" if target_rec.get("epistemic_status") is None else None,
                "Add source attribution" if target_rec.get("source") is None else None,
                "Review expired fact" if target_rec.get("valid_to") and target_rec.get("valid_to") < _now() else None,
            ]
        }
    elif topic:
        # Audit topic coverage
        gap_analysis = detect_knowledge_gaps(topic)
        audit_results = {
            "topic": topic,
            "gap_analysis": gap_analysis,
            "recommendations": [
                f"Add memories for: {', '.join(gap_analysis['low_confidence_subtopics'])}" if gap_analysis.get('low_confidence_subtopics') else None,
                "Increase overall confidence" if gap_analysis.get('avg_confidence', 1) < 0.5 else None,
                "Add more memories for better coverage" if gap_analysis.get('total_memories', 0) < 5 else None,
            ]
        }
    else:
        # General audit
        recs = _load_ledger()
        remember_recs = [r for r in recs if r.get("action") == "remember" and SUPERSEDED not in r.get("content", "")]
        
        missing_confidence = sum(1 for r in remember_recs if r.get("confidence") is None)
        missing_status = sum(1 for r in remember_recs if r.get("epistemic_status") is None)
        missing_source = sum(1 for r in remember_recs if r.get("source") is None)
        expired = sum(1 for r in remember_recs if r.get("valid_to") and r.get("valid_to") < _now())
        
        audit_results = {
            "total_facts": len(remember_recs),
            "missing_confidence": missing_confidence,
            "missing_epistemic_status": missing_status,
            "missing_source": missing_source,
            "expired_facts": expired,
            "overall_health": "good" if (missing_confidence + missing_status + missing_source) / max(1, len(remember_recs)) < 0.3 else "needs_attention",
        }
    
    return audit_results


# =============================================================================
# STEP 7.4 — Memory / Simulation Contamination Controls (blocking gate)
# -----------------------------------------------------------------------------
# Requirements enforced here:
#   * Hard separation: simulated content lives in SIMULATED_LEDGER only — it is
#     NEVER written to the grounded LEDGER nor added to the vector/BM25 indexes.
#   * Immutable origin tags: grounded facts carry origin=="grounded" and simulated
#     facts carry origin=="simulated"; neither can be silently changed or promoted
#     without an explicit, gated action.
#   * Distinct write path for simulation: remember_simulated() only.
#   * Promotion rules: simulated -> grounded only via explicit external
#     confirmation OR a real-world prediction-error resolution.
#   * Decay / quarantine: simulated facts carry a TTL and are quarantined when stale.
#   * Periodic provenance audit: find any high-confidence memory whose ultimate
#     provenance is simulation.
#   * Epistemic veto: refuse plans resting primarily on unvalidated simulated beliefs.
# =============================================================================

def _load_simulated_ledger() -> list[dict]:
    if not os.path.exists(SIMULATED_LEDGER):
        return []
    out = []
    with open(SIMULATED_LEDGER, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                out.append(json.loads(line))
            except Exception:
                continue
    return out


def _append_simulated_ledger(rec: dict) -> None:
    _validate_partition_tags(rec)
    os.makedirs(STORE_DIR, exist_ok=True)
    with open(SIMULATED_LEDGER, "a", encoding="utf-8") as f:
        f.write(json.dumps(rec, ensure_ascii=False) + "\n")


def _sim_expiry(ts: str, ttl_days: int = SIM_TTL_DAYS) -> str:
    try:
        dt = datetime.fromisoformat(ts)
    except Exception:
        return ts
    return (dt + timedelta(days=ttl_days)).isoformat()


def remember_simulated(topic: str, content: str, tags: list[str] | None = None,
                       priority: str = "normal", actor: str = "agent",
                       confidence: float | None = None, source: str | None = None,
                       scenario: str | None = None, sim_type: str = "imagination",
                       ttl_days: int = SIM_TTL_DAYS) -> dict:
    """Write SIMULATED / imagined content into the SEPARATE simulated partition.

    Guarantees (Step 7.4):
      - distinct write path (never touches grounded LEDGER or vector/BM25 indexes)
      - immutable origin tag 'simulated' + epistemic_status 'imagined'
      - TTL / decay window via valid_to
    """
    now = _now()
    detected_sim = _detect_only(content)
    if detected_sim:
        print(
            f"Warning: {len(detected_sim)} possible secret(s) detected; "
            "simulated text left unmodified",
            file=sys.stderr,
        )
    cleaned = content
    rec = {
        "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": now,
        "actor": actor,
        "action": "simulate",
        "store": "simulated",          # distinct partition marker
        "origin": "simulated",          # immutable; never changed
        "epistemic_status": "imagined", # immutable for simulated content
        "topic": topic,
        "tags": tags or [],
        "priority": priority,
        "content": cleaned,
        "valid_from": now,
        "valid_to": _sim_expiry(now, ttl_days),
        "ttl_days": ttl_days,
        "confidence": confidence,
        "source": source,
        "scenario": scenario,
        "sim_type": sim_type,
        "promoted_to": None,           # immutable link once promoted
        "quarantined": False,
        "secrets_detected": detected_sim or None,
    }
    _append_simulated_ledger(rec)
    return rec


def list_simulated(active_only: bool = True, actor: str | None = None) -> dict:
    recs = _load_simulated_ledger()
    quarantined_ids = {e.get("sim_id") for e in recs if e.get("action") == "quarantine"}
    promoted_ids = {e.get("sim_id") for e in recs if e.get("action") == "promote"}
    out = []
    for r in recs:
        if r.get("action") != "simulate":
            continue
        if active_only and (r["id"] in quarantined_ids or r["id"] in promoted_ids or
                            (r.get("valid_to") and r.get("valid_to") < _now())):
            continue
        out.append(r)
    return {"simulated": out, "count": len(out)}


def promote_simulated_to_grounded(sim_id: str, confirmation: str | None = None,
                                  resolved_via_prediction_error: bool = False,
                                  resolution_note: str = "", actor: str = "agent",
                                  prediction_error_evidence: dict | None = None) -> dict:
    """Promote a simulated fact into grounded memory ONLY via an explicit gate.

    Gate (Step 7.4): requires a non-empty external `confirmation`, OR
    `resolved_via_prediction_error=True` with a resolution note AND attestation.
    The attestation is either a registered `PREDICTION_ERROR_VERIFIER` returning
    True, or a structured `prediction_error_evidence` payload containing at least
    `prediction_ref` (links to a recorded prediction) and `observed_outcome`
    (the real-world result). A bare boolean + free-text note is no longer enough.
    The simulated record is never mutated in place; a NEW grounded record is created
    and the simulated record is marked promoted_to (immutable link).
    """
    recs = _load_simulated_ledger()
    sim = next((r for r in recs if r.get("id") == sim_id and r.get("action") == "simulate"), None)
    if not sim:
        raise ValueError(f"Simulated fact {sim_id} not found")
    if sim.get("promoted_to"):
        raise ValueError(f"Simulated fact {sim_id} already promoted to {sim.get('promoted_to')}")
    if sim.get("quarantined"):
        raise ValueError(f"Simulated fact {sim_id} is quarantined; cannot promote")

    if resolved_via_prediction_error:
        # Strengthened evidence path: no longer accepts a boolean + note alone.
        note = str(resolution_note).strip()
        if not note:
            raise PermissionError(
                "Promotion via prediction-error resolution requires a non-empty "
                "resolution_note describing how the real world resolved.")
        if PREDICTION_ERROR_VERIFIER is not None:
            ok = False
            try:
                ok = bool(PREDICTION_ERROR_VERIFIER(sim_id, note, prediction_error_evidence))
            except Exception as e:
                raise PermissionError(
                    f"Prediction-error verifier rejected promotion: {e}")
            if not ok:
                raise PermissionError(
                    "Promotion blocked: external PREDICTION_ERROR_VERIFIER attestation "
                    "did not confirm a real prediction-error resolution.")
            evidence_hash = hashlib.sha256(
                json.dumps(prediction_error_evidence, sort_keys=True,
                           ensure_ascii=False).encode("utf-8")).hexdigest()
        else:
            # No external verifier registered: the prediction-error path is no longer
            # honor-system. It MUST be anchored to a real, previously-recorded prior
            # prediction that resolved IN FAVOR with a matching observed fact. Free-text
            # self-attestation is rejected; use PREDICTION_ERROR_VERIFIER for external
            # signed/attested confirmation instead.
            ev = prediction_error_evidence
            if not isinstance(ev, dict):
                raise PermissionError(
                    "Promotion via prediction-error resolution requires structured "
                    f"evidence linking to a recorded prior prediction (keys "
                    f"{_PREDICTION_ERROR_EVIDENCE_REQUIRED}).")
            ref = str(ev.get("prediction_ref", "")).strip()
            observed = str(ev.get("observed_outcome", "")).strip()
            if not ref or not observed:
                raise PermissionError(
                    "Promotion via prediction-error resolution requires "
                    f"{_PREDICTION_ERROR_EVIDENCE_REQUIRED}, both non-empty; either "
                    "register a PREDICTION_ERROR_VERIFIER for external attestation.")
            resolutions = [r for r in _load_predictions_ledger()
                           if r.get("prediction_id") == ref and r.get("action") == "resolve"]
            if not resolutions:
                raise PermissionError(
                    f"Promotion blocked: prediction_ref {ref} is not a recorded prior "
                    "prediction. The prediction-error gate requires a real, previously "
                    "recorded prediction that resolved in favor (or a registered "
                    "PREDICTION_ERROR_VERIFIER for external signed attestation).")
            latest = resolutions[-1]
            if latest.get("resolved_in_favor") is not True:
                raise PermissionError(
                    f"Promotion blocked: cited prediction {ref} did not resolve in favor "
                    "of the simulated belief; that is a prediction error, not a confirmation.")
            recorded_observed = str(latest.get("observed_outcome", "")).strip()
            if observed and recorded_observed and observed != recorded_observed:
                raise PermissionError(
                    f"Promotion blocked: observed_outcome {observed!r} does not match the "
                    f"recorded resolution {recorded_observed!r} for prediction {ref}.")
            ev = dict(ev)
            ev["_ledger_attested"] = True
            evidence_hash = hashlib.sha256(
                json.dumps(ev, sort_keys=True, ensure_ascii=False).encode("utf-8")).hexdigest()
        gate_ok = True
        # The real world resolved in favour of a previously recorded prediction.
        # That is the only evidence here strong enough to call the claim observed.
        promoted_status = "observed"
    else:
        gate_ok = bool(confirmation and str(confirmation).strip())
        evidence_hash = None
        # A free-text confirmation string is an assertion, not an observation. It
        # used to stamp "observed", which let any imagined claim be promoted into
        # a fact that the veto then trusted by writing one line of prose. The
        # grounding is real - the record exists - but the epistemic claim is a
        # hypothesis someone made in passing, and it is labelled as one.
        promoted_status = "hypothesis"

    if not gate_ok:
        raise PermissionError(
            "Promotion blocked: requires explicit external confirmation OR "
            "real-world prediction-error resolution (resolution_note + attestation).")

    grounded = remember(
        topic=sim.get("topic"),
        content=sim.get("content"),
        tags=sim.get("tags", []),
        priority=sim.get("priority", "normal"),
        actor=actor,
        confidence=sim.get("confidence"),
        epistemic_status=promoted_status,
        source=f"promoted:{sim_id}",
        scrub_secrets=True,
    )
    _append_simulated_ledger({
        "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": _now(),
        "actor": actor,
        "action": "promote",
        "sim_id": sim_id,
        "promoted_to": grounded["id"],
        "promoted_status": promoted_status,
        "confirmation": (confirmation or "")[:200],
        "resolution_note": resolution_note[:300],
        "resolved_via_prediction_error": bool(resolved_via_prediction_error),
        "prediction_error_evidence_hash": evidence_hash,
        "prediction_error_evidence": (prediction_error_evidence if resolved_via_prediction_error else None),
    })
    return {"promoted": True, "sim_id": sim_id, "grounded_id": grounded["id"],
            "epistemic_status": promoted_status,
            "evidence_hash": evidence_hash,
            "note": "Simulated content promoted to grounded memory via explicit gate."}


def quarantine_expired_simulated(actor: str = "agent") -> dict:
    """Decay / quarantine simulated content past its TTL (Step 7.4)."""
    recs = _load_simulated_ledger()
    now = _now()
    already = {e.get("sim_id") for e in recs if e.get("action") == "quarantine"}
    quarantined_ids = []
    for r in recs:
        if r.get("action") != "simulate":
            continue
        if r["id"] in already or r.get("promoted_to"):
            continue
        if r.get("valid_to") and r.get("valid_to") < now:
            _append_simulated_ledger({
                "id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
                "ts": now,
                "actor": actor,
                "action": "quarantine",
                "sim_id": r.get("id"),
                "reason": "TTL expired",
            })
            quarantined_ids.append(r.get("id"))
    return {"quarantined": quarantined_ids, "count": len(quarantined_ids)}


# A pinned block is only flagged when simulated content is substantial enough to
# be a copied claim rather than incidental shared phrasing. Below this length a
# match is noise, and a false CONTAMINATED on the live estate is worse than the
# leak it reports.
MIN_SIM_CONTENT_MATCH = 24


def label_coverage() -> dict:
    """How many grounded facts carry an epistemic label, and what they say.

    This is the number that answers "is every stored fact labelled as a fact?"
    Coverage was never reported before: the field existed, the write path
    defaulted it to None, and nothing ever counted the gap, so 87.9% of the live
    store was unlabelled and the system reported no problem at all.
    """
    recs = [r for r in _load_ledger()
            if r.get("action") == "remember" and SUPERSEDED not in r.get("content", "")]
    by_status: dict[str, int] = {}
    unlabeled: list[str] = []
    for r in recs:
        status = r.get("epistemic_status")
        if not status:
            # Genuinely absent. Counted as unlabeled and tallied separately from
            # rows that already carry the literal 'unlabeled', so the two do not
            # double-count each other in the total below.
            status = UNLABELED
            unlabeled.append(r.get("id"))
        else:
            by_status[status] = by_status.get(status, 0) + 1
    by_status[UNLABELED] = by_status.get(UNLABELED, 0) + len(unlabeled)
    total = len(recs)
    # 'unlabeled' is the ABSENCE of a finding, so it is not coverage. Counting it
    # as labeled would mean backfilling the backlog moved the number from 0% to
    # 100% without establishing a single fact's basis - the audit would report a
    # fixed store where nothing was actually vouched for.
    unlabeled_total = by_status.get(UNLABELED, 0)
    labeled = total - unlabeled_total
    # An empty store has nothing to cover, and "100% of zero facts are labelled"
    # is a vacuous claim, not a clean one. Report None so a caller has to decide
    # what an empty estate means rather than being handed a perfect score.
    coverage = round(labeled / total, 4) if total else None
    return {
        "total": total,
        "labeled": labeled,
        "unlabeled": unlabeled_total,
        "coverage": coverage,
        "empty": total == 0,
        "by_status": by_status,
        "unlabeled_ids": unlabeled[:200],
        "unlabeled_truncated": len(unlabeled) > 200,
    }


def backfill_epistemic_labels(actor: str = "agent", dry_run: bool = False) -> dict:
    """Give pre-existing unlabeled grounded facts the honest `unlabeled` label.

    Facts stored before labels were mandatory have no recoverable basis, and the
    only defensible thing to say about them is that we do not know. Backfilling
    them `observed` would assert provenance nobody witnessed - manufacturing
    exactly the confidence this system exists to prevent.

    Only the label field is written. Content, topics and ids are untouched, and
    the simulated partition is never read or written: its `imagined` status is
    immutable and it has no unlabeled rows to fix.
    """
    recs = _load_ledger()
    targets = [r for r in recs
               if r.get("action") == "remember" and not r.get("epistemic_status")]
    if dry_run:
        return {"backfilled": 0, "would_backfill": len(targets), "dry_run": True}

    by_topic: dict[str, list[str]] = {}
    for r in targets:
        _stamp_grounded_record(r["id"], epistemic_status=UNLABELED)
        by_topic.setdefault(r.get("topic", ""), []).append(r["id"])
    for topic, ids in by_topic.items():
        _stamp_entry_epistemic_status(topic, UNLABELED)

    return {
        "backfilled": len(targets),
        "labeled_as": UNLABELED,
        "topics": len(by_topic),
        "note": ("Pre-existing unlabeled facts marked 'unlabeled': their basis was "
                 "never established and cannot be reconstructed after the fact. "
                 "They are refused by epistemic_veto until a human labels them."),
    }


def audit_contamination(actor: str = "agent") -> dict:
    """Periodic audit: find high-confidence memories whose provenance is simulation."""
    grounded = [r for r in _load_ledger()
                if r.get("action") == "remember" and SUPERSEDED not in r.get("content", "")]
    simulated = [r for r in _load_simulated_ledger() if r.get("action") == "simulate"]

    # Violation 0: grounded facts with no established epistemic basis. An
    # unlabeled fact is not a proven contamination, but it is a fact the system
    # cannot vouch for, and reporting CLEAN while most of the store carries no
    # label at all was the silence this audit existed to end.
    coverage = label_coverage()
    unlabeled_facts = coverage["unlabeled"]

    # Violation 1: any grounded fact whose origin is not 'grounded'
    bad_origin = [r["id"] for r in grounded if r.get("origin") not in (None, "grounded")]

    # Violation 2: any simulated record still sitting in the grounded vector index
    # (should be 0 because simulated content is never indexed)
    sim_in_grounded = []
    try:
        vm = _load_vector_meta()
        vm_ids = {m.get("id") for m in vm}
        sim_in_grounded = [r["id"] for r in simulated if r["id"] in vm_ids]
    except Exception:
        sim_in_grounded = []

    # Violation 3 (Issue #4): any simulated record present in the BM25 corpus.
    # The vector check alone is insufficient; BM25 is a second retrieval surface
    # that must also stay free of simulated IDs.
    sim_in_bm25 = []
    try:
        bm25_ids = {c.get("id") for c in _load_bm25_corpus()}
        sim_in_bm25 = [r["id"] for r in simulated if r["id"] in bm25_ids]
    except Exception:
        sim_in_bm25 = []

    # Violation 4: any simulated record present in the entity graph.
    # The graph is a third retrieval surface. Its write path is guarded by
    # _assert_grounded, but that guard was never checked here, so a leaked id
    # would have been invisible to the audit.
    sim_in_graph = []
    try:
        g = _load_graph()
        graph_ids: set[str] = set()
        for node in (g.get("nodes") or {}).values():
            graph_ids.update((node.get("facts") or {}).keys())
        for edge in (g.get("edges") or {}).values():
            graph_ids.update((edge.get("facts") or {}).keys())
        sim_in_graph = [r["id"] for r in simulated if r["id"] in graph_ids]
    except Exception:
        sim_in_graph = []

    # Violation 5: simulated content reachable through a pinned block.
    # Pinned blocks are injected at session start and are immune to pruning and
    # supersede, so a simulated claim pinned once is immortal and cannot be
    # corrected in place. Detected two ways:
    #   (a) declared provenance on the block is not grounded
    #   (b) simulated content appears verbatim inside a block, which is the case
    #       no write-time firewall can catch (an agent copying imagined text
    #       into a pin declares nothing)
    # Reported, never repaired: detection must not rewrite stored content.
    pinned_bad_origin = []
    pinned_sim_content = []
    try:
        sim_text = []
        for r in simulated:
            c = (r.get("content") or "").strip()
            if len(c) >= MIN_SIM_CONTENT_MATCH:
                sim_text.append((c, r["id"]))
        for bid, b in (_load_pinned().get("blocks") or {}).items():
            if b.get("origin") not in (None, "grounded"):
                pinned_bad_origin.append(bid)
            text = (b.get("content") or "").strip()
            if not text:
                continue
            for c, sid in sim_text:
                if c == text or c in text:
                    pinned_sim_content.append({"block_id": bid, "simulated_id": sid})
                    break
    except Exception:
        pass

    # Validated promotions: grounded facts derived from simulation via an explicit gate
    validated_simulation_derived = [
        {"grounded_id": r["id"], "source": r.get("source")}
        for r in grounded if isinstance(r.get("source"), str) and r.get("source", "").startswith("promoted:")
    ]
    # A promotion writes a separate `promote` ledger entry (the simulate entry is
    # never mutated), so count from those entries rather than a field that stays None.
    promote_entries = [r for r in _load_simulated_ledger() if r.get("action") == "promote"]
    promoted_ids = {p.get("promoted_to") for p in promote_entries if p.get("promoted_to")}

    total_grounded = len(grounded)
    total_sim = len(simulated)
    violations = (len(bad_origin) + len(sim_in_grounded) + len(sim_in_bm25)
                  + len(sim_in_graph) + len(pinned_bad_origin) + len(pinned_sim_content))
    contamination_rate = round(violations / total_grounded, 4) if total_grounded else 0.0

    # status and recommendation derive from the same determination. Keying the
    # recommendation off contamination_rate alone reports "no action needed"
    # while the store is contaminated whenever there are no grounded facts to
    # divide by - which is exactly the state of a fresh install.
    #
    # Unlabeled facts count toward the verdict. They are not proven fiction, but
    # a store whose facts cannot say what kind of claim they are has not earned
    # a CLEAN, and the number is reported so the gap can be closed deliberately.
    clean = not (bad_origin or sim_in_grounded or sim_in_bm25 or sim_in_graph
                 or pinned_bad_origin or pinned_sim_content or unlabeled_facts)

    if clean:
        recommendation = "No action needed."
    else:
        parts = []
        if unlabeled_facts:
            parts.append(
                f"{unlabeled_facts} grounded fact(s) have no established epistemic "
                f"basis (coverage {coverage['coverage']:.1%}). Run "
                "backfill_epistemic_labels() to mark them 'unlabeled', then label "
                "them individually with set_epistemic_status().")
        if bad_origin or sim_in_grounded or sim_in_bm25 or sim_in_graph:
            parts.append("Investigate grounded facts with simulated origin / indexed "
                         "simulated content.")
        if pinned_bad_origin or pinned_sim_content:
            parts.append("Simulated content is pinned as a grounded block.")
        recommendation = " ".join(parts)

    return {
        "grounded_facts": total_grounded,
        "simulated_facts": total_sim,
        "validated_simulation_derived": validated_simulation_derived,
        "promoted_count": len(promoted_ids),
        "label_coverage": coverage,
        "violations_origin_not_grounded": bad_origin,
        "violations_simulated_in_grounded_index": sim_in_grounded,
        "violations_simulated_in_bm25_corpus": sim_in_bm25,
        "violations_simulated_in_graph": sim_in_graph,
        "violations_pinned_origin_not_grounded": pinned_bad_origin,
        "violations_pinned_simulated_content": pinned_sim_content,
        "contamination_rate": contamination_rate,
        "status": "CLEAN" if clean else "CONTAMINATED",
        "recommendation": recommendation,
    }


def epistemic_veto(fact_ids: list[str], actor: str = "agent") -> dict:
    """Epistemic-layer veto: refuse plans resting primarily on unvalidated beliefs.

    Any relied-upon fact that is simulated, or grounded but unvalidated
    (imagined/hypothesis/agent_generated/unlabeled without a promotion source),
    triggers a veto.

    Two changes close holes this gate previously had, both of which made silence
    look like trust:

      * A fact id that resolves to NOTHING used to `continue`, so a typo or a
        hallucinated id produced "OK: plan rests on validated grounded memory."
        That is the most dangerous possible answer to this question, so an
        unknown id is now an offender in its own right.
      * `unlabeled` is now refused. A missing label used to pass because the
        check only fired on an explicit set of statuses, which made the
        un-annotated state the most trusted state a fact could be in.
    """
    grounded = {r["id"]: r for r in _load_ledger()
                if r.get("action") == "remember" and SUPERSEDED not in r.get("content", "")}
    simulated = {r["id"]: r for r in _load_simulated_ledger() if r.get("action") == "simulate"}
    # The original grounded record is stamped directly by set_epistemic_status, so the
    # veto reads the authoritative current status from the record.

    offenders = []
    unresolved = []
    for fid in fact_ids:
        if fid in simulated:
            offenders.append({"fact_id": fid, "kind": "simulated",
                              "reason": "relies on unvalidated simulated content"})
            continue
        rec = grounded.get(fid)
        if rec is None:
            # An unverifiable premise is not a validated one. Kept as its own kind
            # so a caller can tell "we checked and this is bad" from "we could
            # not check", and appended to offenders as well so a consumer reading
            # only that list cannot mistake silence for clearance.
            entry = {"fact_id": fid, "kind": "unverifiable",
                     "reason": "fact id not found in grounded or simulated store"}
            unresolved.append(entry)
            offenders.append(entry)
            continue
        status = rec.get("epistemic_status") or UNLABELED
        src = rec.get("source") or ""
        # The `promoted:` bypass used to exempt EVERY promotion, because promotion
        # stamped "observed" unconditionally. A free-text confirmation is not an
        # observation, so the bypass now applies only where the promotion earned
        # an observed status through a recorded prediction-error resolution.
        # Without this narrowing, grounding a guess through one line of prose
        # produced a record that passed the veto while carrying a hypothesis.
        promoted_with_evidence = src.startswith("promoted:") and status == "observed"
        if status in UNVALIDATED_STATUSES and not promoted_with_evidence:
            offenders.append({"fact_id": fid, "kind": "unvalidated",
                              "reason": f"unvalidated epistemic status '{status}'"})

    veto = len(offenders) > 0 or len(unresolved) > 0
    if offenders and unresolved:
        message = ("VETO: plan relies on unvalidated simulated/imagined beliefs, and "
                   f"{len(unresolved)} cited fact id(s) could not be verified.")
    elif offenders:
        message = "VETO: plan relies on unvalidated simulated/imagined beliefs."
    elif unresolved:
        message = ("VETO: cited fact id(s) could not be found. An unverifiable premise "
                   "is not a validated one.")
    else:
        message = "OK: plan rests on validated grounded memory."
    return {
        "veto": veto,
        "offenders": offenders,
        "unresolved": unresolved,
        "message": message,
    }


def require_epistemic_clearance(fact_ids: list[str], actor: str = "agent") -> dict:
    """Enforced counterpart to epistemic_veto.

    The advisory `epistemic_veto` only reports. This function RAISES PermissionError
    when a plan would rest on unvalidated simulated/imagined beliefs, so the planning
    path can invoke it before executing rather than merely being told about a veto.
    Returns the clearance dict on success.
    """
    result = epistemic_veto(fact_ids, actor=actor)
    if result.get("veto"):
        detail = (result.get("offenders") or []) + (result.get("unresolved") or [])
        raise PermissionError(
            "Epistemic clearance denied: " + result.get("message", "") +
            " Problems: " + json.dumps(detail, ensure_ascii=False))
    return result


# Planning-path hook: register a callable(predicate_fact_ids) -> None that is invoked
# automatically before any plan executes. Defaults to require_epistemic_clearance so
# the veto is enforced by default rather than only when called explicitly.
PLAN_EXECUTION_GUARD = require_epistemic_clearance


def set_plan_execution_guard(fn) -> None:
    """Override the default plan-execution guard (e.g. to add logging or relax)."""
    global PLAN_EXECUTION_GUARD
    PLAN_EXECUTION_GUARD = fn


def run_plan_execution_guard(fact_ids: list[str], actor: str = "agent") -> dict:
    """Invoke the active plan-execution guard. Planning paths should call this."""
    return PLAN_EXECUTION_GUARD(fact_ids, actor=actor)


# =============================================================================
# Active World-Model Simulation & Predictive Processing Engine (Step 2)
# =============================================================================

class _SafeConditionEval:
    """Evaluate a boolean condition expression against a variable namespace.

    Replaces ``eval()`` for world-model transition rules. Only a safe subset of
    Python expressions is permitted (names, constants, boolean/logical/
    comparison/arithmetic operators); any callable, attribute access, subscript,
    or other node raises ``ValueError``, so rule conditions cannot execute
    arbitrary code.
    """

    _ALLOWED = (
        _ast.Expression, _ast.BoolOp, _ast.UnaryOp, _ast.BinOp, _ast.Compare,
        _ast.Name, _ast.Load, _ast.Constant, _ast.And, _ast.Or, _ast.Not,
        _ast.USub, _ast.UAdd, _ast.Add, _ast.Sub, _ast.Mult, _ast.Div,
        _ast.Mod, _ast.FloorDiv, _ast.Pow, _ast.Eq, _ast.NotEq, _ast.Lt,
        _ast.LtE, _ast.Gt, _ast.GtE, _ast.In, _ast.NotIn,
    )

    def __init__(self, namespace: dict):
        self.ns = namespace

    def visit(self, node):
        method = getattr(self, "visit_" + type(node).__name__, None)
        if method is None:
            raise ValueError(f"Unsupported expression node: {type(node).__name__}")
        return method(node)

    def visit_Expression(self, node):
        return self.visit(node.body)

    def visit_Constant(self, node):
        return node.value

    def visit_Name(self, node):
        if node.id in self.ns:
            return self.ns[node.id]
        raise ValueError(f"Unknown variable in rule condition: {node.id}")

    def visit_BoolOp(self, node):
        if isinstance(node.op, _ast.And):
            return all(self.visit(v) for v in node.values)
        return any(self.visit(v) for v in node.values)

    def visit_UnaryOp(self, node):
        if isinstance(node.op, _ast.Not):
            return not self.visit(node.operand)
        if isinstance(node.op, _ast.USub):
            return -self.visit(node.operand)
        return +self.visit(node.operand)

    def visit_BinOp(self, node):
        left = self.visit(node.left)
        right = self.visit(node.right)
        op = node.op
        if isinstance(op, _ast.Add):
            return left + right
        if isinstance(op, _ast.Sub):
            return left - right
        if isinstance(op, _ast.Mult):
            return left * right
        if isinstance(op, _ast.Div):
            return left / right
        if isinstance(op, _ast.Mod):
            return left % right
        if isinstance(op, _ast.FloorDiv):
            return left // right
        if isinstance(op, _ast.Pow):
            return left ** right
        raise ValueError("Unsupported binary operator")

    def visit_Compare(self, node):
        left = self.visit(node.left)
        for op, comp in zip(node.ops, node.comparators):
            right = self.visit(comp)
            if not self._compare(op, left, right):
                return False
            left = right
        return True

    @staticmethod
    def _compare(op, left, right):
        if isinstance(op, _ast.Eq):
            return left == right
        if isinstance(op, _ast.NotEq):
            return left != right
        if isinstance(op, _ast.Lt):
            return left < right
        if isinstance(op, _ast.LtE):
            return left <= right
        if isinstance(op, _ast.Gt):
            return left > right
        if isinstance(op, _ast.GtE):
            return left >= right
        if isinstance(op, _ast.In):
            return left in right
        if isinstance(op, _ast.NotIn):
            return left not in right
        raise ValueError("Unsupported comparison operator")


def safe_eval_condition(expr: str, namespace: dict) -> bool:
    """Safely evaluate a boolean rule condition; returns False on any error."""
    try:
        tree = _ast.parse(expr, mode="eval")
    except SyntaxError:
        return False
    for child in _ast.walk(tree):
        if not isinstance(child, _SafeConditionEval._ALLOWED):
            return False
    try:
        return bool(_SafeConditionEval(namespace).visit(tree.body))
    except Exception:
        return False


class WorldModel:
    """Active world model for predictive processing and simulation."""
    
    def __init__(self):
        self.state_variables = {}
        self.transition_rules = []
        self.prediction_history = []
        self.interventions = []
        
    def add_variable(self, name: str, initial_value: float, dynamics: str = "constant") -> None:
        """Add a state variable to the world model."""
        self.state_variables[name] = {
            "value": initial_value,
            "dynamics": dynamics,
            "history": [initial_value],
        }
    
    def add_transition_rule(self, condition: str, effect: dict, probability: float = 1.0) -> None:
        """Add a state transition rule."""
        self.transition_rules.append({
            "condition": condition,
            "effect": effect,
            "probability": probability,
        })
    
    def simulate_step(self, steps: int = 1) -> list[dict]:
        """Run simulation steps and return state trajectory.

        Each recorded state is the state AFTER that step's transition rules are
        applied, so ``trajectory[-1]`` is the state after all ``steps``
        transitions. Recording before the rules fire would make every report
        under-count by one step.
        """
        trajectory = []
        for _ in range(steps):
            # Apply transition rules
            for rule in self.transition_rules:
                # Safe condition evaluation (no eval()); AST-restricted to a
                # boolean/arithmetic subset over the current state variables.
                condition_met = safe_eval_condition(
                    rule["condition"],
                    {**{k: v["value"] for k, v in self.state_variables.items()}},
                )

                probability = float(rule.get("probability", 1.0))
                if probability >= 1.0:
                    fires = condition_met
                elif probability <= 0.0:
                    fires = False
                else:
                    fires = condition_met and random.random() < probability

                if fires:
                    for var, change in rule["effect"].items():
                        numeric_change = isinstance(change, (int, float)) and not isinstance(change, bool)
                        if var not in self.state_variables:
                            seed = 0 if numeric_change else change
                            self.state_variables[var] = {
                                "value": seed,
                                "dynamics": "derived",
                                "history": [seed],
                            }
                        current = self.state_variables[var]["value"]
                        if numeric_change and isinstance(current, (int, float)) and not isinstance(current, bool):
                            new_value = current + change
                        else:
                            new_value = change
                        self.state_variables[var]["value"] = new_value
                        self.state_variables[var]["history"].append(new_value)

            state = {name: var["value"] for name, var in self.state_variables.items()}
            trajectory.append(state.copy())

        return trajectory

    def do(self, variable, value, label=None) -> dict:
        """Intervention (Pearl-style ``do``): set a variable, overriding its natural
        dynamics, and record the intervention for auditability. Distinct from the
        predictive simulation path used by :meth:`simulate_step`/:meth:`predict`."""
        if variable not in self.state_variables:
            raise KeyError(f"unknown variable: {variable}")
        self.state_variables[variable]["value"] = value
        rec = {"variable": variable, "value": value, "label": label,
               "ts": datetime.now().isoformat()}
        self.interventions.append(rec)
        return rec

    def counterfactual(self, condition, interventions=None, steps=1) -> dict:
        """What would have happened had we intervened?

        Applies ``interventions`` to a *copy* of the current state, simulates
        ``steps`` forward, and reports whether ``condition`` holds at the end.
        The live world model is snapshot-restored, so counterfactual queries do
        not mutate the actual state (unlike predictive :meth:`predict`)."""
        snapshot = copy.deepcopy(self.state_variables)
        try:
            for var, val in (interventions or {}).items():
                if var in self.state_variables:
                    self.state_variables[var]["value"] = val
            trajectory = self.simulate_step(steps)
            final = trajectory[-1] if trajectory else {}
            holds = bool(safe_eval_condition(condition, dict(final)))
            return {
                "condition": condition,
                "interventions": interventions or {},
                "trajectory": trajectory,
                "condition_holds": holds,
            }
        finally:
            self.state_variables = snapshot

    def predict(self, query: str, horizon: int = 5) -> dict:
        """Answer predictive queries about future states.

        Non-mutating: the simulation runs against a deep snapshot and the live
        state is restored before returning, so asking a question never advances
        the real world model (same contract as :meth:`counterfactual`).
        """
        snapshot = copy.deepcopy(self.state_variables)
        try:
            trajectory = self.simulate_step(horizon)

            # Simple query evaluation
            if "will" in query.lower() and "exceed" in query.lower():
                # Extract variable and threshold
                import re
                match = re.search(r"(\w+)\s+exceed\s+([\d.]+)", query, re.IGNORECASE)
                if match:
                    var, threshold = match.group(1), float(match.group(2))
                    final_val = trajectory[-1].get(var, 0) if trajectory else 0
                    return {
                        "query": query,
                        "prediction": final_val > threshold,
                        "final_value": final_val,
                        "threshold": threshold,
                        "trajectory": [t.get(var, 0) for t in trajectory],
                    }

            return {
                "query": query,
                "trajectory": trajectory,
                "final_state": trajectory[-1] if trajectory else {},
            }
        finally:
            self.state_variables = snapshot
    
    def to_dict(self) -> dict:
        """Serialize world model for persistence."""
        return {
            "state_variables": self.state_variables,
            "transition_rules": self.transition_rules,
            "interventions": self.interventions,
        }
    
    @classmethod
    def from_dict(cls, data: dict) -> 'WorldModel':
        """Deserialize world model from persistence."""
        wm = cls()
        wm.state_variables = data.get("state_variables", {})
        wm.transition_rules = data.get("transition_rules", [])
        wm.interventions = data.get("interventions", [])
        return wm


class SelfModel:
    """Structured self-model store with continuity metrics (Phase 8.1).

    Tracks a versioned history of agent self-descriptions (capabilities, values,
    identity) and quantifies how continuous / stable that self-model is over time.
    A dropping continuity score flags identity drift worth surfacing to the agent.
    """

    def __init__(self):
        self.snapshots = []

    def create(self, capabilities, values, identity=""):
        snap = {
            "capabilities": list(capabilities or []),
            "values": list(values or []),
            "identity": identity or "",
            "created": datetime.now().isoformat(),
        }
        self.snapshots.append(snap)
        return snap

    def get(self, index=-1):
        return self.snapshots[index] if self.snapshots else None

    def continuity(self) -> dict:
        """Mean Jaccard overlap of capability+value token sets across consecutive
        snapshots. Single snapshot => perfectly continuous (1.0). Drift flagged
        when the mean score drops below 0.5."""
        if len(self.snapshots) < 2:
            return {"score": 1.0, "snapshots": len(self.snapshots),
                    "drift": False, "pairwise": [], "note": "insufficient history"}
        pairwise = []
        for a, b in zip(self.snapshots, self.snapshots[1:]):
            sa = set(a.get("capabilities", [])) | set(a.get("values", []))
            sb = set(b.get("capabilities", [])) | set(b.get("values", []))
            union = sa | sb
            jac = (len(sa & sb) / len(union)) if union else 1.0
            pairwise.append(round(jac, 4))
        score = round(sum(pairwise) / len(pairwise), 4)
        return {"score": score, "snapshots": len(self.snapshots),
                "drift": score < 0.5, "pairwise": pairwise}

    def to_dict(self) -> dict:
        return {"snapshots": self.snapshots}

    @classmethod
    def from_dict(cls, data: dict) -> 'SelfModel':
        sm = cls()
        sm.snapshots = data.get("snapshots", [])
        return sm


WORLD_MODEL_FILE = os.path.join(STORE_DIR, "world_model.json")

def _load_world_model() -> dict:
    if not os.path.exists(WORLD_MODEL_FILE):
        return {"state_variables": {}, "transition_rules": []}
    try:
        with open(WORLD_MODEL_FILE, "r", encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return {"state_variables": {}, "transition_rules": []}


def _save_world_model(data: dict) -> None:
    os.makedirs(STORE_DIR, exist_ok=True)
    with open(WORLD_MODEL_FILE, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)


_world_model = None

def _get_world_model() -> WorldModel:
    global _world_model
    if _world_model is None:
        data = _load_world_model()
        _world_model = WorldModel.from_dict(data)
    return _world_model


def _persist_world_model(wm: WorldModel) -> None:
    _save_world_model(wm.to_dict())


# --- Predictive-processing feedback loop (Step 2 / Risk: thin coupling) ---------
# Simulated content may emit predictions; when those predictions are resolved
# against reality we record the outcome and use it as attestation for promotion.
PREDICTIONS_LEDGER = os.path.join(STORE_DIR, "predictions_ledger.jsonl")


def _append_predictions_ledger(rec: dict) -> None:
    os.makedirs(STORE_DIR, exist_ok=True)
    with open(PREDICTIONS_LEDGER, "a", encoding="utf-8") as f:
        f.write(json.dumps(rec, ensure_ascii=False) + "\n")


def _load_predictions_ledger() -> list[dict]:
    if not os.path.exists(PREDICTIONS_LEDGER):
        return []
    out = []
    with open(PREDICTIONS_LEDGER, "r", encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            try:
                out.append(json.loads(line))
            except Exception:
                continue
    return out


def _lookup_prediction(prediction_ref: str) -> dict | None:
    for r in _load_predictions_ledger():
        if r.get("prediction_id") == prediction_ref:
            return r
    return None


def world_model_record_prediction(query: str, prediction: str | None = None,
                                  horizon: int = 10, actor: str = "agent") -> dict:
    """Record a prediction emitted (e.g. by a simulation) for later reality-checking."""
    rec = {
        "prediction_id": f"{int(time.time()*1000):x}{os.urandom(2).hex()}",
        "ts": _now(),
        "actor": actor,
        "action": "predict",
        "query": query,
        "horizon": horizon,
        "prediction": prediction,
        "status": "open",
        "resolved_in_favor": None,
        "observed_outcome": None,
    }
    _append_predictions_ledger(rec)
    return rec


def world_model_resolve_prediction(prediction_id: str, observed_outcome: str,
                                   resolved_in_favor: bool, actor: str = "agent") -> dict:
    """Resolve a recorded prediction against reality.

    A prediction that resolves in favor of the simulated belief is the precise
    evidence required to promote that belief to grounded memory.
    """
    pred = _lookup_prediction(prediction_id)
    if not pred:
        raise ValueError(f"Prediction {prediction_id} not found")
    rec = {
        "prediction_id": prediction_id,
        "ts": _now(),
        "actor": actor,
        "action": "resolve",
        "observed_outcome": str(observed_outcome),
        "resolved_in_favor": bool(resolved_in_favor),
    }
    _append_predictions_ledger(rec)
    # Reflect the outcome in epistemic confidence of the originating world model.
    try:
        wm = _get_world_model()
        wm.prediction_history.append({
            "prediction_id": prediction_id,
            "resolved_in_favor": bool(resolved_in_favor),
            "observed_outcome": str(observed_outcome),
            "ts": _now(),
        })
        _persist_world_model(wm)
    except Exception:
        pass
    return {"prediction_id": prediction_id, "resolved_in_favor": bool(resolved_in_favor),
            "observed_outcome": str(observed_outcome)}


def world_model_prediction_accuracy() -> dict:
    """Report predictive accuracy for self-audit / epistemic calibration."""
    outcomes = [r for r in _load_predictions_ledger() if r.get("action") == "resolve"]
    total = len(outcomes)
    favorable = sum(1 for r in outcomes if r.get("resolved_in_favor"))
    return {
        "total_resolved": total,
        "resolved_in_favor": favorable,
        "accuracy": round(favorable / total, 4) if total else 0.0,
    }


def world_model_add_variable(name: str, initial_value: float, dynamics: str = "constant", actor: str = "agent") -> dict:
    """Add a state variable to the world model."""
    wm = _get_world_model()
    wm.add_variable(name, initial_value, dynamics)
    _persist_world_model(wm)
    return {"variable": name, "initial_value": initial_value, "dynamics": dynamics}


def world_model_add_rule(condition: str, effect: dict, probability: float = 1.0, actor: str = "agent") -> dict:
    """Add a transition rule to the world model."""
    wm = _get_world_model()
    wm.add_transition_rule(condition, effect, probability)
    _persist_world_model(wm)
    return {"condition": condition, "effect": effect, "probability": probability}


def world_model_simulate(steps: int = 10, actor: str = "agent") -> dict:
    """Run world model simulation."""
    wm = _get_world_model()
    trajectory = wm.simulate_step(steps)
    _persist_world_model(wm)
    return {
        "steps": steps,
        "trajectory": trajectory,
        "final_state": trajectory[-1] if trajectory else {},
    }


def world_model_predict(query: str, horizon: int = 10, actor: str = "agent") -> dict:
    """Make predictions using the world model."""
    wm = _get_world_model()
    result = wm.predict(query, horizon)
    _persist_world_model(wm)
    return result


def world_model_get_state(actor: str = "agent") -> dict:
    """Get current world model state."""
    wm = _get_world_model()
    return {name: var["value"] for name, var in wm.state_variables.items()}


def world_model_reset(actor: str = "agent") -> dict:
    """Reset the world model."""
    global _world_model
    _world_model = WorldModel()
    _persist_world_model(_world_model)
    return {"status": "World model reset"}


# =============================================================================
# Affective/Value Layer (Step 2: Affective/Value Layer)
# =============================================================================

class AffectiveState:
    """Represents the agent's affective/value state."""
    
    def __init__(self):
        self.values = {}  # Core values and their weights
        self.emotions = {}  # Current emotional state
        self.goals = {}  # Active goals with priorities
        self.preferences = {}  # Learned preferences
    
    def set_value(self, name: str, weight: float, description: str = "") -> None:
        """Set a core value."""
        self.values[name] = {"weight": weight, "description": description}
    
    def set_emotion(self, name: str, intensity: float, cause: str = "") -> None:
        """Set emotional state."""
        self.emotions[name] = {"intensity": max(-1.0, min(1.0, intensity)), "cause": cause, "ts": _now()}
    
    def add_goal(self, name: str, priority: float, target_state: dict = None) -> None:
        """Add or update a goal."""
        self.goals[name] = {"priority": priority, "target_state": target_state or {}, "ts": _now()}
    
    def update_preference(self, context: str, preference: str, strength: float) -> None:
        """Update learned preference."""
        if context not in self.preferences:
            self.preferences[context] = {}
        self.preferences[context][preference] = strength
    
    def evaluate(self, situation: dict) -> dict:
        """Evaluate a situation against values and goals."""
        alignment = {}
        for name, val in self.values.items():
            # Simple alignment: does situation support this value?
            alignment[name] = val["weight"] * (1 if situation.get(name, False) else -0.5)
        
        goal_progress = {}
        for name, goal in self.goals.items():
            # Simple progress: how close is current state to target?
            target = goal.get("target_state", {})
            if target:
                matches = sum(1 for k, v in target.items() if situation.get(k) == v)
                total = len(target)
                goal_progress[name] = matches / max(1, total)
            else:
                goal_progress[name] = 0.5
        
        return {
            "value_alignment": alignment,
            "goal_progress": goal_progress,
            "dominant_emotion": max(self.emotions.items(), key=lambda x: abs(x[1]["intensity"]))[0] if self.emotions else "neutral",
        }
    
    def to_dict(self) -> dict:
        return {
            "values": self.values,
            "emotions": self.emotions,
            "goals": self.goals,
            "preferences": self.preferences,
        }
    
    @classmethod
    def from_dict(cls, data: dict) -> 'AffectiveState':
        state = cls()
        state.values = data.get("values", {})
        state.emotions = data.get("emotions", {})
        state.goals = data.get("goals", {})
        state.preferences = data.get("preferences", {})
        return state


AFFECTIVE_FILE = os.path.join(STORE_DIR, "affective_state.json")

def _load_affective() -> dict:
    if not os.path.exists(AFFECTIVE_FILE):
        return {"values": {}, "emotions": {}, "goals": {}, "preferences": {}}
    try:
        with open(AFFECTIVE_FILE, "r", encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return {"values": {}, "emotions": {}, "goals": {}, "preferences": {}}


def _save_affective(data: dict) -> None:
    os.makedirs(STORE_DIR, exist_ok=True)
    with open(AFFECTIVE_FILE, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)


_affective_state = None
_affective_state_mtime = None

def _get_affective() -> AffectiveState:
    global _affective_state, _affective_state_mtime
    mtime = None
    try:
        if os.path.exists(AFFECTIVE_FILE):
            mtime = os.path.getmtime(AFFECTIVE_FILE)
    except Exception:
        mtime = None
    if _affective_state is None or mtime != _affective_state_mtime:
        data = _load_affective()
        _affective_state = AffectiveState.from_dict(data)
        _affective_state_mtime = mtime
    return _affective_state


def _persist_affective(state: AffectiveState) -> None:
    _save_affective(state.to_dict())


def affective_set_value(name: str, weight: float, description: str = "", actor: str = "agent") -> dict:
    """Set a core value."""
    state = _get_affective()
    state.set_value(name, weight, description)
    _persist_affective(state)
    return {"value": name, "weight": weight, "description": description}


def affective_set_emotion(name: str, intensity: float, cause: str = "", actor: str = "agent") -> dict:
    """Set emotional state."""
    state = _get_affective()
    state.set_emotion(name, intensity, cause)
    _persist_affective(state)
    return {"emotion": name, "intensity": intensity, "cause": cause}


def affective_add_goal(name: str, priority: float, target_state: dict = None, actor: str = "agent") -> dict:
    """Add or update a goal."""
    state = _get_affective()
    state.add_goal(name, priority, target_state)
    _persist_affective(state)
    return {"goal": name, "priority": priority, "target_state": target_state}


def affective_update_preference(context: str, preference: str, strength: float, actor: str = "agent") -> dict:
    """Update learned preference."""
    state = _get_affective()
    state.update_preference(context, preference, strength)
    _persist_affective(state)
    return {"context": context, "preference": preference, "strength": strength}


def affective_evaluate(situation: dict, actor: str = "agent") -> dict:
    """Evaluate a situation against values and goals."""
    state = _get_affective()
    return state.evaluate(situation)


def affective_get_state(actor: str = "agent") -> dict:
    """Get current affective state."""
    state = _get_affective()
    return state.to_dict()


# =============================================================================
# Procedural Memory (Step 2: Procedural Memory & Skill Learning)
# =============================================================================

class ProceduralMemory:
    """Procedural memory for skills, procedures, and how-to knowledge."""
    
    def __init__(self):
        self.skills = {}  # skill_name -> skill_data
        self.execution_history = []  # Track skill executions
    
    def add_skill(self, name: str, description: str, steps: list, preconditions: dict = None, 
                  effects: dict = None, category: str = "general") -> None:
        """Add a procedural skill."""
        self.skills[name] = {
            "description": description,
            "steps": steps,
            "preconditions": preconditions or {},
            "effects": effects or {},
            "category": category,
            "created_ts": _now(),
            "execution_count": 0,
            "success_rate": 1.0,
        }
    
    def get_skill(self, name: str) -> dict | None:
        """Get a skill by name."""
        return self.skills.get(name)
    
    def find_skills(self, category: str = None, matching_preconditions: dict = None) -> list[dict]:
        """Find skills matching criteria."""
        results = []
        for name, skill in self.skills.items():
            if category and skill["category"] != category:
                continue
            if matching_preconditions:
                # Check if skill preconditions match the current situation
                match = all(skill["preconditions"].get(k) == v for k, v in matching_preconditions.items())
                if not match:
                    continue
            results.append({"name": name, **skill})
        return results
    
    def execute_skill(self, name: str, context: dict = None) -> dict:
        """Execute a skill and record result."""
        skill = self.skills.get(name)
        if not skill:
            return {"error": f"Skill '{name}' not found"}
        
        # Check preconditions
        preconditions = skill.get("preconditions", {})
        if preconditions and context:
            for k, v in preconditions.items():
                if context.get(k) != v:
                    return {"error": f"Precondition failed: {k}={v} (got {context.get(k)})"}
        
        # Simulate execution
        success = True
        result = {"executed_steps": skill["steps"], "context": context or {}}
        
        # Apply effects
        for effect_key, effect_val in skill.get("effects", {}).items():
            result[effect_key] = effect_val
        
        # Update execution stats
        skill["execution_count"] += 1
        if success:
            skill["success_rate"] = (skill["success_rate"] * (skill["execution_count"] - 1) + 1) / skill["execution_count"]
        else:
            skill["success_rate"] = (skill["success_rate"] * (skill["execution_count"] - 1)) / skill["execution_count"]
        
        # Record execution
        self.execution_history.append({
            "skill": name,
            "ts": _now(),
            "context": context or {},
            "success": success,
            "result": result,
        })
        
        return result
    
    def learn_from_execution(self, name: str, success: bool, modified_steps: list = None, 
                             new_preconditions: dict = None, new_effects: dict = None) -> dict:
        """Learn from skill execution - update skill based on experience."""
        skill = self.skills.get(name)
        if not skill:
            return {"error": f"Skill '{name}' not found"}
        
        if modified_steps is not None:
            skill["steps"] = modified_steps
        if new_preconditions is not None:
            skill["preconditions"].update(new_preconditions)
        if new_effects is not None:
            skill["effects"].update(new_effects)
        
        return {"skill": name, "updated": True}
    
    def to_dict(self) -> dict:
        return {
            "skills": self.skills,
            "execution_history": self.execution_history[-1000:],  # Keep last 1000
        }
    
    @classmethod
    def from_dict(cls, data: dict) -> 'ProceduralMemory':
        pm = cls()
        pm.skills = data.get("skills", {})
        pm.execution_history = data.get("execution_history", [])
        return pm


PROCEDURAL_FILE = os.path.join(STORE_DIR, "procedural_memory.json")

def _load_procedural() -> dict:
    if not os.path.exists(PROCEDURAL_FILE):
        return {"skills": {}, "execution_history": []}
    try:
        with open(PROCEDURAL_FILE, "r", encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return {"skills": {}, "execution_history": []}


def _save_procedural(data: dict) -> None:
    os.makedirs(STORE_DIR, exist_ok=True)
    with open(PROCEDURAL_FILE, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=2)


_procedural_memory = None

def _get_procedural() -> ProceduralMemory:
    global _procedural_memory
    if _procedural_memory is None:
        data = _load_procedural()
        _procedural_memory = ProceduralMemory.from_dict(data)
    return _procedural_memory


def _persist_procedural(pm: ProceduralMemory) -> None:
    _save_procedural(pm.to_dict())


def procedural_add_skill(name: str, description: str, steps: list, 
                         preconditions: dict = None, effects: dict = None, 
                         category: str = "general", actor: str = "agent") -> dict:
    """Add a procedural skill."""
    pm = _get_procedural()
    pm.add_skill(name, description, steps, preconditions, effects, category)
    _persist_procedural(pm)
    return {"skill": name, "description": description, "steps": steps}


def procedural_get_skill(name: str, actor: str = "agent") -> dict:
    """Get a procedural skill."""
    pm = _get_procedural()
    skill = pm.get_skill(name)
    if not skill:
        return {"error": f"Skill '{name}' not found"}
    return {"name": name, **skill}


def procedural_find_skills(category: str = None, preconditions: dict = None, actor: str = "agent") -> list[dict]:
    """Find skills matching criteria."""
    pm = _get_procedural()
    return pm.find_skills(category, preconditions)


def procedural_execute_skill(name: str, context: dict = None, actor: str = "agent") -> dict:
    """Execute a skill."""
    pm = _get_procedural()
    result = pm.execute_skill(name, context)
    _persist_procedural(pm)
    return result


def procedural_learn(name: str, success: bool, modified_steps: list = None,
                     new_preconditions: dict = None, new_effects: dict = None,
                     actor: str = "agent") -> dict:
    """Learn from skill execution."""
    pm = _get_procedural()
    result = pm.learn_from_execution(name, success, modified_steps, new_preconditions, new_effects)
    _persist_procedural(pm)
    return result


def procedural_list_skills(category: str = None, actor: str = "agent") -> list[dict]:
    """List all skills."""
    pm = _get_procedural()
    return pm.find_skills(category, None)


def rebuild_vectors() -> str:
    """Rebuild the vector index from all ledger entries."""
    if not VECTOR_AVAILABLE:
        return "Vector dependencies not installed"
    
    recs = _load_ledger()
    remember_recs = [r for r in recs if r.get("action") == "remember"
                     and SUPERSEDED not in r.get("content", "")]
    
    if not remember_recs:
        # Create empty index
        index = faiss.IndexFlatIP(EMBEDDING_DIM)
        faiss.write_index(index, VECTOR_INDEX)
        _save_vector_meta([])
        return "Vector index rebuilt (empty)"
    
    embedder = _get_embedder()
    index = faiss.IndexFlatIP(EMBEDDING_DIM)
    meta = []
    
    texts = []
    for rec in remember_recs:
        text = f"{rec['topic']}: {rec['content']}"
        if rec.get('tags'):
            text += " " + " ".join(rec['tags'])
        texts.append(text)
    
    # Batch encode
    embeddings = embedder.encode(texts, convert_to_numpy=True, batch_size=32, show_progress_bar=True)
    embeddings = _normalize(embeddings).astype(np.float32)
    index.add(embeddings)
    
    # Build metadata
    for i, rec in enumerate(remember_recs):
        meta.append({
            "id": rec["id"],
            "ts": rec["ts"],
            "topic": rec["topic"],
            "tags": rec["tags"],
            "priority": rec["priority"],
            "content_hash": hashlib.md5(rec["content"].encode()).hexdigest()[:16],
        })
    
    faiss.write_index(index, VECTOR_INDEX)
    _save_vector_meta(meta)
    
    return f"Vector index rebuilt with {len(remember_recs)} entries"


def _index_file_fingerprint(path: str):
    """(mtime, size) of an index file, or None if it is absent.

    remember() writes are read-modify-write with no lock, so a prune that
    reads, computes, then writes can clobber a write that landed in between.
    Fingerprinting before the write and aborting on change keeps the prune
    from silently dropping a concurrent entry.
    """
    try:
        st = os.stat(path)
        return (st.st_mtime_ns, st.st_size)
    except OSError:
        return None


def _prune_vector_index(max_attempts: int) -> dict:
    """Drop vector entries whose ids have no ledger record.

    Vectors are reconstructed from the existing FAISS index, so nothing is
    re-embedded and every resolvable entry is preserved bit-for-bit.
    """
    for attempt in range(1, max_attempts + 1):
        by_id = _ledger_remember_by_id()
        meta = _load_vector_meta()
        idx = _get_vector_index()
        fps = (_index_file_fingerprint(VECTOR_INDEX),
               _index_file_fingerprint(VECTOR_META))
        stale = [m["id"] for m in meta if m.get("id") and m["id"] not in by_id]
        if not stale:
            return {"dropped": 0, "kept": len(meta), "attempts": attempt,
                    "already_healthy": True}
        kept_meta, vecs = [], []
        for i, m in enumerate(meta):
            if m.get("id") and m["id"] in by_id:
                vecs.append(idx.reconstruct(i))
                kept_meta.append(m)
        new_idx = faiss.IndexFlatIP(idx.d)
        new_idx.add(np.array(vecs, dtype=np.float32))
        if (_index_file_fingerprint(VECTOR_INDEX),
                _index_file_fingerprint(VECTOR_META)) != fps:
            continue  # a concurrent remember() rewrote the files; retry fresh
        tmp_idx = VECTOR_INDEX + ".prune-tmp"
        faiss.write_index(new_idx, tmp_idx)
        tmp_meta = VECTOR_META + ".prune-tmp"
        with open(tmp_meta, "w", encoding="utf-8") as f:
            for m in kept_meta:
                f.write(json.dumps(m, ensure_ascii=False) + "\n")
        os.replace(tmp_idx, VECTOR_INDEX)  # same order as _add_to_vector_index
        os.replace(tmp_meta, VECTOR_META)
        health = index_health()["indexes"]["vector"]
        if health.get("missing_from_ledger") != 0:
            continue  # a concurrent write resurrected the stale ids; retry
        if health.get("faiss_ntotal") != len(_load_vector_meta()):
            raise RuntimeError(
                "vector index and metadata misaligned after prune "
                f"(ntotal {health.get('faiss_ntotal')} != "
                f"{len(_load_vector_meta())} meta rows); refusing to retry blind")
        return {"dropped": len(stale), "kept": len(kept_meta),
                "attempts": attempt, "already_healthy": False}
    raise RuntimeError(
        f"vector prune did not converge after {max_attempts} attempts; "
        "concurrent writes kept moving the index")


def _prune_bm25_index(max_attempts: int) -> dict:
    """Drop BM25 entries whose ids have no ledger record.

    The BM25Okapi object is rebuilt from the ledger content of the kept
    entries, tokenized exactly as _add_to_bm25_index does, so the kept
    entries score exactly as they did before the prune.
    """
    for attempt in range(1, max_attempts + 1):
        by_id = _ledger_remember_by_id()
        corpus = _load_bm25_corpus()
        fps = (_index_file_fingerprint(BM25_INDEX),
               _index_file_fingerprint(BM25_CORPUS))
        stale = [c["id"] for c in corpus if c.get("id") and c["id"] not in by_id]
        if not stale:
            return {"dropped": 0, "kept": len(corpus), "attempts": attempt,
                    "already_healthy": True}
        kept = [c for c in corpus if c.get("id") and c["id"] in by_id]
        tokens = []
        for c in kept:
            src = by_id[c["id"]]
            t = f"{src['topic']}: {src['content']}"
            if src.get("tags"):
                t += " " + " ".join(src["tags"])
            tokens.append(t.lower().split())
        bm25 = BM25Okapi(tokens)
        if (_index_file_fingerprint(BM25_INDEX),
                _index_file_fingerprint(BM25_CORPUS)) != fps:
            continue  # a concurrent remember() rewrote the files; retry fresh
        tmp_idx = BM25_INDEX + ".prune-tmp"
        with open(tmp_idx, "wb") as f:
            pickle.dump(bm25, f)
        tmp_corpus = BM25_CORPUS + ".prune-tmp"
        with open(tmp_corpus, "w", encoding="utf-8") as f:
            for c in kept:
                f.write(json.dumps(c, ensure_ascii=False) + "\n")
        os.replace(tmp_idx, BM25_INDEX)  # same order as _add_to_bm25_index
        os.replace(tmp_corpus, BM25_CORPUS)
        health = index_health()["indexes"]["bm25"]
        if health.get("missing_from_ledger") != 0:
            continue  # a concurrent write resurrected the stale ids; retry
        return {"dropped": len(stale), "kept": len(kept),
                "attempts": attempt, "already_healthy": False}
    raise RuntimeError(
        f"bm25 prune did not converge after {max_attempts} attempts; "
        "concurrent writes kept moving the index")


def prune_stale_index_entries(max_attempts: int = 3) -> dict:
    """Drop index entries whose ids have no ledger record.

    The vector and BM25 indexes are append-only; the ledger is not. When a
    record leaves the ledger (or was indexed without ever reaching it), the
    indexes keep pointing at it: search finds it, fails to resolve its
    content, and drops it silently, while index_health() reports it as
    missing_from_ledger. This removes exactly those pointers and nothing
    else. Every resolvable entry is preserved bit-for-bit: vectors are
    reconstructed from the existing FAISS index (no re-embedding), BM25 is
    re-tokenized from the ledger exactly as _add_to_bm25_index does.

    Unlike rebuild_vectors()/rebuild_bm25(), this does NOT re-index the
    whole ledger, so it never grows the indexes to full-ledger size and
    never re-embeds. The ledger is never written. No records are fabricated
    or deleted from it. The graph index has no ledger drift by construction
    (it is derived from ledger facts) and is left alone.

    Live case (Dec 4 2026): 11 integrity-test records from Oct 12 2026 sat
    in both indexes with no ledger record anywhere (live ledger + 46
    archives searched); pruning them took both indexes from healthy:false
    to healthy:true with no re-embedding and no service restart.
    """
    report: dict = {"vector": {}, "bm25": {}, "health": {}, "ok": False}
    if not VECTOR_AVAILABLE and not BM25_AVAILABLE:
        report["error"] = "no retrieval indexes available (need faiss-cpu, rank_bm25)"
        report["health"] = index_health()
        return report
    if VECTOR_AVAILABLE:
        report["vector"] = _prune_vector_index(max_attempts)
    if BM25_AVAILABLE:
        report["bm25"] = _prune_bm25_index(max_attempts)
    report["health"] = index_health()
    # ok means the pruned indexes are now healthy. The graph index is not
    # pruned (it has no ledger drift by construction), so a missing graph
    # does not fail the prune itself; overall store health is in health.
    # An absent index has no stale pointers, so it counts as pruned.
    report["ok"] = all(
        report["health"]["indexes"][key].get("missing_from_ledger", 0) == 0
        for key in ("vector", "bm25") if report[key]
    )
    return report


def recall_semantic(query: str, k: int = 5, topic: str | None = None,
                    tags: list[str] | None = None,
                    strict: bool = False) -> list[dict]:
    """Semantic search using vector embeddings.

    The vector index and the ledger can disagree: the index is append-only and
    the ledger is not, so a compaction or truncation leaves index entries
    pointing at records that no longer exist. The previous implementation looked
    content up by scanning the ledger for each hit and silently dropped every
    entry it could not resolve, so a store with 2,681 vectors and 371 live
    records returned zero results while reporting no error. Callers could not
    distinguish "nothing matches" from "the index is stale".

    Now the desync is measured and returned as a `_index_drift` diagnostic on
    every result, and `strict=True` turns a drifted store into a loud error
    instead of a short list.
    """
    if not VECTOR_AVAILABLE:
        return [{"error": "Vector dependencies not installed"}]

    embedder = _get_embedder()
    index = _get_vector_index()
    meta = _load_vector_meta()

    if index.ntotal == 0:
        return []

    drift = _index_drift("vector", meta, index_ntotal=int(index.ntotal))

    if strict and drift["missing_from_ledger"]:
        raise IndexDriftError(
            f"vector index holds {drift['indexed']} entries but "
            f"{drift['missing_from_ledger']} of them have no ledger record; "
            f"only {drift['resolvable']} are retrievable. "
            f"Run rebuild_vectors() to reindex from the ledger.")

    by_id = _ledger_remember_by_id()

    # Encode query
    query_embedding = embedder.encode([query], convert_to_numpy=True)[0]
    query_embedding = _normalize(query_embedding.reshape(1, -1)).astype(np.float32)

    # Oversample hard: filtering and orphan-skipping both discard candidates, so
    # asking for exactly k can leave far fewer than k usable hits.
    search_k = min(max(k * 10, 50), index.ntotal)
    scores, indices = index.search(query_embedding, search_k)

    results = []
    for score, idx in zip(scores[0], indices[0]):
        if idx == -1:
            continue
        if idx >= len(meta):
            # Index and metadata disagree with each other, which is a different
            # and worse failure than ledger drift. Surface it rather than
            # indexing past the end of the list.
            drift.setdefault("meta_out_of_range", 0)
            drift["meta_out_of_range"] += 1
            continue
        m = meta[idx]

        # Apply filters
        if topic and topic.lower() not in m.get("topic", "").lower():
            continue
        if tags and not any(t in m.get("tags", []) for t in tags):
            continue

        # Resolve content from the ledger. An index entry with no ledger record
        # is a stale pointer, counted in the diagnostic rather than dropped in
        # silence.
        full_rec = by_id.get(m["id"])
        if full_rec is None:
            drift["dropped_orphans"] = drift.get("dropped_orphans", 0) + 1
            continue

        results.append({
            "score": float(score),
            "id": m["id"],
            "ts": m["ts"],
            "topic": m["topic"],
            "tags": m["tags"],
            "priority": m["priority"],
            # The epistemic label travels with the result. A search that resolves
            # the claim but drops its kind returns fiction indistinguishably from
            # fact, which defeats the point of labelling it at write time.
            "epistemic_status": full_rec.get("epistemic_status") or UNLABELED,
            "confidence": full_rec.get("confidence"),
            "source": full_rec.get("source"),
            **_recall_content_fields(full_rec.get("content", "")),
        })

        if len(results) >= k:
            break

    for r in results:
        r["_index_drift"] = drift
    if results:
        results[0]["_index_drift"]["returned"] = len(results)
    return results


# =============================================================================
# Chronological recall (BEAM 100K event_ordering)
# =============================================================================
#
# The defect: the evidence for "in what order did I bring up X?" is 3-14
# turns scattered across a ~290-turn conversation. A single verbatim
# similarity query at k=10 finds almost none of it (recall 7.9% on the BEAM
# 100K event_ordering set), and what it does find comes back in similarity
# order, not time order, so the reader cannot reconstruct a sequence. The
# harness-only re-test proved k=40 + chronological sort is a real partial
# lever (nugget 7.8 -> 17.5, recall 7.9% -> 27.4%), with the honest caveat
# that ~73% of the evidence is still missing at k=40 and a bigger k adds
# noise that worsened 3 questions despite retrieving more evidence.
#
# Ordering key: ledger sequence. _load_ledger() returns the live ledger plus
# its rotated archives oldest first, so a record's position among the
# grounded `remember` records IS the order the turns were stored in, which
# for a conversation ingested in turn order is the conversation's own order.
# Verified on a real BEAM store (mem20-store-100K_1, 190 records): the
# parsed turn ids rise strictly with ledger position, while the stored
# `ts` is only the ingestion timestamp (all 190 within seconds on
# 2026-11-29) and the stored date anchor is present on 3 of 188 turn
# records — neither can order the conversation. The date is therefore never
# used for ordering; it is reported as metadata only. A turn with no date
# anchor, and a turn with no storage prefix at all, still orders correctly
# because the ledger sequence is always present. No re-ingest is needed:
# the sequence and the turn id both come from what is already stored.
CHRONOLOGICAL_MIN_K = 40
CHRONOLOGICAL_MAX_K = 50

# Stored turn prefix: "[<size>-<conv> T<id> <date>] <role>: <text>". The date
# is often absent ("[100K-1 T1 ]"), so the date group is optional and may be
# empty; the turn id is always present when the prefix is.
_TURN_PREFIX_RE = re.compile(r"^\[([^\]]*?)\s+T(\d+)(?:\s+([^\]]*))?\]")


def parse_stored_turn(content: str) -> dict:
    """Parse the storage prefix of a stored turn, if it has one.

    Returns {"conversation": str | None, "turn_id": int | None,
    "turn_date": str | None}. A turn with no prefix, or a prefix with no
    date, is not an error: the missing fields are None and the caller orders
    by ledger sequence instead.
    """
    m = _TURN_PREFIX_RE.match((content or "").strip())
    if not m:
        return {"conversation": None, "turn_id": None, "turn_date": None}
    date = (m.group(3) or "").strip()
    return {"conversation": m.group(1).strip() or None,
            "turn_id": int(m.group(2)),
            "turn_date": date or None}


# Role label of a stored turn: "[<size>-<conv> T<id> <date>] <role>: <text>"
# (the BEAM ingest shape) or a bare "<role>: ..." label at the start.
# Returns "user", "assistant", "system", or None when the stored fact
# carries no role label at all (most non-conversation facts).
_STORED_ROLE_RE = re.compile(r"\] (user|assistant|system):", re.IGNORECASE)
_BARE_ROLE_RE = re.compile(r"^(user|assistant|system)\s*:", re.IGNORECASE)


def parse_stored_role(content: str) -> str | None:
    """The speaker role a stored fact claims, or None when it claims none.

    The label is the ingest label, not a verified speaker: the BEAM data
    itself files some assistant acknowledgements as user turns (see the
    standing-instruction notes above), so the label is wrong exactly
    where the underlying data is wrong. That imperfection is shared
    between the offline measurement and this implementation — the v3
    analysis measured the user-only gain using this same label, so a
    mode that filters on it reproduces the measured numbers rather than
    an idealised version of them. A fact with no label is reported as
    None, never guessed: the own_mentions filter keeps such facts (it
    only drops facts positively labelled as a non-user role), because
    most stored facts are not conversation turns at all.
    """
    text = (content or "").strip()
    m = _STORED_ROLE_RE.search(text)
    if m:
        return m.group(1).lower()
    m = _BARE_ROLE_RE.match(text)
    if m:
        return m.group(1).lower()
    return None


# Stopwords for the own_mentions BM25 query — the exact list the BEAM
# 100K v3 offline analysis measured with (~/workspace/benchmarks/beam/
# retest_100k_v3/ANALYSIS.md, candidate (e6)). It is the question's
# scaffolding, not its topic: generic words ("in", "what", "order",
# "did", "I"), the ordering verbs ("bring", "brought", "walk", "list"),
# the word "aspects" itself, and the number words. The topic words
# ("budget", "tracker", "patent", "triangles") are NOT in this list —
# they are the content words that survive. A query token shorter than 3
# characters is dropped alongside (content_words, below), matching the
# analyst's rule. Do not extend this list casually: every word added
# here is a word the BM25 half can no longer match on, and the measured
# 52.6% recall at k=40 was produced with exactly this set.
CONTENT_WORD_STOPWORDS = frozenset("""
a an the and or of to in on for with by at from as is are was were be been
being i you he she it we they me my your his her our their this that these
those there here what which who whom when where why how can could would
should will shall may might do does did done have has had list walk through
order brought up different aspects across conversations chats conversation
chat mention only items five four three two six seven eight nine ten eleven
twelve first throughout using related during our
""".split())


def content_words(query: str) -> list[str]:
    """The query's content words: BM25 tokens minus stopwords, length >= 3.

    This is the query the own_mentions mode feeds the BM25 half. The
    verbatim question ("In what order did I bring up different aspects
    of my personal budget tracker") reduces to its topic words
    (["bring", "personal", "budget", "tracker"]) — the stopwords add
    nothing but noise to BM25 here: content-words-only beat verbatim at
    the same k in the offline analysis (38.4% vs 29.5% @ k=40, all
    roles; 52.6% vs 44.7% user-only). Returns [] when the query has no
    content word at all; the caller falls back to the verbatim query
    then, rather than scoring every fact 0 and returning an arbitrary
    tie order.
    """
    return [t for t in _bm25_tokens(query or "")
            if t not in CONTENT_WORD_STOPWORDS and len(t) >= 3]


def _ledger_sequence_by_id() -> dict:
    """Ledger position of every grounded `remember` record, oldest first.

    Position 0 is the oldest stored fact. Because the ledger is append-only
    in store order, this is the stored sequence of the conversation, and it
    exists for every fact including turns with no date anchor and turns with
    no storage prefix at all.
    """
    out = {}
    for seq, r in enumerate(_load_ledger()):
        if r.get("action") == "remember" and r.get("id"):
            out[r["id"]] = seq
    return out


def _annotate_ordering(results: list[dict]) -> list[dict]:
    """Annotate every result with ordering metadata from the ledger.

    Additive keys only: sequence / event_sequence (ledger position — the
    two are the same number by construction, since remember() stores the
    ledger position as event_sequence), session_id, turn_id, turn_date,
    event_date, valid_from, valid_to, superseded_by, role. Values come
    from the ledger record where a real field exists (event_date,
    valid_from, valid_to, superseded_by, session_id, turn_id, role) and
    from parsing the stored content prefix only where no field exists
    (session_id falls back to the parsed conversation, turn_id/turn_date
    to the parsed prefix). Nothing else about the result is changed, so
    this is safe to run on every mode's results, including the default
    mode that previously carried none of these keys.
    """
    seq_by_id = _ledger_sequence_by_id()
    by_id = _ledger_remember_by_id()
    for r in results:
        if not isinstance(r, dict) or "error" in r:
            continue
        rec = by_id.get(r.get("id")) or {}
        turn = parse_stored_turn(r.get("content", ""))
        seq = seq_by_id.get(r.get("id"))
        if seq is None and rec.get("event_sequence") is not None:
            seq = rec.get("event_sequence")
        r["sequence"] = seq
        r["event_sequence"] = seq
        r["session_id"] = rec.get("session_id") or turn["conversation"]
        r["turn_id"] = (rec.get("turn_id") if rec.get("turn_id") is not None
                        else turn["turn_id"])
        r["turn_date"] = turn["turn_date"]
        event_date = _event_date_of(rec) if rec else None
        r["event_date"] = event_date if event_date is not None else turn["turn_date"]
        r["valid_from"] = rec.get("valid_from")
        r["valid_to"] = rec.get("valid_to")
        r["superseded_by"] = rec.get("superseded_by")
        r["role"] = rec.get("role") or parse_stored_role(r.get("content", ""))
    return results


# Preference boost (MemBench implicit-preference aggregation): a fixed
# additive bonus applied to the RRF score of preference-tagged candidates
# when — and only when — the query is preference-seeking (see
# detect_preference_query in temporal_ingest). 0.005 on the RRF scale,
# where a rank-1 hit in both halves scores ~0.016 and the gap between
# adjacent ranks is ~0.0003: large enough to lift a tagged fact a few
# ranks over a near-tied untagged fact, far too small to outrank a much
# stronger match. The value is a stated constant, not tuned to any
# benchmark. When the query is not preference-seeking the boost is
# exactly 0.0 and the fused scores are byte-identical to before.
PREFERENCE_BOOST = 0.005
PREFERENCE_TAG = "preference"


def _bm25_top(query_text: str, limit: int, topic: str | None,
              tags: list[str] | None,
              role_filter: str | None = None) -> list[dict]:
    """BM25-only top-`limit` facts for a query string, in BM25-score order.

    The BM25 half of hybrid recall, factored out so a mode that runs
    several BM25 queries (instruction_guided) can reuse it instead of
    duplicating the index/score/filter loop. Returns the same result
    dicts the inline block used to build (score, id, ts, topic, tags,
    priority, epistemic_status, confidence, source, content,
    _bm25_score). A failure prints the same warning the inline block
    printed and returns the candidates collected so far (possibly []),
    never raises. `role_filter="user"` keeps only facts positively
    labelled as the user role or unlabelled ones — the own_mentions
    rule, applied here so the caller does not re-implement it.
    """
    results: list[dict] = []
    if not BM25_AVAILABLE:
        return results
    try:
        bm25 = _get_bm25_index()
        if bm25 is None:
            return results
        corpus = _load_bm25_corpus()
        scores = bm25.get_scores(_bm25_tokens(query_text))
        top_indices = np.argsort(scores)[::-1][:limit]
        by_id = _ledger_remember_by_id()
        for idx in top_indices:
            if idx >= len(corpus):
                continue
            m = corpus[idx]
            if topic and topic.lower() not in m.get("topic", "").lower():
                continue
            if tags and not any(t in m.get("tags", []) for t in tags):
                continue
            full_rec = by_id.get(m["id"])
            if full_rec:
                if role_filter == "user" and parse_stored_role(
                        full_rec.get("content", "")) not in ("user", None):
                    continue
                results.append({
                    "score": float(scores[idx]),
                    "id": m["id"],
                    "ts": m["ts"],
                    "topic": m["topic"],
                    "tags": m["tags"],
                    "priority": m["priority"],
                    # Both halves of the fusion must carry the label, or
                    # a BM25-only hit would lose it while a vector hit kept it.
                    "epistemic_status": full_rec.get("epistemic_status") or UNLABELED,
                    "confidence": full_rec.get("confidence"),
                    "source": full_rec.get("source"),
                    **_recall_content_fields(full_rec.get("content", "")),
                    "_bm25_score": float(scores[idx]),
                })
    except Exception as e:
        # A bare `pass` here hid a NameError on np.argsort for months: the
        # BM25 half died on every query and hybrid search returned [] while
        # looking healthy. Record the failure so it is visible.
        bm25_error = f"{type(e).__name__}: {e}"
        print(f"Warning: BM25 half of hybrid recall failed: {bm25_error}",
              file=sys.stderr)
    return results


def _recall_instruction_guided(query: str, k: int, topic: str | None,
                               tags: list[str] | None) -> list[dict]:
    """Content recall guided by the standing instructions (see recall_hybrid).

    Fetches the standing instructions first, then runs one BM25-only
    content-word query for the question alone and one more per retrieved
    rule for question + rule text, and returns the deduplicated union —
    base query first, then one rule query at a time in rule order
    (oldest rule first). The rule text is stripped to its speakable body
    before it joins the query, so storage prefixes and the "->->"
    annotation never become query tokens. A fact found by more than one
    query is kept once, at its first (highest) position. The score on
    each result is its raw BM25 score from the query that found it: the
    per-query scores are not commensurate across queries, so no fused
    score is invented. The vector half and the cross-encoder are both
    skipped (see the recall_hybrid docstring for the measurement).
    When the store holds no standing instruction the mode degrades to a
    single BM25-only content-word query for the question alone, and the
    report says rules_used 0 rather than pretending otherwise.
    """
    if not BM25_AVAILABLE:
        return [{"error": "No search dependencies installed"}]
    rules = recall_standing_instructions(k=k, topic=topic, tags=tags)
    rule_bodies = [standing_instruction_body(r.get("content", ""))
                   for r in rules]
    queries = [query] + [f"{query} {body}" for body in rule_bodies
                         if body.strip()]
    seen: set[str] = set()
    merged: list[dict] = []
    per_query_counts: list[int] = []
    for qi, qtext in enumerate(queries):
        words = content_words(qtext)
        bm25_query = " ".join(words) if words else qtext
        found = _bm25_top(bm25_query, k, topic, tags)
        per_query_counts.append(len(found))
        for rank, r in enumerate(found):
            if r["id"] in seen:
                continue
            seen.add(r["id"])
            merged.append({
                "score": r["_bm25_score"],
                "id": r["id"],
                "ts": r["ts"],
                "topic": r["topic"],
                "tags": r["tags"],
                "priority": r["priority"],
                "epistemic_status": r["epistemic_status"],
                "confidence": r["confidence"],
                "source": r["source"],
                "content": r["content"],
                "content_truncated": r.get("content_truncated", False),
                "content_length": r.get("content_length", len(r["content"])),
                "standing_instruction": STANDING_INSTRUCTION_TAG in (r.get("tags") or []),
                "_vector_rank": float("inf"),
                "_bm25_rank": rank,
                "_ce_score": None,
                "_guided_query": qi,
            })
    retrieval = {
        "mode": "instruction_guided",
        "vector_ran": False,
        "bm25_ran": True,
        "vector_error": None,
        "vector_available": VECTOR_AVAILABLE,
        "bm25_available": BM25_AVAILABLE,
        "degraded_to": "bm25_only",
        "cross_encoder": False,
        "cross_encoder_error": None,
        "embedder_backend": embedder_backend(),
        "selection": "bm25_only",
        "instruction_guided": True,
        "rules_used": len(rules),
        "queries": len(queries),
        "bm25_query": " ".join(content_words(query)) or query,
        "per_query_k": k,
        "per_query_counts": per_query_counts,
    }
    for r in merged:
        r["_retrieval"] = retrieval
    return merged


def recall_hybrid(query: str, k: int = 5, topic: str | None = None,
                  tags: list[str] | None = None, alpha: float = 0.5,
                  instructions_only: bool = False,
                  chronological: bool = False,
                  own_mentions: bool = False,
                  instruction_guided: bool = False,
                  event_date_from: str | None = None,
                  event_date_to: str | None = None,
                  date_from: str | None = None,
                  date_to: str | None = None,
                  time_aware: bool = False) -> list[dict]:
    """Hybrid search using both vector (semantic) and BM25 (keyword) search with RRF fusion.

    Args:
        query: Search query
        k: Number of results
        topic: Filter by topic
        tags: Filter by tags
        alpha: Weight for vector search (1-alpha for BM25). 0.5 = equal weight.
        instructions_only: When True, ignore similarity entirely and return
            the standing instructions (facts tagged at ingest) for the topic,
            oldest first. A standing rule is retrievable by type even when
            the question shares none of its words, which is exactly the case
            similarity search cannot solve. Defaults to False: with no
            parameter, behaviour is exactly as before. Takes precedence over
            chronological: its results are already oldest first.
        chronological: When True, retrieve for event ordering: the effective
            breadth is at least CHRONOLOGICAL_MIN_K (40) facts — the breadth
            the BEAM re-test showed actually surfaces scattered evidence —
            and at most CHRONOLOGICAL_MAX_K (50), and the returned facts are
            sorted oldest first by ledger sequence, not by similarity score.
            A k above 40 raises the breadth up to the 50 ceiling; a k below
            40 is raised to 40. Each result carries "sequence" (ledger
            position), "turn_id" and "turn_date" parsed from the stored
            prefix (either None when the stored turn has none), so a reader
            can see the order and use it. The similarity scores are
            preserved: the mode changes which facts are selected and the
            order they are returned in, not how they are scored. Cross-encoder
            reranking, when enabled, still selects the candidates; only the
            final order is chronological. Defaults to False: with no
            parameter, behaviour is exactly as before.
        own_mentions: When True, restrict the recall corpus to user-role
            facts and feed the BM25 half the query's content words only
            (see content_words) — and select by the BM25 half ALONE. The
            vector half is skipped in this mode, deliberately: the v3
            re-test measured it on the same 40 BEAM ordering questions
            (BM25-alone on the live persisted index 0.5235 vs the hybrid
            with the vector half fused in 0.4105 — the vector half costs
            11.3 points of recall here, because the verbatim-query
            semantic ranking pushes BM25's content-word matches down).
            The cross-encoder is likewise skipped in this mode, so a
            verbatim-query semantic rerank cannot reintroduce the signal
            the measurement showed costs recall. The skip is load-bearing,
            not belt-and-braces: the cross-encoder is inert in the local
            mem20-venv (CROSS_ENCODER_AVAILABLE is False there), but the
            deployed jnet1 venv DOES run it for plain calls (livecheck:
            CE ~0.9995 blending into plain-call scores, CE None in this
            mode), so without the skip it would re-order this mode's
            selection on the deployed server too. Its effect there is
            unmeasured — the local diagnostic could not measure it — and
            the mode's measured selection is BM25 alone.
            This is the BEAM 100K v3 measured gain: all 230/230
            event_ordering source turns are user turns, while assistant
            turns are half the corpus and never evidence, so searching
            them only lets them outrank true sources; and stopwords add
            nothing but noise to BM25. Measured offline (BM25-only
            replication, same k=40): recall 26.9% -> 52.6%, hit
            75% -> 95%; the live BM25-alone selection reproduces that
            number on the persisted index (0.5235, same 40 questions).
            GATE: explicit opt-in only, never the default, never
            auto-triggered by any heuristic in this engine — the caller
            passes the flag, and must pass it only for questions about
            what the USER said or did (first-person ordering questions:
            all 40/40 BEAM ordering questions contain "I"). It is wrong
            for any question that needs assistant turns ("we discussed",
            "what did you tell me"), and the engine cannot infer the
            question's intent from its wording — a third-person phrasing
            ("what did the user say") is still user-only-correct, so no
            token check is attempted. A fact with no role label is kept
            (only facts positively labelled as a non-user role are
            dropped), so non-conversation facts are unaffected. Takes
            effect with or without chronological; the measured
            combination is chronological=True + own_mentions=True.
            Defaults to False: with no parameter, behaviour is exactly
            as before.
        instruction_guided: When True, retrieve the content for a
            question through the standing instructions it must satisfy.
            The mode first fetches the standing instructions
            (recall_standing_instructions, oldest first), then runs a
            BM25-only content-word query for the question alone and one
            more per retrieved rule for question + rule text, and returns
            the deduplicated union — base query first, then one rule
            query at a time in rule order. The vector half is skipped
            and the cross-encoder with it: the BEAM instruction set
            measured the default hybrid at 0.176 material recall against
            0.286 for BM25-only verbatim and 0.238 for BM25-only content
            words, so the fusion dilutes here exactly as it did for
            ordering. Expanding with ALL the rules in one bag is worse
            still (0.149) — the wrong rules' words pull in wrong turns —
            so the expansion is one query per rule, never a single
            concatenated query; and no applicability matcher is
            attempted, because word overlap picks the applicable rule
            only 14/40 times (19/40 questions share no content word
            with any retrieved rule). Both roles are searched: the
            material a rule demands (a version number, an error code, a
            narrator name) usually sits in an assistant turn, so the
            own_mentions user-only filter would be wrong here. When the
            store holds no standing instruction the mode degrades to a
            single BM25-only content-word query (rules_used 0 in the
            report). Measured offline on the BEAM 100K instruction set
            (frozen material-turn ground truth): material recall
            0.176 -> 0.537, hit 5/21 -> 18/21 at k=10 per query.
            GATE: explicit opt-in only, never the default. Takes
            precedence over chronological (the union is similarity
            ordered per query, not ledger ordered); instructions_only
            still takes precedence over it. Defaults to False: with no
            parameter, behaviour is exactly as before.
        event_date_from / event_date_to: YYYY-MM-DD bounds filtering
            candidates by event_date (stored event_date, else the
            declared valid_from date, else the stored-turn date, else
            the ingestion date) BEFORE the top-k cut, so a date range
            narrows the pool instead of filtering an already-cut top-k.
            In default mode the vector/BM25 windows are widened when a
            range is given, so in-range facts below the ordinary
            similarity cut can still surface; the pool is still a
            window over the fused ranking, not an exhaustive scan, and
            the retrieval report says how many candidates the filter
            removed. date_from / date_to are aliases for the same
            bounds; the canonical names win when both are given.
            Unparseable bounds, or from > to, raise ValueError — never
            silently ignored. Defaults to None: no filtering.
        time_aware: When True and the query is an ORDERING query
            (detect_ordering_query: "order", "sequence", "timeline", or
            "in what order"), force chronological=True with effective
            k=45, sorted ascending by event_sequence. Temporal-arithmetic
            questions ("how many days between X and Y", "when did I
            start X") are NOT forced: the BEAM 100K v6 retest measured
            forcing them at 5.0 vs 16.9 for plain k=40, so forcing is
            ordering-only by design. time_aware=False changes nothing;
            a non-ordering query with time_aware=True also changes
            nothing. Takes effect only on the main fused
            path: instructions_only and instruction_guided keep their
            existing precedence.

    Every returned result — in every mode, not just chronological —
    carries ordering metadata annotated from the ledger: sequence,
    event_sequence, session_id, turn_id, turn_date, event_date,
    valid_from, valid_to, superseded_by, role (see _annotate_ordering).
    Only additive keys: the default-mode result shape is otherwise
    identical.

    Preference boost: when the query is preference-seeking
    (detect_preference_query: recommend/suggest/habit/routine/usually/
    prefer/preference/likes/dislikes/favourite/favorite, "what do I
    usually", "what should I"), preference-tagged candidates get a fixed
    +PREFERENCE_BOOST (0.005) on their RRF score before the top-k cut,
    so a consistent user preference outranks a casual one-off mention it
    nearly ties with. On any other query the boost is exactly zero and
    the scores are unchanged. The retrieval report carries
    preference_boost_applied / preference_boost / preference_boosted.
    The boost applies on the main fused path only, not to the
    instruction_guided BM25-only union or the instructions_only list.

    Superseded-fact exclusion (BEAM v7, Jesse Dec 3 2026): hybrid recall
    never returns a superseded or expired fact — not even labelled with
    [HISTORICAL / OVERWRITTEN]. A superseded fact is one stamped
    superseded_by, named by a supersede marker row, carrying the
    [SUPERSEEDED] content marker, or whose valid_to has passed (see
    _record_is_superseded). The exclusion runs BEFORE the cross-encoder
    rerank and the top-k cut, so the next-best live fact fills the slot
    and a k=10 call still returns 10 live facts. The count is reported
    on the retrieval report as superseded_excluded. recall_at() is
    untouched: as-of queries still return history, and the [HISTORICAL]
    label in _fact_line survives for exactly those history paths.
    Standing-instruction and instruction-guided modes exclude the same
    way. One guardrail this imposes on ingest, not on this function:
    only a genuine update may stamp a fact superseded (exact update_key
    or same entity + same attribute, different value, as
    store_with_update_check enforces). A contradiction pair — two
    statements that merely disagree, with no update event — must never
    be stamped, because the contradiction ability depends on seeing both
    sides; exclusion here would hide the disagreement instead of
    resolving it.

    Returns:
        List of results with combined scores.
    """
    if event_date_from is None:
        event_date_from = date_from
    if event_date_to is None:
        event_date_to = date_to
    date_from_d = _parse_event_date_filter(event_date_from, "event_date_from")
    date_to_d = _parse_event_date_filter(event_date_to, "event_date_to")
    if date_from_d is not None and date_to_d is not None and date_from_d > date_to_d:
        raise ValueError(
            f"event_date_from {event_date_from} is after event_date_to "
            f"{event_date_to}; a date range must run forward")

    # Ledger records for the exclusion check, loaded once: id -> record
    # for the supersession signals, plus the marker-row superseded set.
    _excl_by_id = _ledger_remember_by_id()
    _excl_superseded_ids = set(_correction_axes(_load_ledger())[0])

    def _in_event_range(result: dict) -> bool:
        if date_from_d is None and date_to_d is None:
            return True
        rec_date = result.get("event_date")
        if rec_date is None:
            rec_date = (result.get("valid_from") or result.get("ts") or "")[:10] or None
        if rec_date is None:
            return False
        try:
            day = datetime.strptime(rec_date, "%Y-%m-%d").date()
        except ValueError:
            return False
        if date_from_d is not None and day < date_from_d:
            return False
        if date_to_d is not None and day > date_to_d:
            return False
        return True

    if instructions_only:
        listed = recall_standing_instructions(k=k, topic=topic, tags=tags)
        listed, _n_dropped = _drop_superseded(
            listed, _excl_by_id, _excl_superseded_ids)
        for r in listed:
            if isinstance(r.get("_retrieval"), dict):
                r["_retrieval"]["superseded_excluded"] = _n_dropped
        return _annotate_ordering(listed)

    if instruction_guided:
        guided = _annotate_ordering(
            _recall_instruction_guided(query, k, topic, tags))
        guided, _n_dropped = _drop_superseded(
            guided, _excl_by_id, _excl_superseded_ids)
        if date_from_d is not None or date_to_d is not None:
            guided = [r for r in guided if _in_event_range(r)]
        for r in guided:
            if isinstance(r.get("_retrieval"), dict):
                r["_retrieval"]["superseded_excluded"] = _n_dropped
        return guided

    # time_aware routing: an ORDERING question is retrieved as a
    # chronological one (effective k 45, oldest first by event_sequence),
    # whether or not the caller set chronological. A temporal-arithmetic
    # question ("how many days between X and Y") is NOT forced: the BEAM
    # 100K v6 retest measured forcing it at 5.0 vs 16.9 for plain k=40,
    # so forcing is ordering-only (detect_ordering_query), while
    # detect_time_query stays the broad classifier for reporting. A
    # non-ordering query is untouched. The detectors live in
    # temporal_ingest (deterministic, no LLM); the import is lazy so
    # this module has no import-time cycle with it.
    time_query = False
    ordering_query = False
    forced_chronological = False
    if time_aware:
        try:
            from temporal_ingest import (
                detect_ordering_query as _doq, detect_time_query as _dtq)
        except ImportError:
            try:
                from memory_engine.temporal_ingest import (
                    detect_ordering_query as _doq,
                    detect_time_query as _dtq)
            except ImportError:
                # The detectors are missing: fail closed (no forcing)
                # and say so, rather than breaking hybrid recall
                # entirely.
                print("Warning: detect_time_query unavailable; "
                      "time_aware routing disabled", file=sys.stderr)
                _dtq = lambda q: False
                _doq = lambda q: False
        time_query = bool(_dtq(query))
        ordering_query = bool(_doq(query))
        if ordering_query:
            chronological = True
            forced_chronological = True

    # Chronological mode retrieves wider than the requested k (the evidence
    # for an ordering question is scattered; k=10 cannot name it) but never
    # wider than the ceiling. In default mode this is exactly k, so the
    # retrieval below is unchanged. A time_aware-forced chronological call
    # retrieves at exactly 45 — the routed breadth for ordering queries.
    retrieval_k = k
    if chronological:
        retrieval_k = min(max(k, CHRONOLOGICAL_MIN_K), CHRONOLOGICAL_MAX_K)
    if forced_chronological:
        retrieval_k = 45

    # A date range narrows the pool instead of filtering an already-cut
    # top-k, so the retrieval windows widen while a range is active: the
    # vector half and the BM25 half both look further down their rankings
    # for in-range facts. The pool is still windowed, not an exhaustive
    # scan — a fact ranked below the widened window by both halves cannot
    # surface — and the retrieval report says how many candidates the
    # filter removed.
    date_filter_active = date_from_d is not None or date_to_d is not None
    vector_k = max(retrieval_k * 3, 30)
    bm25_limit = retrieval_k * (6 if own_mentions else 3)
    if date_filter_active and not chronological:
        vector_k = max(retrieval_k * 10, 100)
        bm25_limit = retrieval_k * 10

    # own_mentions mode: the BM25 half runs on the query's content words
    # only (stopwords stripped — they add nothing but noise to BM25), and
    # both halves are restricted to user-role facts further below. The
    # vector half and the cross-encoder still see the verbatim query:
    # they are semantic, and stripping the question down to keywords
    # would change what they match. When the query has no content word
    # at all, fall back to the verbatim query rather than scoring every
    # fact 0 and returning an arbitrary tie order.
    bm25_query = query
    if own_mentions:
        words = content_words(query)
        if words:
            bm25_query = " ".join(words)

    if not VECTOR_AVAILABLE and not BM25_AVAILABLE:
        return [{"error": "No search dependencies installed"}]

    # Vector search. A drifted vector index used to be swallowed by the bare
    # except here, so hybrid recall quietly degraded to BM25-only while the
    # caller believed both halves ran. Capture the drift instead.
    #
    # own_mentions skips this half entirely (see the docstring): the
    # verbatim-query semantic ranking fused in by RRF costs 11.3 points
    # of recall on the BEAM ordering set (0.5235 BM25-alone vs 0.4105
    # hybrid, same 40 questions), so the mode selects by BM25 alone.
    vector_results = []
    vector_error = None
    if VECTOR_AVAILABLE and not own_mentions:
        try:
            vector_results = recall_semantic(query, vector_k, topic, tags)
        except IndexDriftError as e:
            vector_error = str(e)
        except Exception as e:
            vector_error = f"{type(e).__name__}: {e}"

    # BM25 search. In own_mentions mode the window is doubled: the role
    # filter drops roughly half the corpus (the assistant turns), and
    # cutting at retrieval_k*3 first could leave fewer than retrieval_k
    # user facts to fuse. The wider window costs nothing — it is a slice
    # of an already-computed score array.
    bm25_results = _bm25_top(
        bm25_query, bm25_limit,
        topic, tags, role_filter="user" if own_mentions else None)
    
    # Reciprocal Rank Fusion (RRF)
    # Combine vector and BM25 results
    all_results = {}
    
    # Add vector results with ranks
    for rank, r in enumerate(vector_results):
        rid = r["id"]
        if rid not in all_results:
            all_results[rid] = {**r, "_vector_rank": rank, "_bm25_rank": float('inf')}
        else:
            all_results[rid]["_vector_rank"] = rank
    
    # Add BM25 results with ranks
    for rank, r in enumerate(bm25_results):
        rid = r["id"]
        if rid not in all_results:
            all_results[rid] = {**r, "_vector_rank": float('inf'), "_bm25_rank": rank}
        else:
            all_results[rid]["_bm25_rank"] = rank
            all_results[rid]["_bm25_score"] = r.get("_bm25_score", 0)
    
    # Calculate RRF scores
    k_rrf = 60  # RRF constant
    for rid, r in all_results.items():
        vector_rank = r.get("_vector_rank", float('inf'))
        bm25_rank = r.get("_bm25_rank", float('inf'))

        vector_score = 1.0 / (k_rrf + vector_rank + 1) if vector_rank != float('inf') else 0
        bm25_score = 1.0 / (k_rrf + bm25_rank + 1) if bm25_rank != float('inf') else 0

        r["_rrf_score"] = alpha * vector_score + (1 - alpha) * bm25_score

    # Preference boost (MemBench): on a preference-seeking query only,
    # preference-tagged candidates get +PREFERENCE_BOOST on their RRF
    # score before the top-k cut, so a consistent preference outranks a
    # casual one-off mention it nearly ties with. On any other query the
    # boost is exactly zero — this block does not run at all — so default
    # recall scores are unchanged.
    preference_boost_applied = False
    preference_boosted = 0
    try:
        from temporal_ingest import (
            detect_preference_query as _dpq)
    except ImportError:
        try:
            from memory_engine.temporal_ingest import (
                detect_preference_query as _dpq)
        except ImportError:
            # The detector is missing: fail closed (no boost) and say
            # so, rather than breaking hybrid recall entirely.
            print("Warning: detect_preference_query unavailable; "
                  "preference boost disabled", file=sys.stderr)
            _dpq = lambda q: False
    if _dpq(query):
        preference_boost_applied = True
        for r in all_results.values():
            if PREFERENCE_TAG in (r.get("tags") or []):
                r["_rrf_score"] = r["_rrf_score"] + PREFERENCE_BOOST
                r["_preference_boost"] = PREFERENCE_BOOST
                preference_boosted += 1

    # Sort by RRF score
    sorted_results = sorted(all_results.values(), key=lambda x: x["_rrf_score"], reverse=True)

    # Superseded/expired facts never reach the reranker or the top-k cut:
    # dropping them here (rather than after the cut) lets the next-best
    # live fact fill the slot.
    sorted_results, superseded_excluded = _drop_superseded(
        sorted_results, _excl_by_id, _excl_superseded_ids)

    # Optional cross-encoder reranking. Skipped in own_mentions mode: the
    # mode selects by BM25 alone (see the vector-half note above), and a
    # verbatim-query semantic rerank would reintroduce the signal the
    # measurement showed costs recall. The guard matters on the deployed
    # server, where the cross-encoder DOES run for plain calls (it is
    # inert only in the local mem20-venv, where CROSS_ENCODER_AVAILABLE
    # is False) — without it, the deployed reranker would re-order this
    # mode's selection too.
    #
    # Two properties are load-bearing here and were both missing before:
    #
    #   * EVERY candidate is reranked before the top-k cut. Blending only a
    #     k*2 window left the rest on the raw RRF scale, so an unblended
    #     candidate could outrank a blended one and the reranker could push the
    #     best results out of the returned window.
    #   * The raw logits are squashed with a sigmoid. ms-marco emits values
    #     around -11..+3, which are not commensurate with RRF (~0.016): adding
    #     them raw inverted the ordering. The squashed value lives in (0, 1) and
    #     blends safely. The raw logit is kept as `_ce_logit` for diagnostics.
    #
    # A failure reverts atomically: no candidate is left half-scored, and the
    # reason is reported on `_retrieval.cross_encoder_error`.
    cross_encoder_error = None
    cross_encoder_applied = False
    if USE_CROSS_ENCODER and sorted_results and not own_mentions:
        mutated = []
        try:
            cross_encoder = _get_cross_encoder()
            pairs = [(query, r["content"]) for r in sorted_results]
            raw_scores = [float(x) for x in cross_encoder.predict(pairs)]
            if len(raw_scores) != len(pairs):
                raise ValueError(
                    f"cross-encoder returned {len(raw_scores)} scores for "
                    f"{len(pairs)} pairs")
            for r, logit in zip(sorted_results, raw_scores):
                squashed = 1.0 / (1.0 + math.exp(-max(-60.0, min(60.0, logit))))
                mutated.append(r)
                r["_ce_logit"] = round(logit, 6)
                r["_ce_score"] = round(squashed, 6)
                r["_final_score"] = 0.5 * r["_rrf_score"] + 0.5 * squashed
            sorted_results = sorted(
                sorted_results,
                key=lambda x: x.get("_final_score", x["_rrf_score"]),
                reverse=True,
            )
            cross_encoder_applied = True
        except Exception as e:
            cross_encoder_error = f"{type(e).__name__}: {e}"
            for r in mutated:
                r.pop("_ce_score", None)
                r.pop("_ce_logit", None)
                r.pop("_final_score", None)
            print(f"Warning: cross-encoder reranking failed: {e}", file=sys.stderr)
    
    # Date-range filter: applied to the fused, ranked candidate list
    # BEFORE the top-k cut, so a range narrows the pool. The event date
    # comes from the ledger record (stored event_date, else the declared
    # valid_from date, else the stored-turn date, else the ingestion
    # date); a candidate with no event date at all cannot be placed in
    # a range and is dropped when a range is active.
    date_filtered_out = 0
    if date_filter_active:
        by_id = _excl_by_id
        kept = []
        for r in sorted_results:
            rec = by_id.get(r["id"]) or {}
            day = _event_date_of(rec) if rec else None
            if day is None:
                day = (r.get("ts") or "")[:10] or None
            in_range = True
            if day is None:
                in_range = False
            else:
                try:
                    d = datetime.strptime(day, "%Y-%m-%d").date()
                except ValueError:
                    in_range = False
                else:
                    if date_from_d is not None and d < date_from_d:
                        in_range = False
                    if date_to_d is not None and d > date_to_d:
                        in_range = False
            if in_range:
                kept.append(r)
            else:
                date_filtered_out += 1
        sorted_results = kept

    # Return top retrieval_k, in similarity order — unless chronological
    # mode re-sorts below. The cut uses retrieval_k (== k in default mode),
    # so the default path is untouched.
    results = []
    for r in sorted_results[:retrieval_k]:
        results.append({
            "score": r.get("_final_score", r["_rrf_score"]),
            "id": r["id"],
            "ts": r["ts"],
            "topic": r["topic"],
            "tags": r["tags"],
            "priority": r["priority"],
            # The label survives fusion: whichever half of the hybrid found the
            # claim, the caller still learns what KIND of claim it is.
            "epistemic_status": r.get("epistemic_status") or UNLABELED,
            "confidence": r.get("confidence"),
            "source": r.get("source"),
            "content": r["content"],
            "content_truncated": r.get("content_truncated", False),
            "content_length": r.get("content_length", len(r["content"])),
            # A standing instruction found by similarity is still a standing
            # instruction: the caller can tell it apart from an ordinary fact.
            "standing_instruction": STANDING_INSTRUCTION_TAG in (r.get("tags") or []),
            "_vector_rank": r.get("_vector_rank"),
            "_bm25_rank": r.get("_bm25_rank"),
            "_ce_score": r.get("_ce_score"),
        })

    # Ordering metadata on every result, in every mode (see
    # _annotate_ordering): sequence / event_sequence, session_id, turn_id,
    # turn_date, event_date, valid_from, valid_to, superseded_by, role.
    # Additive keys only — the default-mode shape is otherwise identical.
    _annotate_ordering(results)

    # Chronological mode: re-sort oldest first. The ordering key is the
    # event_sequence — the ledger position, which exists for every fact.
    # The parsed turn id is corroboration, not the key: most stored turns
    # carry no date anchor and some carry no prefix at all, so neither
    # the date nor the turn id can order the whole set. A fact whose id
    # is somehow absent from the ledger map sorts last rather than being
    # dropped or misplaced. Scores are preserved untouched: the reader
    # sees both the similarity score and where the fact sits in time.
    # In default mode this block does not run, so a plain call returns
    # its facts in similarity order exactly as before.
    if chronological:
        results.sort(key=lambda r: (r["event_sequence"] is None,
                                    r["event_sequence"]
                                    if r["event_sequence"] is not None else 0,
                                    r.get("ts", "")))

    # Report which halves actually contributed. Previously a dead vector index
    # was indistinguishable from a store with no semantic matches.
    #
    # The halves are judged by whether they ran, not by whether they raised:
    # a missing vector_index.faiss makes recall_semantic return [] without
    # raising, so "vector_ran" is the signal and vector_error alone is not.
    vector_ran = bool(vector_results)
    bm25_ran = bool(bm25_results)
    if vector_ran and bm25_ran:
        degraded = "both"
    elif bm25_ran:
        degraded = "bm25_only"
    elif vector_ran:
        degraded = "vector_only"
    else:
        degraded = "neither"
    retrieval = {
        "vector_ran": vector_ran,
        "bm25_ran": bm25_ran,
        "vector_error": vector_error,
        "vector_available": VECTOR_AVAILABLE,
        "bm25_available": BM25_AVAILABLE,
        "degraded_to": degraded,
        # Report what happened, not what was configured: a reranker that raised
        # or returned the wrong number of scores did not rerank anything.
        "cross_encoder": cross_encoder_applied,
        "cross_encoder_error": cross_encoder_error,
        "embedder_backend": embedder_backend(),
    }
    if chronological:
        retrieval["mode"] = ("chronological+own_mentions" if own_mentions
                             else "chronological")
        retrieval["requested_k"] = k
        retrieval["effective_k"] = retrieval_k
        retrieval["ordering"] = "event-sequence"
    retrieval["time_aware"] = time_aware
    retrieval["time_query"] = time_query
    retrieval["ordering_query"] = ordering_query
    retrieval["chronological_forced_by_time_query"] = forced_chronological
    if date_filter_active:
        retrieval["event_date_from"] = event_date_from
        retrieval["event_date_to"] = event_date_to
        retrieval["date_filtered_out"] = date_filtered_out
    retrieval["preference_boost_applied"] = preference_boost_applied
    retrieval["preference_boost"] = (
        PREFERENCE_BOOST if preference_boost_applied else 0.0)
    retrieval["preference_boosted"] = preference_boosted
    retrieval["superseded_excluded"] = superseded_excluded
    if own_mentions:
        if not chronological:
            retrieval["mode"] = "own_mentions"
        retrieval["own_mentions"] = True
        retrieval["role_filter"] = "user"
        retrieval["bm25_query"] = bm25_query
        # The vector half was skipped on purpose, not lost to a failure:
        # degraded_to already reads "bm25_only" from the empty vector
        # half, and this names the selection rule outright.
        retrieval["selection"] = "bm25_only"
    for r in results:
        r["_retrieval"] = retrieval

    return results


def main(argv=None):
    p = argparse.ArgumentParser(description="Hermes tiered memory system")
    sub = p.add_subparsers(dest="cmd", required=True)

    pr = sub.add_parser("remember")
    pr.add_argument("--topic", required=True)
    pr.add_argument("--content", required=True)
    pr.add_argument("--tags", default="")
    pr.add_argument("--priority", default="normal")
    pr.add_argument("--confidence", type=float)
    pr.add_argument("--epistemic-status",
                    choices=EPISTEMIC_STATUSES + [UNLABELED],
                    help="Required: how this claim was learned. Refuses to store "
                         "a fact whose epistemic basis is undeclared.")
    pr.add_argument("--source")
    pr.add_argument("--valid-from")
    pr.add_argument("--valid-to")

    pc = sub.add_parser("recall")
    pc.add_argument("--topic")
    pc.add_argument("--tags", default="")
    pc.add_argument("--k", type=int, default=5)
    pc.add_argument("--as-of", help="ISO timestamp for point-in-time query")

    pa = sub.add_parser("recall_at")
    pa.add_argument("--as-of", required=True, help="ISO timestamp for point-in-time query")
    pa.add_argument("--topic")
    pa.add_argument("--tags", default="")
    pa.add_argument("--k", type=int, default=5)

    ps = sub.add_parser("supersede")
    ps.add_argument("--id", required=True)
    ps.add_argument("--content", required=True)
    ps.add_argument("--tags", default="")
    ps.add_argument("--priority", default="normal")
    ps.add_argument("--epistemic-status",
                    choices=EPISTEMIC_STATUSES + [UNLABELED],
                    help="Required: how the corrected claim was learned.")

    pu = sub.add_parser("update_validity")
    pu.add_argument("--id", required=True)
    pu.add_argument("--valid-from")
    pu.add_argument("--valid-to")

    pl = sub.add_parser("ledger")
    pl.add_argument("--k", type=int, default=20)
    pl.add_argument("--since")

    sub.add_parser("label_coverage")

    pbl = sub.add_parser("backfill_labels")
    pbl.add_argument("--dry-run", action="store_true")

    pbsi = sub.add_parser("backfill_standing_instructions")
    pbsi.add_argument("--dry-run", action="store_true")

    pv = sub.add_parser("rebuild_vectors")
    pv.add_argument("--k", type=int, default=5)
    pv.add_argument("--query")
    pv.add_argument("--topic")

    pb = sub.add_parser("rebuild_bm25")

    pp = sub.add_parser("prune_stale_index_entries")

    ps = sub.add_parser("recall_semantic")
    ps.add_argument("--query", required=True)
    ps.add_argument("--k", type=int, default=5)
    ps.add_argument("--topic")
    ps.add_argument("--tags", default="")

    pa_conf = sub.add_parser("assess_confidence")
    pa_conf.add_argument("--id", required=True)
    pa_conf.add_argument("--confidence", type=float, required=True)

    pa_epistemic = sub.add_parser("set_epistemic_status")
    pa_epistemic.add_argument("--id", required=True)
    pa_epistemic.add_argument("--status", required=True, choices=["observed", "inferred", "imagined", "user_stated", "hypothesis", "agent_generated"])

    pa_gaps = sub.add_parser("detect_gaps")
    pa_gaps.add_argument("--topic", required=True)
    pa_gaps.add_argument("--threshold", type=float, default=0.5)

    pa_audit = sub.add_parser("self_audit")
    pa_audit.add_argument("--id")
    pa_audit.add_argument("--topic")

    pwm_var = sub.add_parser("world_model_add_variable")
    pwm_var.add_argument("--name", required=True)
    pwm_var.add_argument("--initial-value", type=float, required=True)
    pwm_var.add_argument("--dynamics", default="constant")

    pwm_rule = sub.add_parser("world_model_add_rule")
    pwm_rule.add_argument("--condition", required=True)
    pwm_rule.add_argument("--effect", required=True, help="JSON dict like {\"var\": change}")
    pwm_rule.add_argument("--probability", type=float, default=1.0)

    pwm_sim = sub.add_parser("world_model_simulate")
    pwm_sim.add_argument("--steps", type=int, default=10)

    pwm_pred = sub.add_parser("world_model_predict")
    pwm_pred.add_argument("--query", required=True)
    pwm_pred.add_argument("--horizon", type=int, default=10)

    pwm_state = sub.add_parser("world_model_get_state")

    pwm_reset = sub.add_parser("world_model_reset")

    pa_val = sub.add_parser("affective_set_value")
    pa_val.add_argument("--name", required=True)
    pa_val.add_argument("--weight", type=float, required=True)
    pa_val.add_argument("--description", default="")

    pa_emo = sub.add_parser("affective_set_emotion")
    pa_emo.add_argument("--name", required=True)
    pa_emo.add_argument("--intensity", type=float, required=True)
    pa_emo.add_argument("--cause", default="")

    pa_goal = sub.add_parser("affective_add_goal")
    pa_goal.add_argument("--name", required=True)
    pa_goal.add_argument("--priority", type=float, required=True)
    pa_goal.add_argument("--target", help="JSON dict for target state")

    pa_pref = sub.add_parser("affective_update_preference")
    pa_pref.add_argument("--context", required=True)
    pa_pref.add_argument("--preference", required=True)
    pa_pref.add_argument("--strength", type=float, required=True)

    pa_eval = sub.add_parser("affective_evaluate")
    pa_eval.add_argument("--situation", required=True, help="JSON dict")

    pa_state = sub.add_parser("affective_get_state")

    pproc_add = sub.add_parser("procedural_add_skill")
    pproc_add.add_argument("--name", required=True)
    pproc_add.add_argument("--description", required=True)
    pproc_add.add_argument("--steps", required=True, help="JSON array of steps")
    pproc_add.add_argument("--preconditions", default="{}", help="JSON dict")
    pproc_add.add_argument("--effects", default="{}", help="JSON dict")
    pproc_add.add_argument("--category", default="general")

    pproc_get = sub.add_parser("procedural_get_skill")
    pproc_get.add_argument("--name", required=True)

    pproc_find = sub.add_parser("procedural_find_skills")
    pproc_find.add_argument("--category")
    pproc_find.add_argument("--preconditions", default="{}", help="JSON dict")

    pproc_exec = sub.add_parser("procedural_execute_skill")
    pproc_exec.add_argument("--name", required=True)
    pproc_exec.add_argument("--context", default="{}", help="JSON dict")

    pproc_learn = sub.add_parser("procedural_learn")
    pproc_learn.add_argument("--name", required=True)
    pproc_learn.add_argument("--success", type=lambda x: x.lower() == "true", required=True)
    pproc_learn.add_argument("--modified-steps", default="[]", help="JSON array")
    pproc_learn.add_argument("--new-preconditions", default="{}", help="JSON dict")
    pproc_learn.add_argument("--new-effects", default="{}", help="JSON dict")

    pproc_list = sub.add_parser("procedural_list_skills")
    pproc_list.add_argument("--category")

    ppin = sub.add_parser("pin_block")
    ppin.add_argument("--id", required=True)
    ppin.add_argument("--content", required=True)
    ppin.add_argument("--reason", default="")

    punpin = sub.add_parser("unpin_block")
    punpin.add_argument("--id", required=True)

    plistpin = sub.add_parser("list_pinned_blocks")

    pgetpin = sub.add_parser("get_pinned_block")
    pgetpin.add_argument("--id", required=True)

    phyb = sub.add_parser("recall_hybrid")
    phyb.add_argument("--query", required=False, default="")
    phyb.add_argument("--k", type=int, default=5)
    phyb.add_argument("--topic")
    phyb.add_argument("--tags", default="")
    phyb.add_argument("--alpha", type=float, default=0.5, help="Weight for vector search (1-alpha for BM25)")
    phyb.add_argument("--instructions-only", action="store_true",
                      help="Return standing instructions by type instead of similarity search")

    sub.add_parser("rebuild")
    sub.add_parser("backup")
    sub.add_parser("status")
    sub.add_parser("prune")

    args = p.parse_args(argv)
    tags = [t.strip() for t in getattr(args, "tags", "").split(",") if t.strip()] if getattr(args, "tags", "") else []

    if args.cmd == "remember":
        r = remember(args.topic, args.content, tags, args.priority, 
                     actor="agent",
                     valid_from=getattr(args, "valid_from", None),
                     valid_to=getattr(args, "valid_to", None),
                     confidence=getattr(args, "confidence", None), 
                     epistemic_status=getattr(args, "epistemic_status", None),
                     source=getattr(args, "source", None))
        print(f"remembered -> {r['id']} ({args.topic})")
    elif args.cmd == "recall":
        for r in recall(args.topic, tags, args.k):
            print(f"[{r['ts'][:19]}] {r['topic']} (pri={r['priority']})")
            print("   " + r["content"][:400])
            print()
    elif args.cmd == "ledger":
        print(ledger_view(args.k, args.since))
    elif args.cmd == "label_coverage":
        cov = label_coverage()
        pct = "n/a (store is empty)" if cov["empty"] else f"{cov['coverage']:.1%}"
        print(f"label coverage: {cov['labeled']}/{cov['total']} ({pct})")
        for status, n in sorted(cov["by_status"].items(), key=lambda kv: -kv[1]):
            print(f"  {status:16s} {n}")
        if cov["unlabeled"]:
            print(f"unlabeled (no established basis): {cov['unlabeled']}")
            print("run: memory.py backfill_labels   (marks them 'unlabeled')")
    elif args.cmd == "backfill_labels":
        rep = backfill_epistemic_labels(dry_run=getattr(args, "dry_run", False))
        if rep.get("dry_run"):
            print(f"would backfill {rep['would_backfill']} fact(s) -> {UNLABELED}")
        else:
            print(f"backfilled {rep['backfilled']} fact(s) -> {rep['labeled_as']}")
            print(rep["note"])
    elif args.cmd == "backfill_standing_instructions":
        rep = backfill_standing_instructions(dry_run=getattr(args, "dry_run", False))
        if rep.get("dry_run"):
            print(f"would backfill {rep['would_backfill']} fact(s) -> {rep['tag']}")
        else:
            print(f"backfilled {rep['backfilled']} fact(s) -> {rep['tag']}")
            print(rep["note"])
    elif args.cmd == "recall_at":
        as_of = args.as_of
        tags = [t.strip() for t in args.tags.split(",") if t.strip()] if args.tags else []
        for r in recall_at(as_of=as_of, topic=args.topic, tags=tags, k=args.k):
            print(f"[{r['ts'][:19]}] {r['topic']} (pri={r['priority']})")
            if r.get('valid_from'):
                print(f"   Valid from: {r['valid_from']}")
            if r.get('valid_to'):
                print(f"   Valid to: {r['valid_to']}")
            print(f"   {r['content'][:400]}")
            print()
    elif args.cmd == "supersede":
        tags = [t.strip() for t in args.tags.split(",") if t.strip()] if args.tags else []
        r = supersede(args.id, args.content, tags, args.priority,
                      epistemic_status=getattr(args, "epistemic_status", None))
        print(f"superseded -> {r['id']} ({r['topic']})")
    elif args.cmd == "update_validity":
        r = update_validity(args.id, args.valid_from, args.valid_to)
        print(f"updated validity -> {r['id']} (from={r['valid_from']}, to={r['valid_to']})")
    elif args.cmd == "world_model_add_variable":
        r = world_model_add_variable(args.name, args.initial_value, args.dynamics)
        print(f"variable added -> {r['variable']}: {r['initial_value']} ({r['dynamics']})")
    elif args.cmd == "world_model_add_rule":
        import json
        effect = json.loads(args.effect)
        r = world_model_add_rule(args.condition, effect, args.probability)
        print(f"rule added -> {r['condition']} -> {r['effect']} (p={r['probability']})")
    elif args.cmd == "world_model_simulate":
        r = world_model_simulate(args.steps)
        print(f"simulation complete: {r['steps']} steps")
        print(f"final state: {r['final_state']}")
    elif args.cmd == "world_model_predict":
        r = world_model_predict(args.query, args.horizon)
        print(f"prediction for '{r['query']}':")
        if 'prediction' in r:
            print(f"  prediction: {r['prediction']}")
            print(f"  final_value: {r['final_value']} (threshold: {r['threshold']})")
            print(f"  trajectory: {r['trajectory']}")
        else:
            print(f"  final_state: {r['final_state']}")
    elif args.cmd == "world_model_get_state":
        r = world_model_get_state()
        print(f"current state: {r}")
    elif args.cmd == "world_model_reset":
        r = world_model_reset()
        print(r['status'])
    elif args.cmd == "affective_set_value":
        r = affective_set_value(args.name, args.weight, args.description)
        print(f"value set -> {r['value']}: {r['weight']} ({r['description']})")
    elif args.cmd == "affective_set_emotion":
        r = affective_set_emotion(args.name, args.intensity, args.cause)
        print(f"emotion set -> {r['emotion']}: {r['intensity']} ({r['cause']})")
    elif args.cmd == "affective_add_goal":
        import json
        target = json.loads(args.target) if args.target else {}
        r = affective_add_goal(args.name, args.priority, target)
        print(f"goal added -> {r['goal']}: priority={r['priority']}, target={r['target_state']}")
    elif args.cmd == "affective_update_preference":
        r = affective_update_preference(args.context, args.preference, args.strength)
        print(f"preference updated -> {r['context']}: {r['preference']}={r['strength']}")
    elif args.cmd == "affective_evaluate":
        import json
        situation = json.loads(args.situation)
        r = affective_evaluate(situation)
        print(f"evaluation: {r}")
    elif args.cmd == "affective_get_state":
        r = affective_get_state()
        print(f"affective state: {r}")
    elif args.cmd == "rebuild_vectors":
        print(rebuild_vectors())
    elif args.cmd == "rebuild_bm25":
        print(rebuild_bm25())
    elif args.cmd == "prune_stale_index_entries":
        print(prune_stale_index_entries())
    elif args.cmd == "recall_semantic":
        tags = [t.strip() for t in args.tags.split(",") if t.strip()] if args.tags else []
        results = recall_semantic(args.query, args.k, args.topic, tags)
        for r in results:
            if "error" in r:
                print(r["error"])
            else:
                print(f"[{r['score']:.3f}] [{r['ts'][:19]}] {r['topic']} (pri={r['priority']})")
                print(f"   {r['content'][:400]}")
                print()
    elif args.cmd == "assess_confidence":
        r = assess_confidence(args.id, args.confidence)
        print(f"confidence assessed -> {r['id']}: {r['confidence']:.2f}")
    elif args.cmd == "set_epistemic_status":
        r = set_epistemic_status(args.id, args.status)
        print(f"epistemic status set -> {r['id']}: {r['epistemic_status']}")
    elif args.cmd == "detect_gaps":
        r = detect_knowledge_gaps(args.topic, args.threshold)
        print(f"Gap analysis for '{r['topic']}':")
        print(f"  Memories: {r['total_memories']}")
        print(f"  Avg confidence: {r['avg_confidence']:.2f}")
        print(f"  Coverage score: {r['coverage_score']:.2f}")
        for gap in r['gaps']:
            print(f"  GAP: {gap}")
        if r['low_confidence_subtopics']:
            print(f"  Low confidence subtopics: {', '.join(r['low_confidence_subtopics'])}")
    elif args.cmd == "self_audit":
        r = self_audit(args.id, args.topic)
        if "error" in r:
            print(r["error"])
        else:
            print(f"Audit results:")
            for k, v in r.items():
                if isinstance(v, list):
                    print(f"  {k}:")
                    for item in v:
                        if item:
                            print(f"    - {item}")
                elif v is not None:
                    print(f"  {k}: {v}")
    elif args.cmd == "procedural_add_skill":
        import json
        steps = json.loads(args.steps)
        preconditions = json.loads(args.preconditions)
        effects = json.loads(args.effects)
        r = procedural_add_skill(args.name, args.description, steps, preconditions, effects, args.category)
        print(f"skill added -> {r['skill']}: {r['description']}")
    elif args.cmd == "procedural_get_skill":
        r = procedural_get_skill(args.name)
        if "error" in r:
            print(r["error"])
        else:
            print(f"skill: {r['name']}")
            print(f"  description: {r['description']}")
            print(f"  steps: {r['steps']}")
            print(f"  preconditions: {r['preconditions']}")
            print(f"  effects: {r['effects']}")
            print(f"  category: {r['category']}")
            print(f"  execution_count: {r['execution_count']}")
            print(f"  success_rate: {r['success_rate']:.2f}")
    elif args.cmd == "procedural_find_skills":
        import json
        preconditions = json.loads(args.preconditions)
        skills = procedural_find_skills(args.category, preconditions)
        print(f"found {len(skills)} skills:")
        for s in skills:
            print(f"  {s['name']} ({s['category']}): {s['description'][:60]}...")
    elif args.cmd == "procedural_execute_skill":
        import json
        context = json.loads(args.context)
        r = procedural_execute_skill(args.name, context)
        if "error" in r:
            print(r["error"])
        else:
            print(f"executed {args.name}: {r}")
    elif args.cmd == "procedural_learn":
        import json
        modified_steps = json.loads(args.modified_steps)
        new_preconditions = json.loads(args.new_preconditions)
        new_effects = json.loads(args.new_effects)
        r = procedural_learn(args.name, args.success, modified_steps, new_preconditions, new_effects)
        print(f"learned: {r}")
    elif args.cmd == "procedural_list_skills":
        skills = procedural_list_skills(args.category)
        print(f"skills ({args.category or 'all'}):")
        for s in skills:
            print(f"  {s['name']} ({s['category']}): {s['description'][:60]}...")
    elif args.cmd == "pin_block":
        r = pin_block(args.id, args.content, args.reason)
        print(f"pinned -> {r['block_id']}: {r['pinned']}")
    elif args.cmd == "unpin_block":
        r = unpin_block(args.id)
        print(f"unpinned -> {r['block_id']}: {r['pinned']}")
    elif args.cmd == "list_pinned_blocks":
        r = list_pinned_blocks()
        print(f"pinned blocks ({len(r['pinned_blocks'])}):")
        for bid in r['order']:
            b = r['pinned_blocks'][bid]
            print(f"  {bid}: {b['content'][:60]}... (reason: {b['reason']})")
    elif args.cmd == "get_pinned_block":
        r = get_pinned_block(args.id)
        if "error" in r:
            print(r["error"])
        else:
            print(f"pinned block: {r['block_id']}")
            print(f"  content: {r['content']}")
            print(f"  reason: {r['reason']}")
            print(f"  pinned_ts: {r['pinned_ts']}")
    elif args.cmd == "recall_hybrid":
        tags = [t.strip() for t in args.tags.split(",") if t.strip()] if args.tags else []
        if getattr(args, "instructions_only", False):
            results = recall_hybrid("", args.k, args.topic, tags, args.alpha,
                                    instructions_only=True)
        else:
            if not args.query:
                print("recall_hybrid: --query is required unless --instructions-only is given")
                return
            results = recall_hybrid(args.query, args.k, args.topic, tags, args.alpha)
        for r in results:
            if "error" in r:
                print(r["error"])
            else:
                mark = "[STANDING INSTRUCTION] " if r.get("standing_instruction") else ""
                print(f"[{r['score']:.3f}] [{r['ts'][:19]}] {r['topic']} (pri={r['priority']}) {mark}")
                print(f"   {r['content'][:400]}")
                print()
    elif args.cmd == "rebuild":
        print("index rebuilt:\n" + rebuild_index())
    elif args.cmd == "backup":
        print(backup())
    elif args.cmd == "status":
        print(status())
    elif args.cmd == "prune":
        print("prune: manual consolidation — see memory skill. "
              "Supersede by writing a new fact with [SUPERSEEDED] tag on the old.")


if __name__ == "__main__":
    main()
