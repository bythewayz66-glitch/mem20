"""Deterministic temporal ingest: atomic facts, relative dates, preferences.

Pure stdlib, no LLM, no network. This module turns a raw conversation
turn into standalone atomic facts with explicit event dates, so ordering
and contradiction handling downstream never has to guess at a turn's
meaning.

What it does
------------
* split_turn_into_facts: one turn body -> one fact per sentence (also
  split on " | " separators and newlines), verbatim, fragments dropped.
* resolve_relative_date / event_date_for_text: rewrite relative time
  phrases ("yesterday", "last Tuesday", "two weeks ago") against a
  session-date anchor into explicit YYYY-MM-DD dates. An explicit ISO
  date in the text always wins over a relative phrase.
* ingest_atomic_turn / ingest_atomic_window: store each atomic fact with
  remember() (via the engine's store_with_update_check, so a direct
  attribute conflict supersedes the old fact instead of co-existing
  with it), with the same session_id/turn_id on every split fact, an
  incrementing sub_fact_idx, and a short context header
  ("[S4 2024-03-12 | Alice]") on every fact so pronouns/subjects are
  never orphaned from their speaker.
* detect_time_query / detect_update_query / detect_preference_query:
  small deterministic query classifiers used by recall routing.
* detect_preference: pattern-based implicit-preference tagging for the
  atomic extraction pass (MemBench implicit-preference aggregation).

Documented limits
-----------------
* Unanchored relative phrases return None — "two weeks after the move"
  names no date for "the move", so no anchor is guessed and the fact
  falls back to the session date. A relative phrase is only resolved
  against a date that is actually in the text or supplied as the anchor.
* Free-text update detection outside the closed attribute patterns in
  memory._parse_attribute_statement is NOT attempted; both facts stay
  live and the recency rule (decision_rules) handles it at read time.
* detect_preference is conservative pattern matching, not understanding:
  it fires on "<Name> prefers/likes/dislikes/loves/hates ...",
  "I prefer/like/dislike/love/hate ...", "my favourite/favorite ... is
  ...", "<Name>'s favourite/favorite ... is ...", and "always/never
  <habitual verb> ..." for a stable trait/habit. It does NOT fire on
  one-off mentions ("I ate spicy food yesterday"), on questions (a
  sentence ending in "?" states no preference), on acknowledgements, or
  on "always/never" with a one-off or past-dated action. A missed
  preference is a lost boost, never a wrong fact; a false positive only
  adds a tag, never changes content.
"""

from __future__ import annotations

import calendar
import re
from datetime import date, datetime, timedelta

__all__ = [
    "resolve_relative_date",
    "event_date_for_text",
    "split_turn_into_facts",
    "parse_turn_header",
    "detect_time_query",
    "detect_ordering_query",
    "detect_update_query",
    "detect_preference_query",
    "detect_preference",
    "ingest_atomic_turn",
    "ingest_atomic_window",
    "PREFERENCE_TAG",
]

PREFERENCE_TAG = "preference"

_ISO_DATE_RE = re.compile(r"\b(\d{4}-\d{2}-\d{2})\b")

_WEEKDAYS = {
    "monday": 0, "tuesday": 1, "wednesday": 2, "thursday": 3,
    "friday": 4, "saturday": 5, "sunday": 6,
}

_WORD_NUMBERS = {
    "a": 1, "an": 1, "one": 1, "two": 2, "three": 3, "four": 4,
    "five": 5, "six": 6, "seven": 7, "eight": 8, "nine": 9, "ten": 10,
    "eleven": 11, "twelve": 12,
}

_NUMBER = r"(?:\d+|a|an|one|two|three|four|five|six|seven|eight|nine|ten|eleven|twelve)"
_UNIT = r"(days?|weeks?|months?|years?)"


def _number(word: str) -> int:
    word = word.lower()
    if word.isdigit():
        return int(word)
    return _WORD_NUMBERS[word]


def _shift_months(day: date, months: int) -> date:
    """Shift a date by whole months, clamping the day to the target month."""
    total = (day.year * 12 + (day.month - 1)) + months
    year, month0 = divmod(total, 12)
    month = month0 + 1
    last = calendar.monthrange(year, month)[1]
    return date(year, month, min(day.day, last))


