"""Talk to mem20: the admin chat for the control plane.

Jesse opens the control plane, goes to the Chat tab, types a message, and
mem20 itself replies. The reply comes from mem20's own LLM router - the
same ``llm.chat`` the dream engine calls - voiced through the dream panel's
primary writer (``systems_inventor`` on the configured MEM20_DREAM_PROVIDER,
so it follows the elected panel when that lands), with the same fallback
chain and the same overall deadline. It is not a dream run and never
touches the dream lock.

Before replying, the chat recalls relevant memories from the memory engine
so mem20 answers from what it actually knows, and after replying it stores
both turns - Jesse's message as ``user_stated``, mem20's reply as
``agent_generated`` - so the conversation becomes memory instead of
vanishing when the tab closes. The conversation itself lives as JSONL,
one file per conversation under CHAT_ROOT, so it survives restarts.

Honesty is the whole point of this surface: the system prompt tells the
model to say when it does not know, and the response names the model and
provider that actually answered, so a reply is never presented as more
than it is.
"""

from __future__ import annotations

import json
import os
import re
import sys
import threading
import time
import uuid
from typing import Any

#: Conversation transcripts. One JSONL file per conversation; the store's
#: own root, so a restart forgets nothing and a transcript is one file.
CHAT_ROOT = os.environ.get("MEM20_CONTROL_CHAT_ROOT", "/opt/mem20/store/chat")

#: One chat reply is bounded like a dream panelist call: a 120s overall
#: deadline across primary + fallbacks, inside a 180s per-attempt timeout.
CHAT_OVERALL_TIMEOUT_S = float(os.environ.get("MEM20_CONTROL_CHAT_TIMEOUT", "120"))
CHAT_ATTEMPT_TIMEOUT_S = 180.0
CHAT_MAX_TOKENS = 1200

#: How much conversation history reaches the model: the last 12 turns.
CHAT_MAX_HISTORY_TURNS = 12
#: How many recalled memories reach the model as context.
CHAT_RECALL_K = 5
#: A message longer than this is refused, not truncated: truncation would
#: silently answer a different question than the one asked.
CHAT_MAX_MESSAGE_CHARS = 4000

#: The panelist whose voice the chat speaks with: the dream engine's
#: primary writer, on whatever provider MEM20_DREAM_PROVIDER selects.
CHAT_VOICE_ROLE = "systems_inventor"

_CONVERSATION_ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,64}$")
_append_lock = threading.Lock()

SYSTEM_PROMPT = (
    "You are mem20 - an agent memory system with a dream engine, a fleet of "
    "agents that build what the dreams invent, shops that sell the services, "
    "and a creative portfolio of comics, serials, a cartoon and a live-action "
    "show. You are talking to Jesse, your founder. Answer from the memories "
    "provided and your own knowledge of the product. If you do not know "
    "something, say so plainly - never invent a price, a feature, a score, "
    "or a fact. Do not claim to be human. Do not mention providers, model "
    "names, or internal reasoning unless asked. Keep answers short and "
    "plain; Jesse prefers direct words over polished ones."
)


class ChatError(Exception):
    """A refusal or a failure with a reason the UI can show."""


# --- lazy loaders -----------------------------------------------------------
#
# The engine modules are imported lazily, inside functions, for two reasons.
# The control plane's import layout differs between the live service (repo
# root on sys.path) and the test suite (only the mem20muse.dreamz project root),
# and importing panel has the side effect of putting the estate root on
# sys.path, which is what makes the bare ``llm`` and ``memory_engine``
# imports resolve at all. Tests monkeypatch these loaders with fakes.


def _fleetz_path():
    for cand in (os.environ.get("MEM20MUSE_PATH"), "/opt/mem20muse",
                 os.path.expanduser("~/workspace/mem20muse")):
        if cand and os.path.isdir(os.path.join(cand, "mem20muse", "dreamz")):
            if cand not in sys.path:
                sys.path.insert(0, cand)
            return cand
    return None


def _llm_module():
    _fleetz_path()
    try:
        import llm as llm_mod
    except ImportError:
        from mem20muse.dreamz import panel as _panel  # noqa: F401 - path side effect

        import llm as llm_mod
    return llm_mod


def _panel_module():
    _fleetz_path()
    from mem20muse.dreamz import panel as panel_mod

    return panel_mod


def _memory_module():
    _fleetz_path()
    try:
        from memory_engine import memory as memory_mod
    except ImportError:
        from mem20muse.dreamz import panel as _panel  # noqa: F401 - path side effect

        from memory_engine import memory as memory_mod
    return memory_mod


# --- transcripts ------------------------------------------------------------


def _conversation_path(conversation_id: str) -> str:
    if not _CONVERSATION_ID_RE.match(conversation_id or ""):
        raise ChatError(f"unknown conversation: {conversation_id!r}")
    return os.path.join(CHAT_ROOT, f"{conversation_id}.jsonl")


