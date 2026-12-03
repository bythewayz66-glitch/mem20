import React, { useEffect, useRef, useState } from "react";
import { ErrorBanner } from "../components/Banner.jsx";
import { useResource } from "../hooks.js";
import { getJSON, postJSON } from "../api.js";

// A chat reply is bounded by the 120s overall deadline, plus recall time,
// so the client waits 180s before calling it a timeout.
const CHAT_TIMEOUT_MS = 180000;

/**
 * Talk to mem20.
 *
 * The list on the left is every stored conversation; the right is the
 * selected one, with a composer underneath. Each mem20 reply names the
 * model and provider that actually answered, and how long it took - the
 * attribution is part of the answer, not a footnote, because a reply
 * that hides where it came from is how a guess starts looking like a fact.
 */
export default function Chat() {
  const list = useResource("/api/chat");
  const [selected, setSelected] = useState(null);
  const [turns, setTurns] = useState([]);
  const [draft, setDraft] = useState("");
  const [sending, setSending] = useState(false);
  const [error, setError] = useState(null);
  const [lastMeta, setLastMeta] = useState(null);
  const bottomRef = useRef(null);

  useEffect(() => {
    if (!selected) {
      setTurns([]);
      return;
    }
    let cancelled = false;
    getJSON(`/api/chat/${selected}`)
      .then((detail) => {
        if (!cancelled) setTurns(detail.turns || []);
      })
      .catch((err) => {
        if (!cancelled) setError(err);
      });
    return () => {
      cancelled = true;
    };
  }, [selected]);

  useEffect(() => {
    if (bottomRef.current) bottomRef.current.scrollIntoView();
  }, [turns, sending]);

  async function send() {
    const message = draft.trim();
    if (!message || sending) return;
    setSending(true);
    setError(null);
    setDraft("");
    try {
      const reply = await postJSON(
        "/api/chat",
        { message, ...(selected ? { conversation_id: selected } : {}) },
        { timeoutMs: CHAT_TIMEOUT_MS },
      );
      if (!selected) setSelected(reply.conversation_id);
      setTurns((prev) => [
        ...prev,
        { role: "user", content: message },
        {
          role: "mem20",
          content: reply.reply,
          model: reply.model,
          provider: reply.provider,
          latency_s: reply.latency_s,
        },
      ]);
      setLastMeta({
        model: reply.model,
        provider: reply.provider,
        latency_s: reply.latency_s,
        facts_used: reply.memory ? reply.memory.facts_used : 0,
        recall_available: reply.memory ? reply.memory.recall_available : true,
        voice: reply.voice,
      });
      list.refresh();
    } catch (err) {
      setError(err);
      setDraft(message);
    } finally {
      setSending(false);
    }
  }

  function startNew() {
    setSelected(null);
    setTurns([]);
    setLastMeta(null);
    setError(null);
  }

  const conversations = (list.data && list.data.conversations) || [];

  return (
    <div className="tab-pane">
      <p className="muted">
        Talk to mem20 itself. It answers from its own memory and the dream
        panel&apos;s voice, and says when it doesn&apos;t know.
      </p>

      <div className="split">
        <div className="split-list">
          <button type="button" className="btn btn-primary" onClick={startNew}>
            new conversation
          </button>
          {list.error ? (
            <ErrorBanner title="/api/chat failed" error={list.error} onRetry={list.refresh} />
          ) : null}
          {conversations.length === 0 && !list.loading ? (
            <p className="muted">No conversations yet. Say hello.</p>
          ) : null}
          <ul className="chat-conversations">
            {conversations.map((row) => (
              <li key={row.conversation_id}>
                <button
                  type="button"
                  className={`chat-conversation${selected === row.conversation_id ? " chat-conversation-active" : ""}`}
                  onClick={() => setSelected(row.conversation_id)}
                >
                  <span className="chat-conversation-preview">
                    {row.preview || "(no first message)"}
                  </span>
                  <span className="mono muted">{row.turns} turns</span>
                </button>
              </li>
            ))}
          </ul>
        </div>

        <div className="split-detail">
          <div className="chat-list" aria-live="polite">
            {turns.length === 0 ? (
              <p className="muted">
                {selected
                  ? "This conversation is empty."
                  : "Ask mem20 anything - about the product, the fleet, what it remembers."}
              </p>
            ) : null}
            {turns.map((turn, index) => (
              <div
                key={`${turn.ts || index}-${index}`}
                className={`chat-msg${turn.role === "user" ? " chat-msg-user" : " chat-msg-mem20"}`}
              >
                <div className="chat-msg-role mono">
                  {turn.role === "user" ? "you" : "mem20"}
                </div>
                <div className="chat-msg-body">{turn.content}</div>
                {turn.role === "mem20" && (turn.model || turn.provider) ? (
                  <div className="chat-msg-meta mono muted">
                    {turn.model || "?"} · {turn.provider || "?"} ·{" "}
                    {turn.latency_s !== undefined ? `${turn.latency_s}s` : "?"}
                  </div>
                ) : null}
              </div>
            ))}
            {sending ? (
              <div className="chat-msg chat-msg-mem20">
                <div className="chat-msg-role mono">mem20</div>
                <div className="chat-msg-body muted">thinking…</div>
              </div>
            ) : null}
            <div ref={bottomRef} />
          </div>

          {lastMeta ? (
            <p className="mono muted chat-meta-line">
              last reply: {lastMeta.model} · {lastMeta.provider} · {lastMeta.latency_s}s ·{" "}
              {lastMeta.facts_used} memor{lastMeta.facts_used === 1 ? "y" : "ies"} used
              {lastMeta.recall_available ? "" : " · memory recall was down"}
              {lastMeta.voice ? ` · ${lastMeta.voice}` : ""}
            </p>
          ) : null}

          {error ? (
            <ErrorBanner title="mem20 could not answer" error={error} onRetry={() => setError(null)} />
          ) : null}

          <div className="chat-composer">
            <textarea
              className="input"
              rows={3}
              value={draft}
              placeholder="Talk to mem20…"
              aria-label="message to mem20"
              onChange={(event) => setDraft(event.target.value)}
              onKeyDown={(event) => {
                if (event.key === "Enter" && !event.shiftKey) {
                  event.preventDefault();
                  send();
                }
              }}
            />
            <button
              type="button"
              className="btn btn-primary"
              disabled={sending || !draft.trim()}
              onClick={send}
            >
              {sending ? "waiting…" : "send"}
            </button>
          </div>
          <p className="muted">Enter sends · Shift+Enter for a new line</p>
        </div>
      </div>
    </div>
  );
}
