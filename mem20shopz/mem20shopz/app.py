"""The storefront service: catalog pages, checkout, and the Stripe webhook."""

from __future__ import annotations

import os
from typing import Any

from fastapi import Body, FastAPI, HTTPException, Request
from fastapi.responses import HTMLResponse, JSONResponse, PlainTextResponse, Response

from . import account_provisioning, accounts_api, catalog, checkout, config, fresh, provisioning, public_chat, webhooks
from .__init__ import __version__
from .events import EventStore
from .webhooks import SIGNATURE_HEADER, WebhookError

# This service IS the deployment that owns account grants: a verified payment
# becomes an entitlement here. The provisioning module itself still ships
# dry-run-only; this registration is what makes the entitlement step real,
# and it is what /api/webhooks/status reports. Registration happens at
# import so both entry points get it — ``python -m mem20shopz`` serves
# through uvicorn, which imports this module directly.
provisioning.register("accountz", account_provisioning.handle)

STATIC_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "static")
EVENT_DB = os.environ.get("MEM20SHOP_EVENTS_DB", "/opt/mem20/store/shop/events.sqlite3")

app = FastAPI(
    title="mem20 shop",
    version=__version__,
    description="Storefront for the mem20 estate. Stripe Checkout, verified webhooks, one-time provisioning.",
)

app.include_router(accounts_api.router)

_store: EventStore | None = None


def store() -> EventStore:
    global _store
    if _store is None:
        _store = EventStore(EVENT_DB)
    return _store


# --- public catalog -------------------------------------------------------


@app.get("/api/health")
def health() -> dict[str, Any]:
    return {"status": "ok", "service": "mem20-shop", "version": __version__}


@app.get("/api/readiness")
def readiness() -> dict[str, Any]:
    """What the shop can and cannot do right now, and exactly why.

    Reported plainly so an operator can tell "not set up yet" from "broken".
    """
    return {
        **checkout.readiness(),
        "catalog": catalog.summary(),
        "surface": fresh.surface_counts(),
        "operator": fresh.operator(),
        "events": webhooks.status(store()),
    }


@app.get("/api/catalog")
def get_catalog() -> dict[str, Any]:
    return {
        "currency": catalog.CURRENCY,
        "groups": catalog.groups(),
        "summary": catalog.summary(),
        "mode": config.mode(),
        "surface": fresh.surface_counts(),
        "operator": fresh.operator(),
    }


# --- public chat ------------------------------------------------------------
#
# Ask mem20 about the product. Public, no login, no actions: the handler
# answers from the live catalog and the public docs only, and it can never
# see private memory or take any action. Rate limits are per-IP; the
# global cap degrades to docs-only answers rather than refusing customers.


@app.post("/api/chat-public")
def post_chat_public(
    request: Request, payload: dict[str, Any] = Body(default_factory=dict)
) -> JSONResponse:  # noqa: B008
    origin = request.headers.get("origin", "")
    headers = public_chat.cors_headers(origin)
    try:
        result = public_chat.answer(
            str(payload.get("message", "")),
            history=payload.get("history")
            if isinstance(payload.get("history"), list)
            else None,
            client_ip=public_chat.client_ip_from_headers(
                request.headers, request.client.host if request.client else None
            ),
        )
    except public_chat.PublicChatRateLimited as exc:
        return JSONResponse(
            {"ok": False, "error": str(exc), "retry_after_s": exc.retry_after_s},
            status_code=429,
            headers={**headers, "Retry-After": str(int(exc.retry_after_s))},
        )
    except public_chat.PublicChatError as exc:
        return JSONResponse(
            {"ok": False, "error": str(exc)},
            status_code=422,
            headers=headers,
        )
    return JSONResponse(result, headers=headers)


@app.options("/api/chat-public")
def chat_public_preflight(request: Request) -> Response:
    origin = request.headers.get("origin", "")
    headers = public_chat.cors_headers(origin)
    if headers:
        headers["Access-Control-Allow-Methods"] = "POST, OPTIONS"
        headers["Access-Control-Allow-Headers"] = "Content-Type"
        headers["Access-Control-Max-Age"] = "86400"
    return Response(status_code=204, headers=headers)