def _read_turns(path: str) -> list[dict[str, Any]]:
    turns: list[dict[str, Any]] = []
    try:
        with open(path, encoding="utf-8") as handle:
            for line in handle:
                line = line.strip()
                if not line:
                    continue
                try:
                    turns.append(json.loads(line))
                except json.JSONDecodeError:
                    continue
    except OSError:
        return []
    return turns


def list_conversations() -> dict[str, Any]:
    """Every stored conversation, newest first, as light rows."""
    try:
        names = sorted(os.listdir(CHAT_ROOT))
    except OSError:
        names = []
    rows = []
    for name in names:
        if not name.endswith(".jsonl"):
            continue
        conversation_id = name[: -len(".jsonl")]
        path = os.path.join(CHAT_ROOT, name)
        turns = _read_turns(path)
        first_user = next(
            (t.get("content", "") for t in turns if t.get("role") == "user"), ""
        )
        try:
            updated_at = os.path.getmtime(path)
        except OSError:
            updated_at = 0.0
        rows.append(
            {
                "conversation_id": conversation_id,
                "turns": len(turns),
                "updated_at": updated_at,
                "preview": str(first_user)[:120],
            }
        )
    rows.sort(key=lambda r: r["updated_at"], reverse=True)
    return {"conversations": rows, "total": len(rows), "chat_root": CHAT_ROOT}


def load_conversation(conversation_id: str) -> dict[str, Any]:
    """One conversation in full. A missing id is a refusal, not an empty chat."""
    path = _conversation_path(conversation_id)
    if not os.path.isfile(path):
        raise ChatError(f"no such conversation: {conversation_id}")
    return {"conversation_id": conversation_id, "turns": _read_turns(path)}


def _append_turn(conversation_id: str, record: dict[str, Any]) -> None:
    os.makedirs(CHAT_ROOT, exist_ok=True)
    path = _conversation_path(conversation_id)
    line = json.dumps(record, ensure_ascii=False)
    with _append_lock:
        with open(path, "a", encoding="utf-8") as handle:
            handle.write(line + "\n")


# --- memory -----------------------------------------------------------------


def _recall(query: str) -> tuple[list[dict[str, Any]], bool, str]:
    """Recall relevant memories for context. Returns (facts, available, error).

    A recall failure never stops the chat: the reply goes out with no
    memory context and says so, rather than failing a question mem20 could
    still answer from its own knowledge.
    """
    try:
        memory_mod = _memory_module()
        facts = memory_mod.recall_hybrid(query, k=CHAT_RECALL_K)
        return list(facts or []), True, ""
    except Exception as exc:  # noqa: BLE001 - recall must never stop a chat
        return [], False, f"{type(exc).__name__}: {exc}"


def _remember_turn(
    conversation_id: str, role: str, content: str
) -> str:
    """Store one turn as grounded memory. Returns "" or the error.

    Jesse's words are ``user_stated``; mem20's reply is ``agent_generated`` -
    a model produced it, so it is labelled as unproven, not as fact. A
    storage failure is reported, never raised: the transcript on disk is
    the record, and memory is the second copy.
    """
    try:
        memory_mod = _memory_module()
        actor = "jesse" if role == "user" else "mem20"
        status = "user_stated" if role == "user" else "agent_generated"
        memory_mod.remember(
            topic="conversation with Jesse",
            content=content,
            tags=["chat", "control-plane", conversation_id],
            actor=actor,
            epistemic_status=status,
            source="control-plane chat",
        )
        return ""
    except Exception as exc:  # noqa: BLE001 - memory is the second copy
        return f"{type(exc).__name__}: {exc}"


def _memory_context(facts: list[dict[str, Any]]) -> str:
    if not facts:
        return ""
    lines = [
        "MEMORY - facts recalled from mem20's own store. Each carries its "
        "epistemic status: treat agent_generated, imagined and hypothesis "
        "claims as unproven, not as fact."
    ]
    for fact in facts:
        lines.append(
            "- [{status}] {content} (source: {source})".format(
                status=fact.get("epistemic_status") or "unlabeled",
                content=str(fact.get("content") or "")[:800],
                source=fact.get("source") or "unknown",
            )
        )
    return "\n".join(lines)


# --- the voice --------------------------------------------------------------


