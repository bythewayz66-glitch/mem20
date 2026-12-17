#!/usr/bin/env python3
"""Generate the docs.mem20.com static site.

Reads the two shop catalogs (the human source of truth for what is
sold) plus content.py (the per-product documentation, verified against
the mem20 v4.0.0 codebase on 30 Nov 2026) and writes a static site:
an index and one page per SKU, styled with the mem20 design system
(copied from docs/assets/mem20-ds.css, so the docs look like mem20.com).

Nothing here invents a capability. Where a catalog claim could not be
verified in code, the docs page states what is real instead — see
DESC_OVERRIDES and FEATURE_FIXES. The shop catalogs themselves are
not edited by this script; fixing the shop copy is a separate decision
for Jesse, and the gaps are listed in the report, not hidden.

Usage: python3 generate.py [--out DIR]
Default output: site/ next to this script.
"""

import argparse
import html
import json
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))  # docs/product -> repo root
sys.path.insert(0, HERE)

from content import CONTENT  # noqa: E402

SHOP_CATALOG = os.path.join(REPO, "mem20shopz", "mem20shopz", "catalog.json")
STORE_CATALOG = os.path.join(REPO, "mem20shopz", "store-products.json")
DESIGN_CSS = os.path.join(REPO, "docs", "assets", "mem20-ds.css")

DOCS_BASE = "https://docs.mem20.com"
SHOP_URL = "https://shop.mem20.com"
STORE_URL = "https://store.mem20.com"
VERIFIED_NOTE = "Verified against the mem20 v4.0.0 codebase, 30 Nov 2026."

# Descriptions in the catalogs that could not be verified in code.
# The docs page shows the corrected wording, not the claim.
DESC_OVERRIDES = {
    "photo-memory": (
        "Your photos' text, extracted and searchable — the words visible in "
        "them, stored as memory. The originals stay untouched; memory only "
        "adds the words."
    ),
    "standup-memory": (
        "Meeting notes become searchable memory your team can ask about weeks "
        "later — what was said, when, and by whom, with the note attached. "
        "Works from plain notes, no new tool to learn."
    ),
    "code-memory": (
        "Your codebase as memory: ingest your repo and ask it questions — "
        "where is this handled, what calls this, why was it written this way. "
        "Every answer names its file, so you can go and look."
    ),
    "memory-tiering": (
        "Your memory, tiered the way it should be — hot facts fast, cold facts "
        "kept, and nothing silently dropped when a store gets big. Built on the "
        "ledger rotation that keeps recall working as the store grows."
    ),
}

# Feature lines in the catalogs that could not be verified in code.
# "drop" removes the line; "replace" swaps it for honest wording.
FEATURE_FIXES = {
    "photo-memory": {
        "drop": ["search by what is in the photo", "captions you can correct"],
        "replace": {},
    },
    "code-memory": {
        "drop": [],
        "replace": {
            "keeps file and line with every answer": "names the file with every answer",
        },
    },
    "standup-memory": {
        "drop": [],
        "replace": {
            "decisions and owners, recorded": "notes stored with who said what, and when",
        },
    },
    "memory-tiering": {
        "drop": [],
        "replace": {
            "ledger rotation that keeps recall working past 2,000 facts":
                "ledger rotation that keeps recall working as the store grows",
        },
    },
    "control-plane-setup": {
        "drop": ["alerts when a service stops being honest"],
        "replace": {},
    },
    "ops-audit": {
        "drop": [],
        "replace": {
            "cost and usage per service": "usage per service, as assessed",
        },
    },
    "asset-pipeline": {
        "drop": [],
        "replace": {
            "every step recorded on the ledger":
                "build outcomes recorded on the ledger (Kiln)",
        },
    },
}


def money(cents):
    if cents is None:
        return None
    dollars = cents / 100
    if dollars == int(dollars):
        return "$%d" % dollars
    return "$%.2f" % dollars


def esc(s):
    return html.escape(s or "")


def fixed_features(sku_id, features):
    fix = FEATURE_FIXES.get(sku_id, {})
    out = []
    for f in features or []:
        if f in fix.get("drop", []):
            continue
        out.append(fix.get("replace", {}).get(f, f))
    return out