@app.post("/api/checkout")
def post_checkout(
    request: Request, payload: dict[str, Any] = Body(default_factory=dict)
) -> dict[str, Any]:  # noqa: B008
    """Create a Stripe Checkout Session. Refuses anything not fully configured.

    A logged-in buyer may send ``Authorization: Bearer <session token>``.
    The token is verified against the account store and the purchase is then
    recorded against that account, so the webhook grants it there directly.
    A token that is present but invalid is a 401, not a silent downgrade to
    a guest purchase: the buyer would otherwise pay and then wonder why
    their account shows nothing.
    """
    sku_id = str(payload.get("sku_id", ""))
    base = str(payload.get("base_url", "")).rstrip("/")
    if not base:
        base = os.environ.get("MEM20SHOP_PUBLIC_URL", "http://127.0.0.1:8891")
    account_username = ""
    authorization = request.headers.get("authorization")
    if authorization:
        from mem20accountz import sessions

        token = (
            authorization[len("Bearer "):].strip()
            if authorization.startswith("Bearer ")
            else ""
        )
        username = (
            sessions.verify(
                token,
                store=accounts_api.account_store(),
                store_dir=accounts_api.account_store().store_dir,
            )
            if token
            else None
        )
        if username is None:
            raise HTTPException(status_code=401, detail="invalid or expired session")
        account_username = username
    # Quantity defaults to 1 only when absent or null. A sent 0 (or negative)
    # must reach create_session so its quantity guard refuses it with 409;
    # `or 1` used to coerce 0 to 1 here, silently selling one unit instead.
    raw_quantity = payload.get("quantity", 1)
    quantity = 1 if raw_quantity is None else int(raw_quantity)
    try:
        return checkout.create_session(
            sku_id=sku_id,
            success_url=f"{base}/checkout/success",
            cancel_url=f"{base}/checkout/cancel",
            quantity=quantity,
            customer_email=str(payload.get("email", "") or ""),
            account_username=account_username,
        )
    except checkout.CheckoutError as exc:
        # 409 rather than 500: the request was understood and deliberately
        # refused, which is a different thing from the service being broken.
        raise HTTPException(status_code=409, detail=str(exc)) from exc


# --- webhook --------------------------------------------------------------


@app.post("/api/webhooks/stripe")
async def stripe_webhook(request: Request) -> JSONResponse:
    """Stripe event intake.

    The raw body is required: the signature is computed over the exact bytes
    Stripe sent, so a re-serialised JSON body would not verify.
    """
    payload = await request.body()
    signature = request.headers.get(SIGNATURE_HEADER)
    try:
        report = webhooks.handle(payload, signature, store())
    except WebhookError as exc:
        # 400: we are telling Stripe we will not act on this. Refusing loudly is
        # what surfaces a misconfigured secret instead of silently dropping sales.
        return JSONResponse({"ok": False, "error": str(exc)}, status_code=400)
    return JSONResponse(report)


@app.get("/api/webhooks/status")
def webhook_status() -> dict[str, Any]:
    return webhooks.status(store())


# --- storefront pages -----------------------------------------------------