def _shift(day: date, amount: int, unit: str) -> date:
    unit = unit.lower()
    if unit.startswith("day"):
        return day + timedelta(days=amount)
    if unit.startswith("week"):
        return day + timedelta(weeks=amount)
    if unit.startswith("month"):
        return _shift_months(day, amount)
    return _shift_months(day, amount * 12)


def resolve_relative_date(text: str, anchor: date) -> date | None:
    """Resolve the date a text refers to, against `anchor`, or None.

    An explicit ISO date in the text wins over any relative phrase.
    Handled, all relative to the anchor: today / yesterday / tomorrow;
    last/next <weekday> (strictly before/after the anchor — "last
    Monday" on a Monday is seven days back, never the anchor itself);
    "N days/weeks/months/years ago"; "last/next week/month/year";
    "in N days/weeks/months/years". N may be digits, "a"/"an", or an
    English word up to twelve. Anything else — including a relative
    phrase with no anchorable event ("two weeks after the move") —
    returns None; no anchor is ever guessed.
    """
    if not text or anchor is None:
        return None
    m = _ISO_DATE_RE.search(text)
    if m:
        try:
            return datetime.strptime(m.group(1), "%Y-%m-%d").date()
        except ValueError:
            return None
    low = text.lower()
    if re.search(r"\btoday\b", low):
        return anchor
    if re.search(r"\byesterday\b", low):
        return anchor - timedelta(days=1)
    if re.search(r"\btomorrow\b", low):
        return anchor + timedelta(days=1)
    m = re.search(
        r"\b(last|next)\s+(monday|tuesday|wednesday|thursday|friday|saturday|sunday)\b",
        low)
    if m:
        target = _WEEKDAYS[m.group(2)]
        if m.group(1) == "last":
            back = (anchor.weekday() - target) % 7 or 7
            return anchor - timedelta(days=back)
        forward = (target - anchor.weekday()) % 7 or 7
        return anchor + timedelta(days=forward)
    m = re.search(rf"\bin\s+({_NUMBER})\s+{_UNIT}\b", low)
    if m:
        return _shift(anchor, _number(m.group(1)), m.group(2))
    m = re.search(rf"\b({_NUMBER})\s+{_UNIT}\s+ago\b", low)
    if m:
        return _shift(anchor, -_number(m.group(1)), m.group(2))
    m = re.search(r"\b(last|next)\s+(week|month|year)\b", low)
    if m:
        sign = -1 if m.group(1) == "last" else 1
        unit = m.group(2)
        if unit == "week":
            return anchor + timedelta(weeks=sign)
        if unit == "month":
            return _shift_months(anchor, sign)
        return _shift_months(anchor, sign * 12)
    return None


def _as_date(value) -> date | None:
    """Normalise a date / datetime / YYYY-MM-DD string to a date, or None."""
    if value is None:
        return None
    if isinstance(value, datetime):
        return value.date()
    if isinstance(value, date):
        return value
    if isinstance(value, str):
        value = value.strip()
        if not value:
            return None
        try:
            return datetime.strptime(value, "%Y-%m-%d").date()
        except ValueError:
            return None
    return None


def event_date_for_text(text: str, session_date) -> str | None:
    """The YYYY-MM-DD date `text` is about, or None.

    Explicit date in the text, else a relative phrase resolved against
    `session_date`, else the session date itself, else None. The return
    is a plain date string: the caller adds the midnight UTC timestamp
    for valid_from.
    """
    anchor = _as_date(session_date)
    resolved = resolve_relative_date(text, anchor) if anchor is not None else None
    if resolved is not None:
        return resolved.isoformat()
    if anchor is not None:
        return anchor.isoformat()
    return None


_SENTENCE_SPLIT_RE = re.compile(r"(?<=[.!?])\s+")


def split_turn_into_facts(text: str) -> list[str]:
    """Split a turn body into standalone atomic facts, verbatim.

    Splits on sentence boundaries, " | " separators and newlines.
    Drops fragments shorter than 3 characters and fragments that are
    pure punctuation. Everything else is kept verbatim — no
    rewording, no normalisation — so the stored fact is the turn's own
    words.
    """
    if not text:
        return []
    parts: list[str] = []
    for chunk in str(text).split(" | "):
        for line in chunk.splitlines():
            parts.extend(_SENTENCE_SPLIT_RE.split(line))
    out = []
    for part in parts:
        piece = part.strip()
        if len(piece) < 3:
            continue
        if not any(ch.isalnum() for ch in piece):
            continue
        out.append(piece)
    return out


