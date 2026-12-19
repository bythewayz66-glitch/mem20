#!/usr/bin/env python3
"""Generate docs/site-data.json and docs/sitemap.xml for mem20.com.

Single source of truth for every number the homepage and dashboard show.
Inputs (all in-repo, all dated or generated upstream):

  docs/surface.json                      tool/domain surface (tools/list)
  docs/site-families.json                editorial domain families
  docs/site-products.json                running-product status/port/url
  docs/benchmarks/site-tables.json       published benchmark tables
  docs/audit/estate-health-*.json        latest dated agent/health record
  mem20shopz/mem20shopz/catalog.json     shop SKUs and prices
  mem20shopz/mem20shopz/catalog-store.json  store SKUs and prices
  git tree                               package-directory counts

Usage:
  python3 scripts/build_site_data.py           # write site-data + sitemap
  python3 scripts/build_site_data.py --check   # fail if committed files drift

The pages render from site-data.json at load (docs/assets/site-data.js);
the static HTML carries the same values as a no-JS fallback, and
tests/test_site_data.py fails if the fallback and site-data disagree.
"""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"

# Real public HTML pages on mem20.com. Operator consoles (docs/app/*),
# raw markdown, experiment variants (docs/gh-exp-001/*) and the analytics
# dashboard are deliberately excluded. lastmod comes from git history.
SITEMAP_PAGES = [
    ("https://mem20.com/", "docs/index.html", "weekly", "1.0"),
    ("https://mem20.com/dashboard.html", "docs/dashboard.html", "weekly", "0.7"),
    ("https://mem20.com/surface/", "docs/surface/index.html", "weekly", "0.7"),
    ("https://mem20.com/series/", "docs/series/index.html", "weekly", "0.6"),
    ("https://mem20.com/series/comic/", "docs/series/comic/index.html", "weekly", "0.6"),
    ("https://mem20.com/series/chronicles/", "docs/series/chronicles/index.html", "weekly", "0.6"),
    ("https://mem20.com/series/cartoon/", "docs/series/cartoon/index.html", "weekly", "0.6"),
    ("https://mem20.com/series/watershack/", "docs/series/watershack/index.html", "weekly", "0.6"),
    ("https://mem20.com/launch/deck/mem20-4.0-launch-deck.html",
     "docs/launch/deck/mem20-4.0-launch-deck.html", "monthly", "0.4"),
]


def load(rel: str):
    return json.loads((ROOT / rel).read_text())


def money(cents: int) -> str:
    dollars = cents / 100
    if dollars == int(dollars):
        return f"${int(dollars):,}"
    return f"${dollars:,.2f}"


def catalog(rel: str) -> dict:
    skus = load(rel)["skus"]
    prices = [s["amount_cents"] for s in skus]
    by_id = {s["id"]: s for s in skus}
    return {
        "count": len(skus),
        "min_price": money(min(prices)),
        "max_price": money(max(prices)),
        "range": f"{money(min(prices))}–{money(max(prices))}",
        "by_id": {i: {"name": s["name"], "price": money(s["amount_cents"]),
                      "group": s.get("group", "")} for i, s in by_id.items()},
        "bundles": sum(1 for s in skus if s.get("group") == "packages"),
    }


def git_tree_paths() -> list[str]:
    out = subprocess.run(
        ["git", "ls-tree", "-r", "--name-only", "HEAD"],
        cwd=ROOT, capture_output=True, text=True, check=True)
    return out.stdout.splitlines()


def package_counts() -> dict:
    paths = git_tree_paths()
    top_dirs = {p.split("/")[0] for p in paths if "/" in p}
    packaged = {p.split("/")[0] for p in paths
                if p.count("/") == 1 and p.split("/")[1] in ("pyproject.toml", "setup.py")}
    return {
        "top_level_dirs": len(top_dirs),
        "packaged_dirs": len(packaged),
        "definition": "top-level directories carrying pyproject.toml or setup.py",
    }