def load_skus():
    """All 46 SKUs, each with shop, group, price and catalog copy."""
    skus = []
    with open(SHOP_CATALOG) as fh:
        shop = json.load(fh)
    for s in shop["skus"]:
        skus.append({
            "id": s["id"], "name": s["name"], "group": s["group"],
            "description": s["description"], "features": s["features"],
            "kind": s.get("kind", "one_time"), "cents": s.get("amount_cents"),
            "shop": "shop", "shop_url": SHOP_URL,
            "shop_label": "shop.mem20.com",
        })
    with open(STORE_CATALOG) as fh:
        store = json.load(fh)
    group_titles = {g["id"]: g["title"] for g in store["groups"]}
    for s in store["skus"]:
        skus.append({
            "id": s["id"], "name": s["name"], "group": s["group"],
            "group_title": group_titles.get(s["group"], s["group"]),
            "description": s["description"], "features": s["features"],
            "kind": s.get("kind", "one_time"), "cents": s.get("amount_cents"),
            "shop": "store", "shop_url": STORE_URL,
            "shop_label": "store.mem20.com",
        })
    return skus


GROUP_TITLES_SHOP = {
    "foundations": "Foundations",
    "operations": "Operations",
    "intelligence": "Intelligence",
    "creative": "Creative",
    "support": "Support",
    "tiers": "Annual tiers",
}

FONTS = (
    "https://fonts.googleapis.com/css2?family=Bricolage+Grotesque:opsz,wght@12..96,600..800"
    "&family=Inter:wght@400..700&family=JetBrains+Mono:wght@400;500;600&display=swap"
)


def page_head(title, description, css_path, canonical):
    return """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>%s</title>
<meta name="description" content="%s">
<link rel="canonical" href="%s">
<link rel="preconnect" href="https://fonts.googleapis.com">
<link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>
<link href="%s" rel="stylesheet">
<link rel="stylesheet" href="%s">
</head>
<body>
<a class="skip" href="#main">Skip to content</a>
<nav>
  <div class="wrap nav-in">
    <a class="logo" href="/"><span class="logo-mark">m</span> mem20 <span class="docs-mark">docs</span></a>
    <div class="nav-links">
      <a href="/">All products</a>
      <a href="https://mem20.com">mem20.com</a>
      <a href="https://shop.mem20.com">Shop &#8599;</a>
      <a href="https://store.mem20.com">Store &#8599;</a>
    </div>
  </div>
</nav>
<main id="main">
""" % (
        esc(title),
        esc(description),
        esc(canonical),
        FONTS,
        esc(css_path),
    )


PAGE_FOOT = """</main>
<footer>
  <div class="wrap foot-in">
    <a class="logo" href="/"><span class="logo-mark">m</span> mem20 docs</a>
    <div class="foot-links">
      <a href="/">All products</a>
      <a href="https://mem20.com">mem20.com</a>
      <a href="https://shop.mem20.com">shop.mem20.com</a>
      <a href="https://store.mem20.com">store.mem20.com</a>
      <a href="https://github.com/bythewayz66-glitch/mem20" target="_blank" rel="noopener">GitHub</a>
    </div>
  </div>
</footer>
<!-- Ask mem20: the public chat widget. The docs site is static, so the
     widget loads from the shop and talks to the shop's public chat
     endpoint; it answers from the catalog and the public docs only. -->
<script src="https://shop.mem20.com/static/chat-widget.js" data-api-base="https://shop.mem20.com"></script>
</body>
</html>
"""


def section_list(items, ordered=False):
    tag = "ol" if ordered else "ul"
    lis = "".join("<li>%s</li>" % i for i in items)
    return "<%s>%s</%s>" % (tag, lis, tag)