_TURN_HEADER_RE = re.compile(
    r"^\[(?P<inside>[^\]]+)\]\s*"
    r"(?:(?P<speaker>[A-Za-z][\w ]*?)\s*:\s*)?"
    r"(?P<body>.*)$",
    re.DOTALL)
_BARE_SPEAKER_RE = re.compile(
    r"^(?P<speaker>[A-Za-z][\w ]*?)\s*:\s*(?P<body>.*)$", re.DOTALL)


def parse_turn_header(text: str) -> dict:
    """Parse "[sid S<n> <date>] speaker: text" into structured fields.

    Returns {"session_id", "session_date" (YYYY-MM-DD or None),
    "speaker", "body"}. The bracketed part's first token is the session
    id and any YYYY-MM-DD token inside it is the session date; a turn
    with no bracket prefix still yields its leading "speaker:" label
    when it has one, and a bare body otherwise. Nothing is guessed: a
    missing field is None.
    """
    text = (text or "").strip()
    m = _TURN_HEADER_RE.match(text)
    if m and text.startswith("["):
        inside = m.group("inside").strip()
        tokens = inside.split()
        session_date = None
        for tok in tokens:
            if _ISO_DATE_RE.fullmatch(tok):
                session_date = tok
                break
        session_id = tokens[0] if tokens else None
        return {"session_id": session_id,
                "session_date": session_date,
                "speaker": (m.group("speaker") or None),
                "body": (m.group("body") or "").strip()}
    m = _BARE_SPEAKER_RE.match(text)
    if m:
        return {"session_id": None, "session_date": None,
                "speaker": m.group("speaker"),
                "body": (m.group("body") or "").strip()}
    return {"session_id": None, "session_date": None,
            "speaker": None, "body": text}


_TIME_WORDS = frozenset([
    "when", "before", "after", "first", "last", "latest", "earliest",
    "order", "sequence", "then", "next", "previous", "timeline",
])


def detect_time_query(query: str) -> bool:
    """True when `query` asks about time or ordering.

    Time words (when/before/after/first/last/latest/earliest/order/
    sequence/then/next/previous/timeline) or the phrase "in what order".
    A plain content question has none of these and returns False.
    """
    low = (query or "").lower()
    if "in what order" in low:
        return True
    words = set(re.findall(r"[a-z]+", low))
    return bool(words & _TIME_WORDS)


_ORDERING_WORDS = frozenset(["order", "sequence", "timeline"])


def detect_ordering_query(query: str) -> bool:
    """True when `query` asks in what ORDER things happened.

    Ordering cues only: "order", "sequence", "timeline", or the phrase
    "in what order". Deliberately narrower than detect_time_query: the
    BEAM 100K v6 retest (~/workspace/benchmarks/beam/retest_100k_v6/)
    measured time_aware forcing chronological k=45 at 5.0 on temporal
    reasoning vs 16.9 for plain k=40 — 45 oldest-first facts make the
    reader abstain on date arithmetic it answers from 10 facts — while
    ordering questions gained from it (15.6 vs 13.7). So chronological
    forcing is ordering-only: "how many days passed between X and Y",
    "when did I start X", and other temporal-arithmetic questions are
    NOT ordering questions and must not be forced. "between" is not a
    cue here for the same reason.
    """
    low = (query or "").lower()
    if "in what order" in low:
        return True
    words = set(re.findall(r"[a-z]+", low))
    return bool(words & _ORDERING_WORDS)


_UPDATE_CUES = ("changed", "now", "instead", "corrected", "updated")
_UPDATE_PHRASES = ("no longer", "used to")


def detect_update_query(query: str) -> bool:
    """True when `query` carries a conflict/update cue.

    Cues: "changed", "now", "instead", "no longer", "corrected",
    "updated", "used to". Used by the MCP recall handler to auto-enable
    decision_rules at the decision point; a query with none of these
    leaves decision_rules exactly as the caller set it.
    """
    low = (query or "").lower()
    words = set(re.findall(r"[a-z]+", low))
    if words & set(_UPDATE_CUES):
        return True
    return any(phrase in low for phrase in _UPDATE_PHRASES)