def latest_health() -> dict:
    records = sorted((DOCS / "audit").glob("estate-health-*.json"))
    if not records:
        raise SystemExit("no dated estate-health record in docs/audit/")
    rec = json.loads(records[-1].read_text())
    rec.pop("_comment", None)
    rec["record"] = f"docs/audit/{records[-1].name}"
    return rec


def build() -> dict:
    surface = load("docs/surface.json")
    families = load("docs/site-families.json")["families"]
    grouped = [d for f in families for d in f["domains"]]
    if sorted(grouped) != sorted(surface["domain_names"]):
        missing = sorted(set(surface["domain_names"]) - set(grouped))
        extra = sorted(set(grouped) - set(surface["domain_names"]))
        raise SystemExit(f"site-families drift: missing={missing} extra={extra}")
    shop = catalog("mem20shopz/mem20shopz/catalog.json")
    store = catalog("mem20shopz/mem20shopz/catalog-store.json")
    return {
        "_generated_by": "scripts/build_site_data.py — do not hand-edit; "
                         "edit the source files it reads and regenerate",
        "version": (ROOT / "VERSION").read_text().strip(),
        "surface": {
            "tools": surface["tools"],
            "domains": surface["domains"],
            "unwired": len(surface.get("unwired_tools") or []),
            "domain_counts": surface["domain_counts"],
            "largest_domains": [
                {"domain": d, "tools": n}
                for d, n in sorted(surface["domain_counts"].items(),
                                   key=lambda kv: (-kv[1], kv[0]))[:15]
            ],
        },
        "families": families,
        "family_count": len(families),
        "packages": package_counts(),
        "products": load("docs/site-products.json")["products"],
        "shop": shop,
        "store": store,
        "benchmarks": load("docs/benchmarks/site-tables.json")["tables"],
        "health": latest_health(),
    }


def sitemap() -> str:
    lines = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        "<!-- Generated by scripts/build_site_data.py. Only real public HTML",
        "     pages on mem20.com are listed; operator consoles under",
        "     docs/app/, raw markdown and experiment variants are excluded.",
        "     shop/store/docs/creative subdomains serve their own sitemaps. -->",
        '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">',
    ]
    for url, rel, freq, prio in SITEMAP_PAGES:
        out = subprocess.run(
            ["git", "log", "-1", "--format=%cs", "--", rel],
            cwd=ROOT, capture_output=True, text=True, check=True)
        lastmod = out.stdout.strip()
        lines += ["  <url>", f"    <loc>{url}</loc>"]
        if lastmod:
            lines.append(f"    <lastmod>{lastmod}</lastmod>")
        lines += [f"    <changefreq>{freq}</changefreq>",
                  f"    <priority>{prio}</priority>", "  </url>"]
    lines.append("</urlset>")
    return "\n".join(lines) + "\n"


def main() -> int:
    check = "--check" in sys.argv
    data = json.dumps(build(), indent=2, ensure_ascii=False) + "\n"
    smap = sitemap()
    targets = [(DOCS / "site-data.json", data), (DOCS / "sitemap.xml", smap)]
    drift = []
    for path, content in targets:
        if check:
            # sitemap lastmod derives from git history, so it legitimately
            # shifts when the pages themselves are committed; compare the
            # URL set and structure, not the dates.
            def norm(text: str) -> str:
                return "\n".join(l for l in text.splitlines()
                                 if "<lastmod>" not in l)
            if not path.exists() or norm(path.read_text()) != norm(content):
                drift.append(str(path.relative_to(ROOT)))
        else:
            path.write_text(content)
            print(f"wrote {path.relative_to(ROOT)} ({len(content)} bytes)")
    if drift:
        print("site data drift, regenerate with scripts/build_site_data.py:",
              ", ".join(drift))
        return 1
    if check:
        print("site-data.json and sitemap.xml match their sources")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