def render_product(sku):
    c = CONTENT.get(sku["id"], {})
    desc = DESC_OVERRIDES.get(sku["id"], sku["description"])
    features = fixed_features(sku["id"], sku["features"])
    price = money(sku["cents"])
    kind = "Subscription" if sku["kind"] == "subscription" else "One-time"
    if sku["kind"] == "subscription":
        price_label = "%s/month" % price if price else ""
    else:
        price_label = price or ""
    shop_name = "Store" if sku["shop"] == "store" else "Shop"
    group = sku.get("group_title") or GROUP_TITLES_SHOP.get(sku["group"], sku["group"])
    service = sku["shop"] == "shop"
    use_title = "What happens after you buy" if service else "How to use it"

    paras = "".join("<p>%s</p>" % p for p in c.get("how", []))
    steps = section_list(c.get("use", []), ordered=True) if c.get("use") else ""
    limits = section_list(c.get("limits", [])) if c.get("limits") else ""
    tools = c.get("tools") or []
    tool_chips = (
        '<div class="chips">%s</div>'
        % "".join('<span class="chip">%s</span>' % esc(t) for t in tools)
        if tools
        else ""
    )
    members = c.get("members") or []
    member_links = ""
    if members:
        member_links = (
            '<section><div class="wrap"><p class="fig">Included</p>'
            "<h2 class=\"sec\">What is inside</h2><div class=\"docs-list\">"
            + "".join(
                '<a class="fx-card" href="/%s/"><div class="k">%s</div><h3>%s <span class="ar">&rarr;</span></h3></a>'
                % (m, esc(shop_name), esc(by_id[m]["name"]))
                for m in members
                if m in by_id
            )
            + "</div></div></section>"
        )
    tools_section = ""
    if tools:
        tools_section = (
            '<section><div class="wrap"><p class="fig">Built on</p>'
            "<h2 class=\"sec\">The tools underneath</h2>"
            "<p class=\"sec-lede\">Real MCP tools on the mem20 v4.0.0 surface. "
            "Every one of these is a tool the live server registers — "
            "see the <a href=\"https://github.com/bythewayz66-glitch/mem20/blob/main/docs/05-complete-tools-reference.md\">"
            "complete tools reference</a>.</p>%s</div></section>" % tool_chips
        )

    return (
        page_head(
            "%s — mem20 docs" % sku["name"],
            desc,
            "../assets/mem20-ds.css",
            DOCS_BASE + "/" + sku["id"] + "/",
        )
        + """<header class="hero"><div class="wrap hero-grid"><div class="hero-copy">
<p class="eyebrow badge">%s &middot; %s</p>
<h1>%s</h1>
<p class="lede">%s</p>
<div class="cta">
<a class="btn btn-primary" href="%s">Buy — %s</a>
</div>
<p class="price-line">%s &middot; %s</p>
</div></div></header>
<section><div class="wrap">
<p class="fig">What you get</p>
<h2 class="sec">What is included</h2>
%s
</div></section>
<section><div class="wrap">
<p class="fig">How it works</p>
<h2 class="sec">How it works</h2>
%s
</div></section>
<section><div class="wrap">
<p class="fig">Using it</p>
<h2 class="sec">%s</h2>
%s
</div></section>
<section><div class="wrap">
<p class="fig">Limits</p>
<h2 class="sec">Limits, stated plainly</h2>
<p class="sec-lede">Every product has edges. These are this one's, as they stand in the code today.</p>
%s
</div></section>
%s
%s
<section><div class="wrap">
<p class="note"><strong>On the claims.</strong> %s Every page on this site was checked against the mem20 v4.0.0 codebase on 30 Nov 2026. Where a claim in the shop could not be verified in code, this page says what is real instead — it does not repeat the claim.</p>
</div></section>
"""
        % (
            esc(shop_name),
            esc(group),
            esc(sku["name"]),
            esc(desc),
            esc(sku["shop_url"]),
            esc(price_label),
            esc(kind),
            esc(price_label or "See the shop for the price"),
            section_list(features),
            paras,
            esc(use_title),
            steps,
            limits,
            tools_section,
            member_links,
            esc(VERIFIED_NOTE),
        )
        + PAGE_FOOT
    )