_PREFERENCE_QUERY_WORDS = frozenset([
    "habit", "habits", "routine", "routines", "usually", "prefer",
    "prefers", "preferred", "preference", "preferences", "likes",
    "dislikes", "favourite", "favorites", "favorite", "favourites",
])
_PREFERENCE_QUERY_PHRASES = ("what do i usually", "what should i")


def detect_preference_query(query: str) -> bool:
    """True when `query` asks for a recommendation or a habit.

    Cues: recommend/suggest (any ending), habit, routine, usually,
    prefer/preference, likes, dislikes, favourite/favorite, "what do I
    usually", "what should I". Anything else returns False, and the
    preference boost is then exactly zero.
    """
    low = (query or "").lower()
    if any(phrase in low for phrase in _PREFERENCE_QUERY_PHRASES):
        return True
    words = re.findall(r"[a-z]+", low)
    for word in words:
        if word.startswith("recommend") or word.startswith("suggest"):
            return True
        if word in _PREFERENCE_QUERY_WORDS:
            return True
    return False


_PREFERENCE_NAME_VERB_RE = re.compile(
    r"\b(?:[A-Z][a-z]+(?:\s+[A-Z][a-z]+)?|I)\s+"
    r"(?:prefers?|likes?|dislikes?|loves?|hates?)\b")
_PREFERENCE_FAVOURITE_RE = re.compile(
    r"\b(?:my|[A-Z][a-z]+(?:\s+[A-Z][a-z]+)?'s)\s+"
    r"(?:favourite|favorite)\b[^.!?]*\bis\b", re.IGNORECASE)
_HABITUAL_VERBS = frozenset([
    "takes", "take", "has", "have", "prefers", "prefer", "likes", "like",
    "works", "work", "meets", "meet", "eats", "eat", "drinks", "drink",
    "goes", "go", "wakes", "wake", "starts", "start", "ends", "end",
    "schedules", "schedule", "books", "book", "reads", "read", "runs",
    "run", "walks", "walk", "sleeps", "sleep",
])
_ALWAYS_NEVER_RE = re.compile(
    r"\b(?:always|never)\s+([a-z]+)\b", re.IGNORECASE)
_ONE_OFF_MARKERS = ("yesterday", "today", "tomorrow", "once", "just now",
                    "last week", "last month", "last year", "this morning",
                    "this afternoon", "this evening")


def detect_preference(text: str) -> bool:
    """True when `text` states an implicit preference or stable trait.

    Conservative, deterministic patterns only (see the module docstring):
    "<Name> prefers/likes/dislikes/loves/hates ...", "I prefer/like/
    dislike/love/hate ...", "my favourite/favorite ... is ...",
    "<Name>'s favourite/favorite ... is ...", and "always/never
    <habitual verb> ..." for a stable trait — the last only when the
    sentence carries no one-off marker (yesterday/today/tomorrow/once
    ...) and the verb is a habitual one. Questions (ending in "?"),
    one-off mentions ("I ate spicy food yesterday") and bare
    acknowledgements never match.
    """
    body = (text or "").strip()
    if not body or body.endswith("?"):
        return False
    if _PREFERENCE_NAME_VERB_RE.search(body):
        return True
    if _PREFERENCE_FAVOURITE_RE.search(body):
        return True
    m = _ALWAYS_NEVER_RE.search(body)
    if m and m.group(1).lower() in _HABITUAL_VERBS:
        low = body.lower()
        if not any(marker in low for marker in _ONE_OFF_MARKERS):
            return True
    return False


def _memory_module():
    """The engine module, imported lazily at call time.

    The engine is reloaded per test against a fresh temp store, so a
    top-level import here would bind a stale module. Resolving it on
    each call picks up whichever `memory` module is current — the
    top-level one when the memory_engine directory is on sys.path (the
    test layout), else the package module.
    """
    try:
        import memory as _m
        return _m
    except ImportError:
        from memory_engine import memory as _m
        return _m