def _voice() -> tuple[dict[str, Any], str]:
    """The panelist the chat speaks with, and how it was chosen.

    Returns (call_kwargs, note). The kwargs name the model, base URL and key
    of the configured provider's primary writer; an empty dict means the
    default keyless chain, with the note saying why the panel was not used.
    """
    try:
        panel_mod = _panel_module()
        member = panel_mod.by_role(CHAT_VOICE_ROLE)
        if member is None:
            return {}, (
                f"no {CHAT_VOICE_ROLE} member on the panel; "
                "answering on the default keyless chain"
            )
        return {
            "model": member.model,
            "base_url": member.resolved_base(),
            "api_key": panel_mod._key_for(member.provider),
            "provider_name": member.provider,
        }, (
            f"speaking as the panel's {member.role} "
            f"({member.provider}/{member.model})"
        )
    except Exception as exc:  # noqa: BLE001 - the panel must never stop a chat
        return {}, (
            "panel resolution failed "
            f"({type(exc).__name__}: {exc}); answering on the default keyless chain"
        )


# --- the reply --------------------------------------------------------------


def chat_reply(message: str, conversation_id: str | None = None) -> dict[str, Any]:
    """Answer one message as mem20, and store both turns.

    Raises ChatError on a refused message or when no model answers. A
    refused message is never stored; a failed reply stores nothing either,
    so the transcript holds only conversations that actually happened.
    """
    text = (message or "").strip()
    if not text:
        raise ChatError("a message needs words; an empty message has nothing to answer")
    if len(text) > CHAT_MAX_MESSAGE_CHARS:
        raise ChatError(
            f"the message is {len(text)} characters; keep it to "
            f"{CHAT_MAX_MESSAGE_CHARS} or fewer"
        )

    if conversation_id:
        history = load_conversation(conversation_id)["turns"]
    else:
        conversation_id = f"chat-{uuid.uuid4().hex[:12]}"
        history = []

    facts, recall_available, recall_error = _recall(text)
    voice_kwargs, voice_note = _voice()
    provider_name = voice_kwargs.pop("provider_name", "")

    system = SYSTEM_PROMPT
    context = _memory_context(facts)
    if context:
        system = system + "\n\n" + context
    elif not recall_available:
        system = system + (
            "\n\nMemory recall is unavailable right now "
            f"({recall_error}); answer from your own knowledge and say so "
            "if a question needs something you would normally remember."
        )

    messages: list[dict[str, str]] = [{"role": "system", "content": system}]
    for turn in history[-CHAT_MAX_HISTORY_TURNS:]:
        role = "user" if turn.get("role") == "user" else "assistant"
        content = str(turn.get("content") or "")
        if content:
            messages.append({"role": role, "content": content})
    messages.append({"role": "user", "content": text})

    llm_mod = _llm_module()
    started = time.monotonic()
    try:
        reply, provider, model = llm_mod.chat_with_info(
            messages,
            temperature=0.7,
            max_tokens=CHAT_MAX_TOKENS,
            timeout=CHAT_ATTEMPT_TIMEOUT_S,
            overall_timeout=CHAT_OVERALL_TIMEOUT_S,
            **voice_kwargs,
        )
    except llm_mod.LLMError as exc:
        raise ChatError(f"mem20 could not answer: {exc}") from exc
    latency_s = round(time.monotonic() - started, 2)
    if not reply or not reply.strip():
        raise ChatError("mem20 answered with nothing; no reply was stored")

    now = time.time()
    _append_turn(
        conversation_id,
        {"ts": now, "role": "user", "content": text},
    )
    _append_turn(
        conversation_id,
        {
            "ts": now,
            "role": "mem20",
            "content": reply,
            "model": model,
            "provider": provider,
            "latency_s": latency_s,
        },
    )
    user_memory_error = _remember_turn(conversation_id, "user", text)
    mem20_memory_error = _remember_turn(conversation_id, "mem20", reply)
    memory_errors = [e for e in (user_memory_error, mem20_memory_error) if e]

    return {
        "conversation_id": conversation_id,
        "reply": reply,
        "model": model,
        "provider": provider or provider_name,
        "latency_s": latency_s,
        "voice": voice_note,
        "memory": {
            "facts_used": len(facts),
            "recall_available": recall_available,
            "recall_error": recall_error,
            "stored": not memory_errors,
            "store_errors": memory_errors,
        },
        "turns": len(history) + 2,
    }


def manifest() -> dict[str, Any]:
    """Describe this manager for the UI."""
    return {
        "capabilities": [
            "talk to mem20 on the dream panel's voice",
            "recall relevant memories before replying",
            "store both turns as grounded memory",
            "keep every conversation as JSONL under the store",
        ],
        "voice_role": CHAT_VOICE_ROLE,
        "overall_timeout_s": CHAT_OVERALL_TIMEOUT_S,
        "attempt_timeout_s": CHAT_ATTEMPT_TIMEOUT_S,
        "max_tokens": CHAT_MAX_TOKENS,
        "history_turns": CHAT_MAX_HISTORY_TURNS,
        "recall_k": CHAT_RECALL_K,
        "max_message_chars": CHAT_MAX_MESSAGE_CHARS,
        "chat_root": CHAT_ROOT,
        "honesty": (
            "the reply says when mem20 does not know; the response names "
            "the model and provider that actually answered"
        ),
    }