def render_index(skus):
    def card(s):
        desc = DESC_OVERRIDES.get(s["id"], s["description"])
        price = money(s["cents"])
        kind = "/mo" if s["kind"] == "subscription" else ""
        return (
            '<a class="fx-card" href="/%s/">'
            '<div class="k">%s &middot; %s%s</div>'
            "<h3>%s <span class=\"ar\">&rarr;</span></h3><p>%s</p></a>"
            % (
                s["id"],
                esc("Store" if s["shop"] == "store" else "Shop"),
                esc(price or ""),
                kind,
                esc(s["name"]),
                esc(desc),
            )
        )

    store = [s for s in skus if s["shop"] == "store"]
    shop = [s for s in skus if s["shop"] == "shop"]

    def group_sections(items, group_titles):
        out = []
        seen = []
        for s in items:
            if s["group"] not in seen:
                seen.append(s["group"])
        for g in seen:
            title = group_titles.get(g, g)
            cards = "".join(card(s) for s in items if s["group"] == g)
            out.append(
                '<h3 class="group-title">%s</h3><div class="docs-list">%s</div>'
                % (esc(title), cards)
            )
        return "".join(out)

    store_titles = {g: t for g, t in ((s["group"], s.get("group_title", s["group"])) for s in store)}
    body = (
        page_head(
            "mem20 docs — every product, documented",
            "Documentation for every product sold on shop.mem20.com and store.mem20.com. "
            "What it is, what you get, how it works, and its limits — checked against the mem20 codebase.",
            "assets/mem20-ds.css",
            DOCS_BASE + "/",
        )
        + """<header class="hero"><div class="wrap hero-grid"><div class="hero-copy">
<p class="eyebrow badge">docs.mem20.com</p>
<h1>Every product, <span class="hl">documented.</span></h1>
<p class="lede">If we sell a service or a feature, it has documentation: what it is, what you get, how it works, how to use it, and its limits — checked against the mem20 codebase, not written from the sales copy.</p>
</div></div></header>
<section><div class="wrap">
<p class="fig">Store &middot; 27 products</p>
<h2 class="sec">For individuals and small teams</h2>
<p class="sec-lede">$14.99&ndash;$199, plus a hosted mem20 at $29/mo. Sold on <a href="https://store.mem20.com">store.mem20.com</a>.</p>
%s
</div></section>
<section><div class="wrap">
<p class="fig">Shop &middot; 19 products</p>
<h2 class="sec">For companies and corps</h2>
<p class="sec-lede">$1,500&ndash;$80,000. Sold on <a href="https://shop.mem20.com">shop.mem20.com</a>.</p>
%s
</div></section>
<section><div class="wrap">
<p class="note"><strong>How we verify.</strong> %s The limits on each page are stated plainly because that is the standard the product itself is built to: a memory that records why it believes what it believes, and a shop that only sells what exists.</p>
</div></section>
"""
        % (
            group_sections(store, store_titles),
            group_sections(shop, GROUP_TITLES_SHOP),
            esc(VERIFIED_NOTE),
        )
        + PAGE_FOOT
    )
    return body


by_id = {}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(HERE, "site"))
    args = ap.parse_args()

    skus = load_skus()
    global by_id
    by_id = {s["id"]: s for s in skus}
    missing = [s["id"] for s in skus if s["id"] not in CONTENT]
    if missing:
        print("CONTENT missing for: %s" % ", ".join(missing))
        return 1
    if len(skus) != 46:
        print("expected 46 SKUs, got %d" % len(skus))
        return 1

    out = args.out
    if os.path.isdir(out):
        shutil.rmtree(out)
    os.makedirs(os.path.join(out, "assets"))

    shutil.copy(DESIGN_CSS, os.path.join(out, "assets", "mem20-ds.css"))

    with open(os.path.join(out, "index.html"), "w") as fh:
        fh.write(render_index(skus))

    for s in skus:
        d = os.path.join(out, s["id"])
        os.makedirs(d)
        with open(os.path.join(d, "index.html"), "w") as fh:
            fh.write(render_product(s))

    urls = [DOCS_BASE + "/"] + [DOCS_BASE + "/" + s["id"] + "/" for s in skus]
    sitemap = (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
        + "".join("  <url><loc>%s</loc></url>\n" % u for u in urls)
        + "</urlset>\n"
    )
    with open(os.path.join(out, "sitemap.xml"), "w") as fh:
        fh.write(sitemap)

    with open(os.path.join(out, "robots.txt"), "w") as fh:
        fh.write("User-agent: *\nAllow: /\n\nSitemap: %s/sitemap.xml\n" % DOCS_BASE)

    print("wrote %d product pages + index + sitemap to %s" % (len(skus), out))
    return 0


if __name__ == "__main__":
    sys.exit(main())
