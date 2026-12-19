/* mem20 shop — login and My products.
 *
 * Same origin as the account API, so no CORS is involved: the page posts to
 * /api/accounts/login, keeps the session token in sessionStorage (this tab
 * only, gone when the tab closes), and renders the account's entitlements
 * from the live API. Nothing here is hardcoded: product names, prices and
 * what each product unlocks all come from /api/accounts/entitlements, and
 * the MCP address comes from /api/accounts/mcp.
 *
 * The password is never stored, never logged, and the password field is
 * cleared after every attempt. The token is shown masked until the customer
 * asks to see it, because it is a bearer credential.
 */
(function () {
  "use strict";

  var TOKEN_KEY = "mem20-session-token";
  var USER_KEY = "mem20-session-user";
  var policy = null;

  function $(id) { return document.getElementById(id); }

  function session() {
    try {
      return {
        token: window.sessionStorage.getItem(TOKEN_KEY) || "",
        username: window.sessionStorage.getItem(USER_KEY) || "",
      };
    } catch (e) { return { token: "", username: "" }; }
  }

  function saveSession(token, username) {
    try {
      window.sessionStorage.setItem(TOKEN_KEY, token);
      window.sessionStorage.setItem(USER_KEY, username);
    } catch (e) {}
  }

  function clearSession() {
    try {
      window.sessionStorage.removeItem(TOKEN_KEY);
      window.sessionStorage.removeItem(USER_KEY);
    } catch (e) {}
  }

  function esc(text) {
    return String(text == null ? "" : text)
      .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
      .replace(/"/g, "&quot;").replace(/'/g, "&#39;");
  }

  function money(cents, kind) {
    if (typeof cents !== "number" || cents <= 0) return null;
    var label = "$" + (cents / 100).toLocaleString("en-US", {
      minimumFractionDigits: 2, maximumFractionDigits: 2,
    });
    return kind === "subscription" ? label + "/mo" : label;
  }

  function show(el) { el.hidden = false; }
  function hide(el) { el.hidden = true; }

  function setError(text) {
    var el = $("login-error");
    if (!text) { hide(el); el.textContent = ""; return; }
    el.textContent = text;
    show(el);
  }

  /* --- theme (same behaviour as the catalog page) --- */
  (function theme() {
    var btn = $("theme-btn");
    if (!btn) return;
    btn.addEventListener("click", function () {
      var root = document.documentElement;
      var next = root.getAttribute("data-theme") === "light" ? "dark" : "light";
      root.setAttribute("data-theme", next);
      try { window.localStorage.setItem("mem20-theme", next); } catch (e) {}
    });
  })();

  /* --- views --- */
  function showLogin(message) {
    hide($("products-section"));
    show($("login-section"));
    setError(message || "");
    var pw = $("login-password");
    if (pw) pw.value = "";
  }

  function showProducts() {
    hide($("login-section"));
    show($("products-section"));
  }

  /* --- API --- */
  function api(path, options) {
    var opts = options || {};
    var headers = { "Accept": "application/json" };
    if (opts.body !== undefined) headers["Content-Type"] = "application/json";
    var s = session();
    if (opts.auth && s.token) headers["Authorization"] = "Bearer " + s.token;
    return window.fetch(path, {
      method: opts.method || "GET",
      headers: headers,
      body: opts.body === undefined ? undefined : JSON.stringify(opts.body),
    });
  }

  function tokenRevealed() { return $("token-value").dataset.revealed === "1"; }

  function renderConnect(mcp) {
    var endpoint = mcp.public_endpoint || mcp.endpoint;
    $("mcp-endpoint").textContent = endpoint;
    $("mcp-public").textContent = mcp.public_endpoint
      ? "Live at " + mcp.public_endpoint
      : "Not live yet — " + mcp.note;
    $("mcp-note").textContent = mcp.note;
    renderConfig(endpoint);
  }

  function renderConfig(endpoint) {
    var s = session();
    var pre = $("mcp-config");
    var shown = tokenRevealed() ? s.token : "••••••••••••••••";
    var config = {
      mcpServers: {
        mem20: {
          url: endpoint.replace(/\/$/, "") + "/",
          headers: { Authorization: "Bearer " + shown },
        },
      },
    };
    pre.textContent = JSON.stringify(config, null, 2);
  }

  function copyText(text, btn, doneLabel) {
    var done = function () {
      var original = btn.textContent;
      btn.textContent = doneLabel || "Copied";
      window.setTimeout(function () { btn.textContent = original; }, 1500);
    };
    if (navigator.clipboard && navigator.clipboard.writeText) {
      navigator.clipboard.writeText(text).then(done, function () { fallbackCopy(text); done(); });
    } else {
      fallbackCopy(text);
      done();
    }
  }

  function fallbackCopy(text) {
    var ta = document.createElement("textarea");
    ta.value = text;
    ta.setAttribute("readonly", "");
    ta.style.position = "absolute";
    ta.style.left = "-9999px";
    document.body.appendChild(ta);
    ta.select();
    try { document.execCommand("copy"); } catch (e) {}
    document.body.removeChild(ta);
  }

  /* --- products --- */
  function productCard(item) {
    var price = money(item.amount_cents, item.kind);
    var domains = (item.domains || []).join(", ");
    var unlocks = item.tool_count
      ? item.domains.length + " domain" + (item.domains.length === 1 ? "" : "s")
        + " · " + item.tool_count + " tool" + (item.tool_count === 1 ? "" : "s")
      : "No tools on the hosted surface";
    var article = document.createElement("article");
    article.className = "card";
    article.setAttribute("data-state", "buyable");
    article.innerHTML =
      '<span class="badge g">' + esc(item.source) + "</span>" +
      '<span class="kind">' + esc(item.kind === "subscription" ? "Subscription" : "One-time") + "</span>" +
      "<h4>" + esc(item.name) + "</h4>" +
      '<p class="desc">' + esc(item.description) + "</p>" +
      '<div class="offer"><span class="offer-label">Unlocks</span><ul><li>' +
      esc(unlocks) +
      (domains ? "<br><span class=\"muted\">" + esc(domains) + "</span>" : "") +
      "</li></ul></div>" +
      (item.docs_url
        ? '<a class="docs-link" href="' + esc(item.docs_url) + '" target="_blank" rel="noopener">Read the docs ↗</a>'
        : "") +
      '<div class="card-foot">' +
      (price
        ? '<span class="price">' + esc(price) + "</span>"
        : '<span class="price none">price not set</span>') +
      '<a class="btn btn-primary btn-sm" href="#connect-panel">Use it</a>' +
      "</div>";
    return article;
  }

  function renderProducts(me, catalog) {
    var byId = {};
    catalog.forEach(function (item) { byId[item.id] = item; });
    var grid = $("products");
    grid.innerHTML = "";
    var mine = (me.entitlements || []).map(function (id) { return byId[id]; })
      .filter(function (item) { return !!item; });
    var missing = (me.entitlements || []).filter(function (id) { return !byId[id]; });
    mine.forEach(function (item) { grid.appendChild(productCard(item)); });
    if (missing.length) {
      var note = document.createElement("p");
      note.className = "muted small";
      note.textContent = "The account also holds " + missing.length +
        " entitlement" + (missing.length === 1 ? "" : "s") +
        " the current catalog does not describe (" + missing.join(", ") +
        ") — the shop was not able to name them, so they are not listed above.";
      grid.appendChild(note);
    }
    if (mine.length === 0) show($("no-products")); else hide($("no-products"));
  }

  function sessionExpired() {
    clearSession();
    showLogin("Your session expired. Log in again.");
  }

  function loadAccount() {
    return api("/api/accounts/me", { auth: true }).then(function (res) {
      if (res.status === 401) { sessionExpired(); return null; }
      if (!res.ok) throw new Error("me failed: " + res.status);
      return res.json();
    }).then(function (me) {
      if (!me) return;
      $("who-name").textContent = me.username;
      showProducts();
      return Promise.all([
        api("/api/accounts/entitlements").then(function (res) {
          if (!res.ok) throw new Error("entitlements failed: " + res.status);
          return res.json();
        }),
        api("/api/accounts/mcp").then(function (res) {
          if (!res.ok) throw new Error("mcp failed: " + res.status);
          return res.json();
        }),
      ]).then(function (results) {
        renderProducts(me, results[0].entitlements || []);
        renderConnect(results[1]);
      });
    }).catch(function () {
      showLogin("Could not reach the shop. Check your connection and try again.");
    });
  }

  /* --- login --- */
  $("login-form").addEventListener("submit", function (event) {
    event.preventDefault();
    var username = $("login-username").value.trim();
    var password = $("login-password").value;
    if (!username || !password) {
      setError("Enter a username and password.");
      return;
    }
    var btn = $("login-submit");
    btn.disabled = true;
    btn.textContent = "Logging in…";
    api("/api/accounts/login", {
      method: "POST",
      body: { username: username, password: password },
    }).then(function (res) {
      if (res.status === 401) { setError("Invalid username or password."); return null; }
      if (res.status === 423) {
        setError("This account is locked after too many wrong passwords." +
          (policy ? " Wait " + Math.round(policy.lockout_seconds / 60) + " minutes, then try again." : " Wait a while, then try again."));
        return null;
      }
      if (res.status === 400) { setError("Enter a username and password."); return null; }
      if (!res.ok) throw new Error("login failed: " + res.status);
      return res.json();
    }).then(function (body) {
      if (!body) return;
      saveSession(body.token, body.username);
      $("login-password").value = "";
      setError("");
      loadAccount();
    }).catch(function () {
      setError("Could not reach the shop. Check your connection and try again.");
    }).finally(function () {
      btn.disabled = false;
      btn.textContent = "Log in";
    });
  });

  /* --- logout --- */
  $("logout-btn").addEventListener("click", function () {
    clearSession();
    $("token-value").value = "••••••••••••••••";
    $("token-value").dataset.revealed = "0";
    $("token-show").textContent = "Show";
    $("mcp-config").textContent = "Sign in to see your connection config.";
    showLogin("");
  });

  /* --- token show / copy --- */
  $("token-show").addEventListener("click", function () {
    var input = $("token-value");
    var s = session();
    if (tokenRevealed()) {
      input.value = "••••••••••••••••";
      input.dataset.revealed = "0";
      this.textContent = "Show";
    } else {
      input.value = s.token;
      input.dataset.revealed = "1";
      this.textContent = "Hide";
    }
    loadConfigAgain();
  });

  function loadConfigAgain() {
    api("/api/accounts/mcp").then(function (res) {
      if (!res.ok) return;
      return res.json();
    }).then(function (mcp) {
      if (mcp) renderConfig(mcp.public_endpoint || mcp.endpoint);
    }).catch(function () {});
  }

  $("token-copy").addEventListener("click", function () {
    copyText(session().token, this);
  });

  $("config-copy").addEventListener("click", function () {
    var s = session();
    if (!s.token) return;
    api("/api/accounts/mcp").then(function (res) {
      if (!res.ok) return;
      return res.json();
    }).then(function (mcp) {
      if (!mcp) return;
      var endpoint = (mcp.public_endpoint || mcp.endpoint).replace(/\/$/, "") + "/";
      var config = {
        mcpServers: {
          mem20: {
            url: endpoint,
            headers: { Authorization: "Bearer " + s.token },
          },
        },
      };
      copyText(JSON.stringify(config, null, 2), $("config-copy"));
    }).catch(function () {});
  });

  /* --- claim a guest purchase --- */
  $("claim-form").addEventListener("submit", function (event) {
    event.preventDefault();
    var email = $("claim-email").value.trim();
    var password = $("claim-password").value;
    var result = $("claim-result");
    var s = session();
    if (!email || !password) {
      result.textContent = "Enter the email you paid with and your password.";
      result.style.color = "var(--bad)";
      show(result);
      return;
    }
    var btn = $("claim-submit");
    btn.disabled = true;
    btn.textContent = "Claiming…";
    api("/api/accounts/claim", {
      method: "POST",
      body: { username: s.username, password: password, email: email },
    }).then(function (res) {
      if (res.status === 401) {
        result.textContent = "That password does not match this account.";
        result.style.color = "var(--bad)";
        return null;
      }
      if (res.status === 409) {
        result.textContent = "This account already has a different email.";
        result.style.color = "var(--bad)";
        return null;
      }
      if (res.status === 400) {
        result.textContent = "Check the email address and try again.";
        result.style.color = "var(--bad)";
        return null;
      }
      if (!res.ok) throw new Error("claim failed: " + res.status);
      return res.json();
    }).then(function (body) {
      if (!body) return;
      var attached = body.attached || [];
      var skipped = body.skipped || [];
      if (attached.length) {
        result.textContent = "Claimed " + attached.length + " purchase" +
          (attached.length === 1 ? "" : "s") + ": " + attached.join(", ") + ".";
        result.style.color = "var(--grounded)";
        $("claim-password").value = "";
        loadAccount();
      } else if (skipped.length) {
        result.textContent = "Nothing attached: " +
          skipped.map(function (x) { return x.sku_id + " (" + x.reason + ")"; }).join("; ") + ".";
        result.style.color = "var(--simulated)";
      } else {
        result.textContent = "No purchases found for that email.";
        result.style.color = "var(--muted)";
      }
      show(result);
    }).catch(function () {
      result.textContent = "Could not reach the shop. Check your connection and try again.";
      result.style.color = "var(--bad)";
      show(result);
    }).finally(function () {
      btn.disabled = false;
      btn.textContent = "Claim my purchases";
    });
  });

  /* --- policy: the numbers on this page come from the server constants --- */
  api("/api/accounts/policy").then(function (res) {
    return res.ok ? res.json() : null;
  }).then(function (body) {
    if (!body) return;
    policy = body;
    $("lockout-note").textContent =
      body.max_failed_attempts + " wrong passwords lock the account for " +
      Math.round(body.lockout_seconds / 60) + " minutes.";
    $("token-ttl-note").textContent =
      " (" + Math.round(body.session_ttl_seconds / 86400) + " days)";
  }).catch(function () {});

  /* --- boot: a stored token means try the account, else show the form --- */
  if (session().token) {
    loadAccount();
  } else {
    showLogin("");
  }
})();