def ingest_atomic_turn(topic, turn_text, session_date, session_id,
                       turn_id, role, tags, actor, epistemic_status,
                       update_key=None) -> list[dict]:
    """Split one turn into atomic facts and store each one.

    The turn header ("[sid S<n> <date>] speaker: text") is parsed into
    structured fields; the body is split into sentences; each sentence
    is resolved to its own event date (relative phrases per sentence,
    falling back to the session date); and each fact is stored with
    store_with_update_check, so a direct attribute conflict supersedes
    the old fact instead of co-existing with it.

    Every split fact shares the same session_id and turn_id, carries an
    incrementing sub_fact_idx (0, 1, 2, ...), and keeps the existing
    content prefix "[<session_id> T<turn_id> <event_date>] <role>: ..."
    so parse_stored_turn keeps working. A short context header
    ("[<session_id> <event_date> | <speaker>]") is also prepended to
    each fact body so pronouns/subjects are never orphaned from their
    speaker. Tags are the caller tags plus session/turn tags, plus
    "preference" when the fact states an implicit preference (see
    detect_preference). valid_from is the event date at midnight UTC
    when an event date is known, else None (so the fact stays
    assumed_ingestion). Returns the stored records, in fact order.
    """
    mem = _memory_module()
    header = parse_turn_header(turn_text)
    sid = session_id if session_id is not None else header["session_id"]
    speaker = header["speaker"] or role
    anchor = _as_date(header["session_date"])
    if anchor is None:
        anchor = _as_date(session_date)
    body = header["body"]
    facts = split_turn_into_facts(body)
    stored: list[dict] = []
    for idx, fact in enumerate(facts):
        event_date = event_date_for_text(fact, anchor)
        valid_from = f"{event_date}T00:00:00+00:00" if event_date else None
        date_str = event_date or (anchor.isoformat() if anchor else "")
        if sid is not None and turn_id is not None:
            prefix = f"[{sid} T{turn_id} {event_date or ''}]"
        elif sid is not None:
            prefix = f"[{sid} {event_date or ''}]"
        else:
            prefix = ""
        left = " ".join(part for part in [sid, date_str] if part)
        context = f"[{left} | {speaker}]" if left and speaker else ""
        label = speaker or role or "user"
        if prefix and context:
            content = f"{prefix} {label}: {context} {fact}"
        elif prefix:
            content = f"{prefix} {label}: {fact}"
        elif context:
            content = f"{label}: {context} {fact}"
        else:
            content = f"{label}: {fact}"
        fact_tags = list(tags) if tags else []
        if sid is not None and f"session:{sid}" not in fact_tags:
            fact_tags.append(f"session:{sid}")
        if turn_id is not None and f"turn:{turn_id}" not in fact_tags:
            fact_tags.append(f"turn:{turn_id}")
        if detect_preference(fact) and PREFERENCE_TAG not in fact_tags:
            fact_tags.append(PREFERENCE_TAG)
        rec = mem.store_with_update_check(
            topic=topic, content=content, tags=fact_tags, actor=actor,
            epistemic_status=epistemic_status, valid_from=valid_from,
            event_date=event_date, session_id=sid, turn_id=turn_id,
            role=speaker, sub_fact_idx=idx, update_key=update_key)
        stored.append(rec)
    return stored


def ingest_atomic_window(turns, topic, tags=None, actor="agent",
                         epistemic_status="user_stated",
                         session_id=None) -> list[dict]:
    """Ingest a list of turns in order, as one batched window.

    Each turn is a dict with "text" (or "turn_text"), and optional
    "session_date", "session_id", "turn_id", "role", "update_key" and
    "tags". Turns are processed in list order — no per-turn LLM call,
    no per-turn supersede lookup beyond the deterministic update check
    inside ingest_atomic_turn — and the running session date is passed
    down the window: a turn that carries a new session date updates the
    running date, and a turn without one inherits the current running
    date. Returns the stored records for the whole window, in order.
    """
    stored: list[dict] = []
    running_date = None
    for turn in turns or []:
        text = turn.get("text", turn.get("turn_text", ""))
        turn_date = _as_date(turn.get("session_date"))
        if turn_date is not None:
            running_date = turn_date
        turn_tags = list(tags) if tags else []
        turn_tags.extend(turn.get("tags") or [])
        stored.extend(ingest_atomic_turn(
            topic=topic, turn_text=text, session_date=running_date,
            session_id=turn.get("session_id", session_id),
            turn_id=turn.get("turn_id"), role=turn.get("role"),
            tags=turn_tags, actor=actor,
            epistemic_status=turn.get("epistemic_status", epistemic_status),
            update_key=turn.get("update_key")))
    return stored
