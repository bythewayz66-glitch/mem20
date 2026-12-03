/* mem20 public chat widget.
 *
 * A floating "Ask mem20" button that opens a small chat panel. It talks to
 * the public chat endpoint - POST {apiBase}/api/chat-public - which answers
 * from the live catalog and the public docs only. No login, no actions, no
 * memory: the conversation lives only in this page, and the last few turns
 * are sent with each question so mem20 can follow up.
 *
 * Usage on the shops (same origin):  <script src="/static/chat-widget.js"></script>
 * Usage on docs (cross origin):      <script src="https://shop.mem20.com/static/chat-widget.js"
 *                                       data-api-base="https://shop.mem20.com"></script>
 * The styles are injected here so the widget needs no stylesheet: on the
 * shops it inherits the theme variables, on docs it falls back to its own.
 */
(function () {
  "use strict";

  var script = document.currentScript;
  var apiBase = "";
  if (script) {
    var attr = script.getAttribute("data-api-base");
    if (attr) apiBase = attr.replace(/\/+$/, "");
  }
  var endpoint = apiBase + "/api/chat-public";

  var CSS =
    ".mem20-chat-btn{position:fixed;right:18px;bottom:18px;z-index:9998;" +
    "background:var(--grounded,#2FD4C4);color:var(--on-grounded,#04181A);" +
    "border:1px solid var(--grounded,#2FD4C4);border-radius:999px;" +
    "padding:12px 18px;font:600 15px/1.2 var(--font-body,system-ui,sans-serif);" +
    "cursor:pointer;box-shadow:0 10px 30px -12px rgba(0,0,0,.7)}" +
    ".mem20-chat-btn:hover{transform:translateY(-2px)}" +
    ".mem20-chat-panel{position:fixed;right:18px;bottom:76px;z-index:9999;" +
    "width:min(360px,calc(100vw - 36px));max-height:min(520px,calc(100vh - 110px));" +
    "display:flex;flex-direction:column;background:var(--surface,#141730);" +
    "color:var(--text,#F1F3FF);border:1px solid var(--line,#262B4F);" +
    "border-radius:16px;box-shadow:0 24px 48px -20px rgba(0,0,0,.9);overflow:hidden}" +
    ".mem20-chat-head{display:flex;align-items:center;justify-content:space-between;" +
    "padding:12px 14px;border-bottom:1px solid var(--line,#262B4F);" +
    "font:600 15px/1.2 var(--font-body,system-ui,sans-serif)}" +
    ".mem20-chat-head button{background:none;border:0;color:var(--muted,#8E95BD);" +
    "font-size:18px;cursor:pointer;padding:2px 6px}" +
    ".mem20-chat-log{flex:1;overflow-y:auto;padding:12px 14px;display:flex;" +
    "flex-direction:column;gap:10px;font:400 14px/1.5 var(--font-body,system-ui,sans-serif)}" +
    ".mem20-chat-msg{max-width:88%;padding:8px 11px;border-radius:12px;white-space:pre-wrap;" +
    "overflow-wrap:break-word}" +
    ".mem20-chat-msg.user{align-self:flex-end;background:var(--surface-2,#1B1F3D)}" +
    ".mem20-chat-msg.mem20{align-self:flex-start;background:var(--bg-2,#0E1020);" +
    "border:1px solid var(--line,#262B4F)}" +
    ".mem20-chat-msg .mem20-chat-src{display:block;margin-top:6px;" +
    "font:400 11px/1.3 var(--font-mono,monospace);color:var(--muted,#8E95BD)}" +
    ".mem20-chat-form{display:flex;gap:8px;padding:10px 12px;" +
    "border-top:1px solid var(--line,#262B4F)}" +
    ".mem20-chat-form input{flex:1;min-width:0;background:var(--bg-2,#0E1020);" +
    "color:var(--text,#F1F3FF);border:1px solid var(--line,#262B4F);border-radius:10px;" +
    "padding:10px 12px;font:400 14px/1.4 var(--font-body,system-ui,sans-serif)}" +
    ".mem20-chat-form button{background:var(--grounded,#2FD4C4);" +
    "color:var(--on-grounded,#04181A);border:0;border-radius:10px;padding:0 16px;" +
    "font:600 14px/1 var(--font-body,system-ui,sans-serif);cursor:pointer}" +
    ".mem20-chat-form button:disabled{opacity:.5;cursor:default}";

  function el(tag, className, text) {
    var node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = text;
    return node;
  }

  function init() {
    var style = el("style");
    style.textContent = CSS;
    document.head.appendChild(style);

    var history = [];
    var open = false;
    var busy = false;

    var button = el("button", "mem20-chat-btn", "Ask mem20");
    button.setAttribute("type", "button");
    button.setAttribute("aria-label", "Ask mem20 about the product");
    document.body.appendChild(button);

    var panel = el("div", "mem20-chat-panel");
    panel.style.display = "none";
    panel.setAttribute("role", "dialog");
    panel.setAttribute("aria-label", "Ask mem20");

    var head = el("div", "mem20-chat-head");
    head.appendChild(el("span", null, "Ask mem20"));
    var close = el("button", null, "\u00d7");
    close.setAttribute("type", "button");
    close.setAttribute("aria-label", "Close chat");
    head.appendChild(close);
    panel.appendChild(head);

    var log = el("div", "mem20-chat-log");
    panel.appendChild(log);

    var form = el("div", "mem20-chat-form");
    var input = el("input");
    input.setAttribute("type", "text");
    input.setAttribute("placeholder", "Ask about mem20, pricing, features…");
    input.setAttribute("aria-label", "Your question");
    input.setAttribute("maxlength", "1000");
    var send = el("button", null, "Send");
    send.setAttribute("type", "button");
    form.appendChild(input);
    form.appendChild(send);
    panel.appendChild(form);
    document.body.appendChild(panel);

    function addMessage(role, text, src) {
      var msg = el("div", "mem20-chat-msg " + role, text);
      if (src) {
        var tag = el("span", "mem20-chat-src", src);
        msg.appendChild(tag);
      }
      log.appendChild(msg);
      log.scrollTop = log.scrollHeight;
      return msg;
    }

    function toggle() {
      open = !open;
      panel.style.display = open ? "flex" : "none";
      button.textContent = open ? "Close chat" : "Ask mem20";
      if (open) {
        if (!log.children.length) {
          addMessage(
            "mem20",
            "Hi - I am mem20. Ask me about the product, the plans, or what each service does. " +
              "If I don't know, I'll say so rather than guess."
          );
        }
        input.focus();
      }
    }

    async function ask() {
      var question = input.value.trim();
      if (!question || busy) return;
      busy = true;
      send.disabled = true;
      input.value = "";
      addMessage("user", question);
      var thinking = addMessage("mem20", "Thinking…");
      try {
        var response = await fetch(endpoint, {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ message: question, history: history.slice(-6) }),
        });
        var body = await response.json();
        thinking.remove();
        if (!response.ok) {
          var detail = (body && body.error) || ("HTTP " + response.status);
          if (body && body.retry_after_s) {
            detail += " - try again in " + Math.ceil(body.retry_after_s) + "s";
          }
          addMessage("mem20", "I can't answer right now: " + detail);
          return;
        }
        history.push({ role: "user", content: question });
        history.push({ role: "assistant", content: body.reply });
        var src = null;
        if (body.source === "docs-only") {
          src = "from the docs and catalog";
          if (body.note) src += " - " + body.note;
        } else if (body.model) {
          src = "answered by " + body.model;
          if (body.latency_s !== undefined) src += " in " + body.latency_s + "s";
        }
        addMessage("mem20", body.reply, src);
      } catch (err) {
        thinking.remove();
        addMessage(
          "mem20",
          "I can't reach the shop right now. The docs at https://docs.mem20.com " +
            "have the same product information."
        );
      } finally {
        busy = false;
        send.disabled = false;
        input.focus();
      }
    }

    button.addEventListener("click", toggle);
    close.addEventListener("click", toggle);
    send.addEventListener("click", ask);
    input.addEventListener("keydown", function (event) {
      if (event.key === "Enter") ask();
    });
  }

  if (document.readyState === "loading") {
    document.addEventListener("DOMContentLoaded", init);
  } else {
    init();
  }
})();