def _page(title: str, body: str) -> HTMLResponse:
    b = branding()
    return HTMLResponse(
        f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<meta name="viewport" content="width=device-width, initial-scale=1" />
<title>{title}</title>
<link rel="stylesheet" href="/static/style.css" />
</head>
<body>
<header class="bar">
  <span class="brand">{b["brand_html_dim"]}</span>
  <span class="dim mono" id="mode"></span>
</header>
{body}
<script src="/static/app.js"></script>
</body>
</html>"""
    )


# The storefront identity as shipped for the main shop (shop.mem20.com).
# The second shop (store.mem20.com) runs this same code with different
# environment values, so the two storefronts do not share a name or headline.
BRAND_DEFAULT = "mem20.shop"
TITLE_DEFAULT = "mem20 shop"
HERO_TITLE_DEFAULT = 'A working agent fleet, <span class="grad">not a promise of one.</span>'
HERO_LEDE_DEFAULT = (
    "Every product here is a real service with a real price, provisioned by a verified\n"
    "        payment webhook. If something is not buyable yet, this page says so plainly\n"
    "        instead of taking your money for it."
)
META_DEFAULT = "Buy a working mem20 service. Prices and readiness are live, not promised."


def branding() -> dict[str, str]:
    """Storefront identity, from the environment with the main shop as default."""
    brand = (os.environ.get("MEM20SHOP_BRAND") or BRAND_DEFAULT).strip() or BRAND_DEFAULT
    head, dot, suffix = brand.partition(".")
    return {
        "brand": brand,
        "title": (os.environ.get("MEM20SHOP_TITLE") or TITLE_DEFAULT).strip() or TITLE_DEFAULT,
        "brand_html": f'{head}<span class="brand-dim">.{suffix}</span>' if dot else brand,
        "brand_html_dim": f'{head}<span class="dim">.{suffix}</span>' if dot else brand,
        "hero_title": (os.environ.get("MEM20SHOP_HERO_TITLE") or HERO_TITLE_DEFAULT),
        "hero_lede": (os.environ.get("MEM20SHOP_HERO_LEDE") or HERO_LEDE_DEFAULT),
        "meta": (os.environ.get("MEM20SHOP_META") or META_DEFAULT),
        # The sister shop: the main shop points at the store, the store
        # points back at the main shop. Defaults are the main shop's.
        "sister_url": (os.environ.get("MEM20SHOP_SISTER_URL") or "https://store.mem20.com").strip(),
        "sister_label": (
            os.environ.get("MEM20SHOP_SISTER_LABEL") or "For individuals and small teams ↗"
        ).strip(),
    }


def _index_html() -> str:
    path = os.path.join(STATIC_DIR, "index.html")
    with open(path, encoding="utf-8") as handle:
        html = handle.read()
    # Brand the static page for this shop. With the defaults every
    # replacement is a no-op, so the main shop renders byte-identical.
    b = branding()
    html = html.replace(f"<title>{TITLE_DEFAULT}</title>", f"<title>{b['title']}</title>")
    html = html.replace(
        f'mem20<span class="brand-dim">.shop</span>', b["brand_html"]
    )
    html = html.replace(HERO_TITLE_DEFAULT, b["hero_title"])
    html = html.replace(HERO_LEDE_DEFAULT, b["hero_lede"])
    html = html.replace(META_DEFAULT, b["meta"])
    html = html.replace(
        "<!--SISTER_LINK_NAV-->",
        f'<a class="nav-link" href="{b["sister_url"]}">{b["sister_label"]}</a>',
    )
    html = html.replace(
        "<!--SISTER_LINK_FOOT-->",
        f'<a class="muted small" href="{b["sister_url"]}">{b["sister_label"]}</a>',
    )
    return html


@app.get("/", response_class=HTMLResponse)
def index() -> HTMLResponse:
    # A real standalone document, not a server-side skeleton: the page is
    # self-updating in the browser, so the markup only has to establish structure.
    return HTMLResponse(_index_html())


def _public_base(request: Request) -> str:
    """The public URL of this shop instance, for sitemap and robots.

    MEM20SHOP_PUBLIC_URL is the configured answer when it is a real public
    https URL. Otherwise the request's own base URL is used: through the
    Cloudflare tunnel that is the public hostname, so crawlers get the
    address they actually reached. A loopback value (the main shop's unit
    used to carry http://127.0.0.1:8891) must never leak into a sitemap.
    """
    env = (os.environ.get("MEM20SHOP_PUBLIC_URL") or "").strip().rstrip("/")
    if env.startswith("https://"):
        return env
    return str(request.base_url).rstrip("/")


@app.get("/sitemap.xml", response_class=Response)
def sitemap(request: Request) -> Response:
    """The indexable pages: the catalog root and the login front door.
    Product cards are rendered by JavaScript from /api/catalog, not
    separate URLs, so they are not listed."""
    base = _public_base(request)
    urls = "".join(
        f"  <url><loc>{base}{path}</loc></url>\n" for path in ("/", "/login")
    )
    body = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
        f"{urls}"
        "</urlset>\n"
    )
    return Response(content=body, media_type="application/xml")


@app.get("/robots.txt", response_class=PlainTextResponse)
def robots(request: Request) -> PlainTextResponse:
    base = _public_base(request)
    return PlainTextResponse(
        f"User-agent: *\nAllow: /\n\nSitemap: {base}/sitemap.xml\n"
    )


@app.get("/checkout/success", response_class=HTMLResponse)
def checkout_success() -> HTMLResponse:
    return _page(
        "Thank you",
        """<main class="wrap narrow">
<h1>Thank you</h1>
<p>Your payment is with Stripe. Provisioning runs from a verified webhook, not from this
page, so you will get your account even if you close the tab now. Your purchase's
entitlement is granted to your account automatically; if you paid as a guest, claim it
from your account with the email you paid with. Anything beyond the entitlement itself
— service build-out and similar fulfilment — is still arranged by the team.</p>
</main>""",
    )


@app.get("/checkout/cancel", response_class=HTMLResponse)
def checkout_cancel() -> HTMLResponse:
    return _page(
        "Cancelled",
        """<main class="wrap narrow">
<h1>Cancelled</h1>
<p>Nothing was charged. The catalog is still here when you are ready.</p>
<p><a href="/">Back to the catalog</a></p>
</main>""",
    )


@app.get("/login", response_class=HTMLResponse)
def login_page() -> HTMLResponse:
    """The login front door: sign in, then see and use what you bought.

    A real standalone document like the catalog page, self-updating in the
    browser: it posts to /api/accounts/login, keeps the session token for
    the tab, and renders the account's entitlements from the live API.
    """
    path = os.path.join(STATIC_DIR, "login.html")
    with open(path, encoding="utf-8") as handle:
        html = handle.read()
    b = branding()
    html = html.replace(
        "<title>Log in · mem20 shop</title>", f"<title>Log in · {b['title']}</title>"
    )
    html = html.replace(
        'mem20<span class="brand-dim">.shop</span>', b["brand_html"]
    )
    return HTMLResponse(html)


if os.path.isdir(STATIC_DIR):  # pragma: no cover - trivial wiring
    from fastapi.staticfiles import StaticFiles

    app.mount("/static", StaticFiles(directory=STATIC_DIR), name="static")
