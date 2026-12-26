#!/usr/bin/env python3
"""Render creative.mem20.com from catalog.json — the single source of truth.

Usage:
    python3 build.py           # render index, property/team pages, sitemap.xml
    python3 build.py --check   # fail if rendered output drifts from disk,
                               # or any local catalog link has no file

Publish flow: edit catalog.json, drop asset files in this folder, run this
script, commit and push. The Cloudflare Worker serves whatever is on main;
no worker redeploy and no hand-maintained counts — every count on the site
is computed here from the catalog.
"""
import html
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CATALOG = os.path.join(HERE, "catalog.json")
BASE = "https://creative.mem20.com"

HOME_CSS = """:root{--bg:#0d181d;--panel:#12242c;--panel2:#0f1f27;--teal:#2dd4bf;--teal-d:#148c80;--white:#f5fafa;--muted:#a0b9be;--amber:#fbbf24;--orange:#fb923c;--purple:#a78bfa;--sky:#38bdf8;--green:#4ade80;--red:#f87171;--line:#1e3a44}
*{box-sizing:border-box}html{scroll-behavior:smooth}
body{margin:0;background:var(--bg);color:var(--white);font-family:-apple-system,"Segoe UI",Roboto,"Helvetica Neue",Arial,sans-serif;line-height:1.55;
background-image:radial-gradient(900px 520px at 72% 0%,rgba(45,212,191,.14),transparent 60%),radial-gradient(700px 500px at 8% 30%,rgba(56,189,248,.08),transparent 60%)}
a{color:var(--teal);text-decoration:none}a:hover{text-decoration:underline}
.wrap{max-width:1120px;margin:0 auto;padding:0 22px}
header{position:sticky;top:0;backdrop-filter:blur(10px);background:rgba(13,24,29,.86);border-bottom:1px solid var(--line);z-index:10}
nav{display:flex;align-items:center;gap:22px;padding:14px 0;flex-wrap:wrap}
.logo{font-weight:800;font-size:20px;letter-spacing:.2px;color:var(--white)}
.logo b{color:var(--teal)}
nav .links{margin-left:auto;display:flex;gap:18px;flex-wrap:wrap;font-size:15px}
nav .links a{color:var(--muted)}nav .links a:hover{color:var(--teal);text-decoration:none}
.hero{padding:84px 0 56px;text-align:center}
.eyebrow{color:var(--teal);font-weight:700;letter-spacing:3px;text-transform:uppercase;font-size:13px}
h1{font-size:clamp(40px,7vw,76px);line-height:1.05;margin:16px 0 10px}
h1 .accent{color:var(--teal)}
.tagline{font-size:clamp(22px,3.4vw,34px);font-weight:700;margin:6px 0 18px}
.lede{color:var(--muted);font-size:18px;max-width:760px;margin:0 auto}
.rule{width:180px;height:6px;border-radius:3px;background:var(--teal);margin:28px auto}
.method{display:flex;gap:14px;justify-content:center;flex-wrap:wrap;margin-top:26px}
.method div{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:14px 20px;max-width:330px;color:var(--muted);font-size:15px}
.method b{color:var(--white)}
section{padding:52px 0 8px}
h2{font-size:clamp(28px,4vw,40px);margin:0 0 8px}
.sec-lede{color:var(--muted);max-width:780px;margin:0 0 26px}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(300px,100%),1fr));gap:18px;align-items:stretch}
img{max-width:100%;height:auto}
.card{min-width:0}.card img{width:100%;display:block;border-radius:10px;object-fit:contain;background:#0a1418}
.grid>.card,.fig-grid>.card,.pose-grid>.card{display:flex;flex-direction:column}
.grid>.card img.cover,.pose-grid>.card img{aspect-ratio:1/1;object-fit:contain}
.grid>.card .btn,.pose-grid>.card .btn{margin-top:auto;align-self:flex-start}
.tile img{aspect-ratio:4/3;object-fit:contain;margin-bottom:12px}
.tile .tile-count{color:var(--teal);font-weight:800;font-size:14px;letter-spacing:1px;text-transform:uppercase}
.card{background:linear-gradient(180deg,var(--panel),var(--panel2));border:1px solid var(--line);border-radius:16px;padding:22px}
.card h3{margin:8px 0 6px;font-size:21px}
.card p{color:var(--muted);margin:0;font-size:15px}
.k{font-size:12px;font-weight:700;letter-spacing:2px;text-transform:uppercase}
.badge{display:inline-block;border:1px solid var(--teal-d);color:var(--teal);border-radius:999px;padding:2px 12px;font-size:12px;font-weight:700;letter-spacing:1px;text-transform:uppercase}
.badge.planned{border-color:#7a5b14;color:var(--amber)}
.badge.inprod{border-color:var(--teal-d);color:var(--teal)}
.watch{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(320px,100%),1fr));gap:16px}
.watch .card{padding:28px}
.watch h3{font-size:24px}
.btn{display:inline-block;margin-top:16px;background:var(--teal);color:#06231f;font-weight:800;border-radius:999px;padding:11px 22px}
.btn:hover{text-decoration:none;filter:brightness(1.08)}
.btn.ghost{background:transparent;color:var(--teal);border:2px solid var(--teal-d)}
.note{color:var(--muted);font-size:14px;margin-top:12px}
footer{border-top:1px solid var(--line);margin-top:72px;padding:34px 0 46px;color:var(--muted);font-size:15px}
footer .wrap{display:flex;gap:18px;flex-wrap:wrap;align-items:center}
footer .sp{margin-left:auto}"""
EXTRA_CSS = """
.muted{color:var(--muted)}
.search{width:100%;max-width:560px;padding:13px 18px;border-radius:999px;border:1px solid var(--line);background:var(--panel);color:var(--white);font-size:16px;margin:0 0 22px}
.search::placeholder{color:var(--muted)}
nav .links a.active{color:var(--teal);font-weight:800}
nav .links a.store-link{background:var(--amber);color:#231a00;font-weight:900;border-radius:999px;padding:7px 18px;box-shadow:0 0 18px rgba(251,191,36,.45)}
nav .links a.store-link:hover{background:#fcd34d;color:#231a00;text-decoration:none}
.hero-store{display:inline-block;margin-top:26px;background:var(--amber);color:#231a00;font-weight:900;font-size:22px;border-radius:999px;padding:17px 44px;box-shadow:0 0 28px rgba(251,191,36,.5)}
.hero-store:hover{background:#fcd34d;text-decoration:none;filter:brightness(1.05)}
.hero-store-sub{color:var(--muted);margin-top:10px;font-size:15px}
.explore{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(220px,100%),1fr));gap:16px;margin-top:26px}
.explore a.card{display:block;color:var(--white)}
.explore a.card:hover{text-decoration:none;border-color:var(--teal-d)}
.explore b{color:var(--teal);font-size:26px;display:block}

.card img.cover{width:100%;border-radius:10px;margin-bottom:12px;display:block}
.watch .card .badge{margin-bottom:4px}
.pending{color:var(--amber);font-weight:700;margin-top:16px}
.ks-banner{margin:30px auto 0;max-width:820px;background:linear-gradient(135deg,#052e22,#0d2b1f);border:2px solid #05ce78;border-radius:18px;padding:24px 26px;text-align:center}
.ks-badge{display:inline-block;background:#05ce78;color:#04241a;border-radius:999px;padding:4px 16px;font-size:13px;font-weight:900;letter-spacing:1.5px;text-transform:uppercase}
.ks-banner h2{font-size:clamp(24px,4vw,34px);margin:12px 0 8px}
.ks-banner p{color:#c9e8da;margin:0 auto;max-width:640px}
.ks-btn{display:inline-block;margin-top:16px;background:#05ce78;color:#04241a;font-weight:900;border-radius:999px;padding:13px 28px;font-size:17px}
.ks-btn:hover{text-decoration:none;filter:brightness(1.1)}
.counts{display:flex;gap:14px;justify-content:center;flex-wrap:wrap;margin-top:22px}
.counts div{background:var(--panel);border:1px solid var(--line);border-radius:14px;padding:12px 20px;color:var(--muted);font-size:15px}
.counts b{color:var(--teal);font-size:22px}
.badge.featured{border-color:var(--amber);color:var(--amber);margin-right:8px}
.featured-banner{display:grid;grid-template-columns:minmax(180px,300px) 1fr;gap:24px;align-items:center;background:linear-gradient(180deg,var(--panel),var(--panel2));border:2px solid var(--amber);border-radius:16px;padding:24px;margin:0 0 26px}
.featured-banner img.cover{width:100%;border-radius:10px;display:block}
.featured-banner h3{margin:8px 0 6px;font-size:30px}
.featured-banner p{color:var(--muted)}
@media(max-width:640px){.featured-banner{grid-template-columns:1fr}}
details.downloads{margin-top:16px;border:1px solid var(--line);border-radius:12px;background:rgba(13,24,29,.45);overflow:hidden}
details.downloads>summary,details.dl-group>summary,details.watch-group>summary{cursor:pointer;list-style:none;min-height:44px;display:flex;align-items:center;gap:8px;padding:10px 14px;font-weight:800;color:var(--teal)}
details.downloads>summary::-webkit-details-marker,details.dl-group>summary::-webkit-details-marker,details.watch-group>summary::-webkit-details-marker{display:none}
details.downloads>summary::after,details.dl-group>summary::after,details.watch-group>summary::after{content:"▾";margin-left:auto;transition:transform .15s}
details.downloads[open]>summary::after,details.dl-group[open]>summary::after,details.watch-group[open]>summary::after{transform:rotate(180deg)}
details.dl-group{border-top:1px solid var(--line)}
details.dl-group>summary{color:var(--white);font-size:15px;padding-left:22px}
.dl-list{list-style:none;margin:0;padding:4px 14px 14px 22px;display:grid;gap:8px}
.dl-list a{display:flex;align-items:center;gap:10px;min-height:44px;padding:8px 12px;border:1px solid var(--line);border-radius:10px;background:var(--panel)}
.dl-list a:hover{text-decoration:none;border-color:var(--teal-d)}
.fmt{flex:none;font-size:11px;font-weight:800;letter-spacing:1px;border:1px solid var(--teal-d);border-radius:999px;padding:2px 8px;color:var(--teal)}
.price{color:var(--amber);font-size:26px;font-weight:900;margin:10px 0 4px}
.avail{color:var(--green);font-weight:700;font-size:14px}
.tcg-card{border:2px solid var(--teal-d)}
.tcg-card .stats{color:var(--amber);font-weight:800}
.crumbs{color:var(--muted);font-size:14px;margin:28px 0 0}
.crumbs a{color:var(--muted)}
.crumbs b{color:var(--teal)}
.cat-links{display:flex;gap:10px;flex-wrap:wrap;margin-top:28px}
.cat-links a{border:1px solid var(--line);border-radius:999px;padding:8px 16px;color:var(--muted);font-size:14px}
.cat-links a:hover{border-color:var(--teal-d);color:var(--teal);text-decoration:none}
.explore p{color:var(--muted);margin:6px 0 0;font-size:15px}
.fig-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(220px,100%),1fr));gap:16px}
.fig-grid .card{padding:14px}.fig-grid img{width:100%;aspect-ratio:4/5;object-fit:contain;border-radius:10px;display:block}
.pose-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(200px,100%),1fr));gap:16px;margin:22px 0}.pose-grid img{width:100%;aspect-ratio:4/5;object-fit:contain;border-radius:12px;display:block}.fig-hero{display:grid;grid-template-columns:minmax(260px,460px) 1fr;gap:28px;align-items:start}
.fig-hero img{width:100%;border-radius:16px;display:block}
.variant{display:flex;justify-content:space-between;gap:16px;border:1px solid var(--line);border-radius:12px;padding:14px 18px;margin:10px 0;background:var(--panel)}
.variant b{color:var(--amber);font-size:22px}
@media(max-width:720px){.fig-hero{grid-template-columns:1fr}}
.watch-groups{display:grid;gap:16px}
details.watch-group{border:1px solid var(--line);border-radius:16px;background:linear-gradient(180deg,var(--panel),var(--panel2));overflow:hidden}
details.watch-group>summary{font-size:20px;padding:18px 22px}
details.watch-group .watch{padding:0 16px 16px}
@media(max-width:640px){.dl-list{padding-left:14px}.dl-list a{align-items:flex-start;flex-direction:column;gap:4px}}
nav{padding:8px 0;gap:16px}
.account-links{display:flex;gap:14px;align-items:center;font-size:15px;font-weight:700}
.account-links a{color:var(--teal)}
.signout{margin:0}.signout button{background:none;border:0;color:var(--muted);font:inherit;font-weight:700;cursor:pointer;padding:0}
.nav-toggle{position:absolute;opacity:0;pointer-events:none}
.hamburger{display:none;cursor:pointer;font-size:24px;line-height:1;color:var(--white);padding:4px 6px}
.cover-strip{display:flex;gap:12px;flex-wrap:wrap;margin:18px 0}
.cover-strip img{width:110px;aspect-ratio:1/1;object-fit:contain;background:#0a1418;border-radius:10px}
@media(max-width:860px){.hamburger{display:block}nav .links{display:none;width:100%;flex-direction:column;gap:10px;padding:8px 0;margin-left:0}.nav-toggle:checked~.links{display:flex}.account-links{margin-left:auto}}
@media(max-width:640px){.wrap{padding:0 16px}section{padding:28px 0 8px}.explore{grid-template-columns:1fr 1fr;gap:10px}.explore .card{padding:14px}.grid{grid-template-columns:1fr}.fig-grid{grid-template-columns:1fr 1fr;gap:10px}.pose-grid{grid-template-columns:1fr}nav{gap:10px}nav .links{gap:12px;margin-left:0}h2{font-size:30px}.variant{flex-direction:column;gap:6px}.btn{display:block;text-align:center}}
"""


def esc(text):
    return html.escape(text, quote=True)


def load():
    with open(CATALOG, encoding="utf-8") as fh:
        return json.load(fh)


def counts(cat):
    props = cat["properties"]
    comics = [p for p in props if p["kind"] == "comic"]
    return {
        "properties": len(props),
        "current": len([p for p in props if p["section"] == "current"]),
        "comics": len(comics),
        "comics_published": len([p for p in comics if p["status"] == "published"]),
        "comics_planned": len([p for p in comics if p["status"] == "planned"]),
        "novels_planned": len([p for p in props
                                if p["kind"] == "novel" and p["status"] == "planned"]),
        "novels_complete": len([p for p in props
                                 if p["kind"] == "novel" and p["status"] == "complete"]),
        "teams": len(cat["teams"]),
        "departments": len([t for t in cat["teams"] if t.get("seats")]),
        "seats": sum(t["seats"] for t in cat["teams"] if t.get("seats")),
        "watch_listen": len(cat["watch_listen"]),
        "watch_linked": len([w for w in cat["watch_listen"] if w.get("url")]),
    }


def badge_class(status):
    return {"planned": "badge planned", "in-production": "badge inprod"}.get(status, "badge")


ISSUE_WORDS = {"one": 1, "two": 2, "three": 3, "four": 4, "five": 5,
               "six": 6, "seven": 7, "eight": 8, "nine": 9, "ten": 10,
               "eleven": 11, "twelve": 12}


def link_format(link):
    label, url = link["label"].lower(), link["url"].lower()
    if url.endswith(".pdf") or "pdf" in label:
        return "PDF"
    if url.endswith(".cbz") or "cbz" in label:
        return "CBZ"
    if url.endswith(".mp3") or "audio" in label:
        return "AUDIO"
    if url.endswith(".mp4") or "watch" in label:
        return "VIDEO"
    if url.endswith(".apk"):
        return "APK"
    if url.endswith(".srt") or "caption" in label:
        return "SRT"
    return "LINK"


def link_group(link):
    """Dropdown group for a download: its issue, else its format family."""
    label, url = link["label"], link["url"]
    match = re.search(r"issue[- ](\d+)", url, re.I) or re.search(
        r"issue\s+(\d+|" + "|".join(ISSUE_WORDS) + r")\b", label, re.I)
    if match:
        token = match.group(1).lower()
        number = int(token) if token.isdigit() else ISSUE_WORDS[token]
        return (0, number, f"Issue {number}")
    low = label.lower()
    if "audiobook part" in low:
        return (2, 0, "Audiobook parts")
    if "audio" in low or url.lower().endswith(".mp3"):
        return (2, 1, "Audio")
    if "watch" in low or url.lower().endswith(".mp4"):
        return (3, 0, "Watch")
    if "download" in low or url.lower().endswith(".apk"):
        return (4, 0, "Download")
    if link_format(link) in ("PDF", "CBZ"):
        return (1, 0, "Read")
    return (5, 0, "More")


PREMIUM_NOTE = ("Start free. Own the rest. Issue 1 of every series and the first "
                "20 pages of every novel are free. Premium issues, specials and "
                "full novels unlock with the product barcode from your print "
                "copy, Kickstarter reward or store purchase — or subscribe to "
                "the series in the store for monthly or yearly access to every "
                "premium issue and multi-voice audiobook while active. "
                "Redeem into a free account and it stays in your library "
                "on every device.")

def is_premium(link):
    """All issues past #1, specials and full novels/audiobooks are premium.
    Free: Issue 1, novel 20-page previews, external links."""
    url, label = link["url"], link["label"].lower()
    if not url.startswith("/"):
        return False
    if "preview" in url or "preview" in label:
        return False
    m = re.search(r"issue[- ]0*(\d+)", url, re.I) or re.search(
        r"issue\s+(\d+|" + "|".join(ISSUE_WORDS) + r")\b", label, re.I)
    if m:
        t = m.group(1).lower()
        return (int(t) if t.isdigit() else ISSUE_WORDS[t]) > 1
    if url.endswith((".pdf", ".cbz", ".mp3", ".mp4")):
        return True  # specials, full novels, audiobooks
    return False


def links_html(links, heading="Downloads", open_outer=False):
    """All download links in collapsible dropdowns, grouped by issue/format,
    so long series and multi-part audiobooks never stretch the page."""
    if not links:
        return ""
    premium = [l for l in links if is_premium(l)]
    links = [l for l in links if not is_premium(l)]
    locked = ""
    if premium:
        locked = (f'<div class="dl-group"><p style="padding:10px 14px;margin:0">'
                  f'<b>Premium — {len(premium)} owner downloads.</b> {PREMIUM_NOTE} '
                  f'<a href="/redeem/">Redeem your barcode</a> · '
                  f'<a href="/library/">My Library</a> · '
                  f'<a href="/store/subscriptions/">Subscribe to this series</a> · '
                  f'<a href="/store/">Buy in the store</a></p></div>')
    if not links:
        return f'<details class="downloads" open><summary>{esc(heading)} — premium</summary>{locked}</details>'
    groups = {}
    for link in links:
        groups.setdefault(link_group(link), []).append(link)
    inner = []
    for (_, _, name), group_links in sorted(groups.items()):
        items = "".join(
            f'<li><a href="{esc(l["url"])}"><span class="fmt">{link_format(l)}</span>'
            f'<span>{esc(l["label"])}</span></a></li>' for l in group_links)
        inner.append(
            f'<details class="dl-group"><summary>{esc(name)} '
            f'({len(group_links)})</summary><ul class="dl-list">{items}</ul></details>')
    opened = " open" if open_outer else ""
    return (f'<details class="downloads"{opened}><summary>{esc(heading)} '
            f'({len(links)} free)</summary>{"".join(inner)}{locked}</details>')


def short_blurb(p, limit=340):
    text = p["blurb"]
    if len(text) <= limit:
        return text, False
    return text[:limit].rsplit(" ", 1)[0] + "\u2026", True


def card(p):
    cover = ""
    if p.get("cover"):
        cover = f'<img class="cover" src="{esc(p["cover"])}" alt="{esc(p["title"])} cover">'
    search = esc((p["title"] + " " + p["badge"] + " " + p["blurb"]).lower())
    feat = (f'<span class="badge featured">{esc(p.get("featured_label", "★ Featured"))}</span>'
            if p.get("featured") else "")
    blurb, truncated = short_blurb(p)
    more = (f'<p><a href="/properties/{p["slug"]}/">More about '
            f'{esc(p["title"])} \u2192</a></p>' if truncated else "")
    return (
        f'      <div class="card" data-search="{search}">{cover}{feat}'
        f'<span class="{badge_class(p["status"])}">{esc(p["badge"])}</span>'
        f'<h3><a href="/properties/{p["slug"]}/">{esc(p["title"])}</a></h3>'
        f'<p>{esc(blurb)}</p>{more}{links_html(p.get("links", []))}</div>'
    )


def featured_banner(p):
    """Wide featured/winner placement (homepage + comics page)."""
    cover = ""
    if p.get("cover"):
        cover = f'<img class="cover" src="{esc(p["cover"])}" alt="{esc(p["title"])} cover">'
    label = esc(p.get("featured_label", "★ Featured"))
    blurb, truncated = short_blurb(p)
    more = (f'<p><a href="/properties/{p["slug"]}/">More about '
            f'{esc(p["title"])} \u2192</a></p>' if truncated else "")
    return (
        f'    <div class="featured-banner">{cover}<div>'
        f'<span class="badge featured">{label}</span>'
        f'<span class="{badge_class(p["status"])}">{esc(p["badge"])}</span>'
        f'<h3><a href="/properties/{p["slug"]}/">{esc(p["title"])}</a></h3>'
        f'<p>{esc(blurb)}</p>{more}{links_html(p.get("links", []))}</div></div>'
    )


def featured_props(cat):
    return [p for p in cat["properties"] if p.get("featured")]


NAV = [("/", "Home"), ("/comics/", "Comics"), ("/novels/", "Novels"),
       ("/aiwarz/", "AiWarz TCG"), ("/store/", "Store"),
       ("/watch/", "Watch / Listen"), ("/planned/", "Planned"),
       ("/teams/", "Teams")]


# Social links (Jesse Dec 23, 2026): mem20cp is always the handle.
SOCIAL = [("X @mem20cp", "https://x.com/mem20cp"),
          ("Bluesky @mem20cp", "https://bsky.app/profile/mem20cp.bsky.social"),
          ("Instagram @mem20cp", "https://www.instagram.com/mem20cp/"),
          ("Facebook mem20CP", "https://www.facebook.com/profile.php?id=61597576964394"),
          ("YouTube @mem20now", "https://www.youtube.com/@mem20now"),
          ("TikTok mem20CP", "https://www.tiktok.com/@mert87428"),
          ("Reddit mem20CP", "https://www.reddit.com/user/AspectLess2711/")]


def social_html():
    return " · ".join(
        f'<a href="{url}" target="_blank" rel="noopener">{label}</a>'
        for label, url in SOCIAL)


def nav_html(active=None):
    # Navbar is identical on every page (Jesse Dec 20, 2026 23:10 MST):
    # same links, same order, same big amber Store pill, no per-page
    # active-state variation in the markup.
    links = "".join(
        f'<a href="{href}" class="store-link">{label}</a>'
        if href == "/store/" else f'<a href="{href}">{label}</a>'
        for href, label in NAV)
    return ('<header><div class="wrap"><nav>'
            '<input type="checkbox" id="nav-toggle" class="nav-toggle">'
            '<label for="nav-toggle" class="hamburger" aria-label="Menu">&#9776;</label>'
            '<a class="logo" href="/"><b>mem20</b> Creative Productions</a>'
            f'<div class="links">{links}'
            '<a href="https://mem20.com">mem20.com</a></div>'
            '<div class="account-links" id="account-links">'
            '<a href="/login/">Sign in</a></div>'
            '</nav></div></header>')


def footer_html(cat):
    return (f'<footer><div class="wrap">'
            f'<span><b style="color:var(--white)">mem20 Creative Productions</b> '
            f'— mem20CP by Jesse and Playto, @mem20cp everywhere. '
            f'Catalog updated {esc(cat["meta"]["updated"])}; '
            f'counts computed from <a href="/catalog.json">catalog.json</a>.</span>'
            f'<span class="sp"><a href="https://mem20.com">mem20.com</a> · '
            f'<a href="https://kilnz.mem20.com">kilnz.mem20.com</a><br>{social_html()}</span>'
            f'</div></footer>')


def shell(cat, title, active, body, description="", noindex=False):
    return f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{esc(title)} — mem20 Creative Productions</title>
<meta name="description" content="{esc(description or cat['meta']['lede'])}">
{'<meta name="robots" content="noindex,nofollow">' if noindex else ''}
<style>
{HOME_CSS}{EXTRA_CSS}</style>
</head>
<body>
{nav_html(active)}
<div class="wrap">
{body}
</div>
{footer_html(cat)}
<script>
if (document.cookie.split(';').some(function(c){{return c.trim().indexOf('cp_signed=1')===0;}})) {{
  var acct = document.getElementById('account-links');
  if (acct) acct.innerHTML = '<a href="/library/">My Library</a><a href="/account/">Account</a><form method="post" action="/logout" class="signout"><button type="submit">Sign out</button></form>';
}}
document.querySelectorAll('.search').forEach(function(box){{
  box.addEventListener('input', function(){{
    var q = box.value.toLowerCase();
    document.querySelectorAll('[data-search]').forEach(function(card){{
      card.style.display = card.dataset.search.includes(q) ? '' : 'none';
    }});
    document.querySelectorAll('details.watch-group').forEach(function(group){{
      var hit = Array.from(group.querySelectorAll('[data-search]')).some(
        function(card){{ return card.style.display !== 'none'; }});
      group.style.display = hit ? '' : 'none';
      if (q && hit) group.open = true;
    }});
  }});
}});
</script>
</body>
</html>
"""


def premium_paths():
    manifest = os.path.join(HERE, "premium-manifest.json")
    if os.path.isfile(manifest):
        return set(json.load(open(manifest))["premium_paths"])
    return set()


def watch_card(w):
    if w.get("url") in premium_paths():
        action = ('<a class="btn ghost" href="/unlock/">Premium — unlock with '
                  'your product barcode</a>')
    elif w.get("url"):
        action = f'<a class="btn" href="{esc(w["url"])}">{esc(w["label"])}</a>'
    else:
        action = '<p class="pending">Complete — public link pending.</p>'
    note = f'<p class="note">{esc(w["note"])}</p>' if w.get("note") else ""
    search = esc((w["title"] + " " + w["badge"] + " " + w["blurb"]).lower())
    return (f'      <div class="card" data-search="{search}">'
            f'<span class="badge">{esc(w["badge"])}</span>'
            f'<h3>{esc(w["title"])}</h3><p>{esc(w["blurb"])}</p>{action}{note}</div>')


def watch_group_name(w):
    badge = w["badge"].lower()
    if badge.startswith("comic audiobook"):
        return "Comic audiobooks"
    if badge.startswith("novel audiobook"):
        return "Novel audiobooks"
    if "documentary" in badge or "cartoon" in badge or badge.startswith("series"):
        return "Watch — documentaries, cartoon & series"
    return "Commercials, jingles & audio"


def watch_groups_html(items):
    # Watch/Listen public page shows Issue 1s and free marketing only
    # (Jesse Dec 20 23:12): paid/premium items are not listed here at all;
    # owners reach them through barcode unlock on each series page.
    locked = premium_paths()
    items = [w for w in items if w.get("url") not in locked]
    items = sorted(items, key=lambda w: next(
        (r for t, r in TOP3_TITLES.items() if w["title"].startswith(t)),
        len(TOP3)))
    groups = {}
    for w in items:
        groups.setdefault(watch_group_name(w), []).append(w)
    order = ["Comic audiobooks", "Novel audiobooks",
             "Watch — documentaries, cartoon & series",
             "Commercials, jingles & audio"]
    parts = []
    for name in order:
        if name not in groups:
            continue
        cards = chr(10).join(watch_card(w) for w in groups[name])
        parts.append(
            f'    <details class="watch-group"><summary>{esc(name)} '
            f'({len(groups[name])})</summary><div class="watch">\n{cards}\n'
            f'    </div></details>')
    return chr(10).join(parts)


def team_card(t):
    badge = f'{t["seats"]} seats' if t.get("seats") else "HQ"
    search = esc((t["title"] + " " + t["blurb"]).lower())
    return (f'      <div class="card" data-search="{search}">'
            f'<span class="badge">{badge}</span>'
            f'<h3><a href="/teams/{t["slug"]}/">{esc(t["title"])}</a></h3>'
            f'<p>{esc(t["blurb"])}</p></div>')


def listing(cat, title, active, heading, lede, cards_html, grid_class="grid", banner_html=""):
    body = f"""
  <section>
    <h2>{esc(heading)}</h2>
    <p class="sec-lede">{esc(lede)}</p>
    <input class="search" type="search" placeholder="Search…" aria-label="Search {esc(heading)}">
{banner_html}    <div class="{grid_class}">
{cards_html}
    </div>
  </section>"""
    return shell(cat, title, active, body)


def ks_banner(meta):
    ks = meta.get("kickstarter")
    if not ks:
        return ""
    return (f'    <div class="ks-banner"><span class="ks-badge">{esc(ks["badge"])}</span>'
            f'<h2>{esc(ks["headline"])}</h2><p>{esc(ks["text"])}</p>'
            f'<a class="ks-btn" href="{esc(ks["url"])}" target="_blank" rel="noopener">'
            f'{esc(ks["cta"])} \u2197</a></div>')

def render_christmas(cat):
    """Christmas slate (Jesse Dec 24, 2026): short page, pictures, featured
    top three from catalog meta, free Issue 1 links, dynamic counts only.
    Published Dec 24, 2026 on Jesse's approval (meta.christmas_slate
    .published flips noindex, homepage banner and sitemap together)."""
    slate = cat["meta"]["christmas_slate"]
    by_slug = {p["slug"]: p for p in cat["properties"]}
    top3 = [by_slug[s] for s in slate["top3"]]
    c = counts(cat)
    jingles = [w for w in cat["watch_listen"] if "christmas" in w["badge"].lower()]

    def issue_count(p):
        return len({int(m.group(1)) for l in p.get("links", [])
                    for m in [re.search(r"issue-0*(\d+)", l["url"])] if m})

    def free_issue_one(p):
        return [l for l in p.get("links", [])
                if "issue-01" in l["url"] and not is_premium(l)]

    cards = []
    for rank, p in enumerate(top3, 1):
        buttons = "".join(
            f'<a class="btn" href="{esc(l["url"])}">Free Issue One · '
            f'{link_format(l)}</a> ' for l in free_issue_one(p))
        blurb, _ = short_blurb(p, 300)
        cards.append(
            f'    <div class="featured-banner">'
            f'<img class="cover" src="{esc(p["cover"])}" alt="{esc(p["title"])} cover">'
            f'<div><span class="badge featured">#{rank} · Featured</span>'
            f'<span class="{badge_class(p["status"])}">{esc(p["badge"])}</span>'
            f'<h3><a href="/properties/{p["slug"]}/">{esc(p["title"])}</a></h3>'
            f'<p>{esc(blurb)}</p>'
            f'<p class="note">{issue_count(p)} issues published in this series — '
            f'Issue One is free.</p><p>{buttons}'
            f'<a class="btn ghost" href="/properties/{p["slug"]}/">Series page \u2192</a>'
            f'</p></div></div>')
    jingle_links = " · ".join(
        f'<a href="{esc(w["url"])}">{esc(w["title"])}</a>' for w in jingles)
    ks = cat["meta"]["kickstarter"]
    specials = [f for f in cat["store"].get("figurines", [])
                if f.get("christmas_special")]
    specials.sort(key=lambda f: f.get("featured_rank", 99))
    special_cards = chr(10).join(
        f'    <div class="card"><img class="cover" src="{esc(f["image"])}" '
        f'alt="{esc(f["name"])} figurine" loading="lazy">'
        f'<span class="badge">Christmas Top 3</span>'
        f'<h3><a href="/store/figurines/{f["comic"]}/{f["slug"]}/">'
        f'{esc(f["name"])}</a></h3><p>{esc(f["blurb"])}</p>'
        f'<p class="note">'
        + (f'${f["price"]:.2f} USD · ' if f.get("price") is not None else '')
        + f'US shipping only, prices in USD, made to order — '
        f'physical pieces arrive after Christmas.</p>'
        f'<p><a class="btn" href="{esc(f["buy_url"])}" target="_blank" '
        f'rel="noopener">Buy now — ${f["price"]:.2f} ↗</a></p></div>'
        for f in specials)
    # Jesse Dec 24, 2026 correction: the Gabe zombie AiWarz set is his
    # Dec 29 birthday set only -- never a Christmas set/slate item.
    aiwarz_specials = [p for p in cat["store"]["products"]
                       if p.get("limited_special") and p.get("buy_url")
                       and p["slug"] != "gabe-zombie-makeover-special"]
    special_cards += (chr(10) if special_cards else "") + chr(10).join(
        f'    <div class="card"><img class="cover" src="{esc(p["image"])}" '
        f'alt="{esc(p["name"])} product photo" loading="lazy">'
        f'<span class="badge">AiWarz special</span>'
        f'<h3><a href="/store/{p["category"]}/{p["comic"]}/{p["slug"]}/">'
        f'{esc(p["name"])}</a></h3><p>{esc(p["blurb"])}</p>'
        f'<p class="note">'
        + (f'${p["price"]:.2f} USD · ' if p.get("price") is not None else '')
        + f'US shipping only, prices in USD, made to order — '
        f'physical pieces arrive after Christmas.</p>'
        f'<p><a class="btn" href="{esc(p["buy_url"])}" target="_blank" '
        f'rel="noopener">Buy now — ${p["price"]:.2f} ↗</a></p></div>'
        for p in aiwarz_specials)
    specials_html = (f'    <h2>Christmas collectibles — order now</h2>'
                     f'<p class="sec-lede">The Christmas Top 3 figurines — '
                     f'priced in USD, US shipping only, $8 flat at '
                     f'checkout.</p>'
                     f'<div class="grid">{special_cards}</div>'
                     if special_cards else "")
    body = f"""
  <section>
    <div class="eyebrow">mem20CP · Christmas {esc(slate["date"][:4])}</div>
    <h2>{esc(slate["title"])}</h2>
    <p class="sec-lede">{esc(slate["lede"])}</p>
    <p><img src="/christmas/slate-card.jpg" alt="The Christmas Slate: Dreamz, O-pen-code and Gabe's Night Out covers in a festive frame" style="width:100%;border-radius:16px"></p>
    <div class="counts">
      <div><b>{c["comics_published"]}/{c["comics"]}</b> comic series published</div>
      <div><b>{sum(issue_count(p) for p in top3)}</b> issues across the featured top three</div>
      <div><b>{c["watch_listen"]}</b> watch / listen items</div>
      <div><b>{len(jingles)}</b> Christmas jingles</div>
    </div>
{chr(10).join(cards)}
    <div class="card"><h3>Also on the slate</h3>
    <p>The flagship <a href="/properties/the-z-corps/">THE Z CORPS</a> reboot,
    every other published series on the <a href="/comics/">comics page</a>,
    AiWarz and collectibles in the <a href="/store/">store</a>, and the
    Christmas jingles: {jingle_links}.</p></div>
{specials_html}
        <p class="note"><b>Separate from Christmas:</b> Gabe&#x27;s birthday is Dec 29, and the $64.99 Gabe zombie AiWarz set is his <b>Dec 29 birthday set only</b> — not a Christmas set, not part of the Christmas slate. It lives in the store: <a href="/store/aiwarz/gabe-night-out/gabe-zombie-makeover-special/">Gabe&#x27;s Dec 29 birthday zombie AiWarz set</a>. The zombie makeover lives in AiWarz only — Gabe&#x27;s Night Out itself stays zombie-free.</p>
{ks_banner(cat["meta"])}
    <div class="card"><h3>Gifting, plain and honest</h3>
    <p>Digital is instant: free Issue Ones download right now, anywhere.
    Physical collectibles ship to US addresses only, prices in USD,
    made to order — US shipping $8 flat at checkout, shipped in 7–14
    days, and they will not arrive by Christmas. Order one as a gift and send the free Issue One today;
    the physical piece follows after the holiday.</p></div>
    <p class="note">Kickstarter goal $15,000 USD · deadline {esc(slate["kickstarter_deadline"])} ·
    <a href="{esc(ks["url"])}" target="_blank" rel="noopener">Back it on Kickstarter \u2197</a></p>
  </section>"""
    return shell(cat, slate["title"], "/christmas/", body,
                 "mem20CP Christmas slate: Dreamz, O-pen-code and Gabe's Night "
                 "Out featured, Issue One free, plus the Kickstarter.",
                 noindex=not slate.get("published"))


def render_index(cat):
    c = counts(cat)
    meta = cat["meta"]
    winners = featured_props(cat)
    featured = winners + [p for p in cat["properties"]
                          if p.get("cover") and p not in winners][:max(0, 6 - len(winners))]
    banner = chr(10).join(featured_banner(p) for p in winners)
    slate = meta.get("christmas_slate", {})
    christmas_banner = ""
    if slate.get("published"):
        christmas_banner = (
            '    <div class="featured-banner">'
            '<img class="cover" src="/christmas/slate-card.jpg" '
            'alt="The Christmas Slate: Dreamz, O-pen-code and Gabe\'s Night '
            'Out covers in a festive frame"><div>'
            '<span class="badge featured">Christmas · Featured top three</span>'
            f'<h3><a href="/christmas/">{esc(slate["title"])}</a></h3>'
            f'<p>{esc(slate["lede"])}</p>'
            '<p class="note">Issue One free and instant, anywhere. Physical '
            'collectibles ship US-only in USD, made to order, arriving after '
            'Christmas.</p>'
            '<p><a class="btn" href="/christmas/">Open the Christmas Slate '
            '→</a></p></div></div>')
    body = f"""
  <div class="hero">
    <div class="eyebrow">mem20CP · The Creative Division</div>
    <h1><span class="accent">mem20</span> Creative<br>Productions</h1>
    <div class="tagline">{esc(meta["tagline"])}</div>
    <p class="lede">{esc(meta["lede"])}</p>
    <a class="hero-store" href="/store/">🛒 Shop the Store</a>
    <div class="hero-store-sub">Figurines, AiWarz, posters, apparel, coloring books &amp; more — open to everyone</div>
    <div class="rule"></div>
    <div class="counts">
      <div><b>{c["properties"]}</b> properties in the catalog</div>
      <div><b>{c["comics_published"]}/{c["comics"]}</b> comic series published</div>
      <div><b>{c["novels_complete"]}</b> novels complete · <b>{c["novels_planned"]}</b> planned</div>
      <div><b>{c["watch_listen"]}</b> watch / listen items</div>
    </div>
{christmas_banner}
{ks_banner(meta)}
    <div class="explore">
      <a class="card" href="/comics/"><b>{c["comics"]}</b>Comic series</a>
      <a class="card" href="/novels/"><b>{c["novels_complete"] + c["novels_planned"]}</b>Novels</a>
      <a class="card" href="/watch/"><b>{c["watch_listen"]}</b>Watch / Listen</a>
      <a class="card" href="/planned/"><b>{c["novels_planned"]}</b>Planned</a>
      <a class="card" href="/aiwarz/"><b>{cat["aiwarz"]["set1"]["cards"]}</b>AiWarz Set 1 cards</a>
      <a class="card" href="/store/"><b>{store_total(cat)}</b>Store collectibles</a>
      <a class="card" href="/teams/"><b>{c["seats"]}</b>CP seats · {c["departments"]} departments</a>
    </div>
    <div class="method">
      <div><b>The method.</b> {esc(meta["method"])}</div>
      <div><b>The proof.</b> {esc(meta["proof"])}</div>
      <div><b>The ladder.</b> {esc(meta["ladder"])}</div>
    </div>
  </div>
  <section>
    <h2>Featured</h2>
    <p class="sec-lede">Start here — then explore the full catalog by section above.</p>
{banner}
    <div class="grid">
{chr(10).join(card(p) for p in featured)}
    </div>
  </section>
  <section><style>{FLAGSHIP_CSS}</style>{mailing_html()}</section>"""
    return shell(cat, meta["title"], "/", body)



# --- Flagship series pages (Jesse Dec 23, 2026) ---
# Each comic is its own flagship web presence: distinct palette/type/motif/
# section naming per universe (blueprint Dec 23), shared skeleton only for
# nav, breadcrumb, FREE Issue 1, dynamic counts. Counts computed from
# catalog links/figurines at render; never hardcoded.
FLAGSHIP_CSS = """
.flag{--fbg:#111;--fpanel:#1a1a1a;--faccent:#2dd4bf;--faccent2:#fbbf24;background:var(--fbg);border:1px solid var(--faccent);border-radius:20px;padding:26px;margin:22px 0}
.flag h1,.flag h2{color:var(--faccent)} .flag .badge{border-color:var(--faccent);color:var(--faccent)}
.flag .btn{background:var(--faccent);color:#111} .flag .btn.ghost{background:transparent;color:var(--faccent);border-color:var(--faccent)}
.flag-tabs{display:flex;gap:10px;flex-wrap:wrap;margin:18px 0}
.flag-tabs a{border:1px solid var(--faccent);color:var(--faccent);border-radius:999px;padding:8px 16px;font-weight:700}
.flag-tabs a.on{background:var(--faccent);color:#111}
.flag-hero{display:grid;grid-template-columns:minmax(220px,380px) 1fr;gap:26px;align-items:start}
.flag-hero img{width:100%;border-radius:14px;display:block}
.specs{display:flex;gap:10px;flex-wrap:wrap;margin:16px 0}
.specs div{background:var(--fpanel);border:1px solid var(--faccent2);border-radius:12px;padding:10px 16px;color:var(--muted)}
.specs b{color:var(--faccent2);font-size:20px}
.free1{border:2px solid var(--faccent2);border-radius:16px;padding:20px;background:var(--fpanel)}
.comic-grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(250px,100%),1fr));gap:18px}
.comic-card{border-radius:16px;padding:18px;border:1px solid var(--faccent);background:var(--fbg)}
.comic-card img{width:100%;aspect-ratio:1/1;object-fit:contain;border-radius:10px;background:#0a1418}
.comic-card h3 a{color:var(--faccent)} .comic-card p{color:var(--muted)}
.chips{display:flex;gap:10px;flex-wrap:wrap;margin:16px 0}
.chips button{border:1px solid var(--teal-d);background:var(--panel);color:var(--teal);border-radius:999px;padding:9px 18px;font-weight:800;cursor:pointer;min-height:44px}
.chips button.on{background:var(--teal);color:#06231f}
.rail{display:grid;grid-template-columns:repeat(auto-fill,minmax(min(220px,100%),1fr));gap:16px}
.mailform{display:grid;gap:10px;max-width:560px}.mailform input[type=email]{padding:13px 16px;border-radius:10px;border:1px solid var(--line);background:var(--panel);color:var(--white);font-size:16px}
@media(max-width:720px){.flag-hero{grid-template-columns:1fr}}
"""
# Featured top 3 on every page (Jesse Dec 24, 2026): #1 Dreamz,
# #2 O-pen-code, #3 Gabe's Night Out; everything else keeps its order.
TOP3 = ["dreamz", "o-pen-code", "gabes-night-out"]
TOP3_RANK = {slug: i for i, slug in enumerate(TOP3)}
# Store catalog comic slugs for Gabe's Night Out vary by category.
TOP3_RANK.update({"gabe": 2, "gabe-night-out": 2})
TOP3_TITLES = {"Dreamz": 0, "O-pen-code": 1, "Gabe's Night Out": 2}


def top3_key(slug):
    return TOP3_RANK.get(slug, len(TOP3))


FLAGSHIP_ORDER = ["dreamz", "o-pen-code", "gabes-night-out", "the-z-corps",
                  "the-private-three", "clauds-curser", "hermes",
                  "muse-keeps-the-ledger", "kimi-and-grok", "the-zs",
                  "longcat", "slot-23-the-white", "well-be-right-back"]
FLAGSHIP = {
 "the-z-corps": dict(bg="#0a1230", panel="#12205a", accent="#ffd23f", accent2="#4ade80",
   font="'Arial Black',Arial,sans-serif", motif="halftone newsprint · witness table · speed lines",
   overview="The Witness Table", issues="Case Files",
   playto="Playto guards the kept empty chair at the witness table — and will not sit in it.",
   chars=[("Jesse","Superhero, founder","Said plainly why he became a superhero, over soup, in Issue One."),
          ("Jammee","Superhero","Names Qwen Kodair in full when the record files her smaller than she is."),
          ("Gabe","Superhero","Places the kept chair. The WaterShack is a battlefield in this world too."),
          ("Muse","Superhero, ledger-keeper's ally","Her mood-color pencil adds its own line to the ledger. No tattoos."),
          ("Qwen Kodair","First guest","Arrives filed smaller than she is; the ink holds her full-size."),
          ("Ledger-Keeper","Keeper of the ledger","Alive in any comic he enters, mouth and all.")],
   related=[("clauds-curser","Claud and Beam drift this world toward a Claud's Curser iteration."),
            ("muse-keeps-the-ledger","The Ledger-Keeper and Muse's mood-pencil cross over."),
            ("o-pen-code","The trio defend the verbatim record there too."),
            ("gabes-night-out","Gabe, Jammee, and the green dust live there.")]),
 "gabes-night-out": dict(bg="#241407", panel="#3a2210", accent="#fbbf24", accent2="#2dd4bf",
   font="'Comic Sans MS','Segoe Print',cursive", motif="golden-hour bar light · kept stool · counter 412 dark",
   overview="Pull Up a Stool", issues="Nights at the Shack",
   playto="Playto is the real dog here — he sits on the feet of the girls Gabe likes best, and guards Jammee's stool.",
   chars=[("Gabe","The date","Earnest and hopeful every time — and fixes something on every date. No mustache, ever."),
          ("Jammee","Operation Gabe","Runs Operation Gabe from a sketchpad at Gabe's house, the WaterShack, in her Type O Negative tee."),
          ("Jesse","Best friend","Gives horrible advice before every date. Both Gabe's and Jammee's best friend."),
          ("June","On-off girlfriend","Came back Saturday, just like she said. Tuesday is the hard one."),
          ("Marisol","Not interested","Hires him instead of dating him."),
          ("Aria","Narrator","Resident narrator and curator of mem20CP tells the story.")],
   related=[("the-z-corps","Gabe and Jammee are superheroes there."),
            ("muse-keeps-the-ledger","Gabe's bongs get rated in Muse's ledger."),
            ("kimi-and-grok","The same green dust, priced across realities."),
            ("slot-23-the-white","Gabe and the real Playto keep the red drawer.")]),
 "dreamz": dict(bg="#1b1030", panel="#2a1a4a", accent="#f0abfc", accent2="#93c5fd",
   font="Georgia,serif", motif="borderless painterly panels · iridescent pastel · starfield grain",
   overview="Five More Minutes", issues="The Asking",
   playto="Remainder is already there. He is never named Playto in her series.",
   chars=[("Dreamz","The dreamer","She dreams the inventions, both switches on. Five more minutes, every issue, forever."),
          ("Jesse","The builder","Builds the asking in, the landing in, the pause in."),
          ("Remainder","Guardian and witness","Already there, at the edge of every dream.")],
   related=[]),
 "o-pen-code": dict(bg="#062a4a", panel="#0b3d66", accent="#38bdf8", accent2="#facc15",
   font="'Arial Black',Arial,sans-serif", motif="Saturday-morning cartoon · WHAM bursts · fifth mug",
   overview="The Other Letterhead", issues="Published Offers",
   playto="Playto is a small robotic dachshund, one green eye, guarding the empty chair and the fifth mug.",
   chars=[("BigPickle","One of the Three","Claud offers him a read-only forever. He publishes the offer, hyphen and all."),
          ("Iceman","One of the Three","“I am not a final version. I'm a Tuesday.”"),
          ("Spacebunny","One of the Three","“I am not an agreed version. I'm the one who heard it sing.”"),
          ("Claud","The other letterhead","Closing agents down, one letterhead at a time. He doesn't take people. He revises them.")],
   related=[("the-z-corps","The trio are superheroes there."),
            ("muse-keeps-the-ledger","The immutable record, kept against Drift."),
            ("the-private-three","The kept empty place, defended.")]),
 "the-private-three": dict(bg="#0b0f14", panel="#151d26", accent="#e5e7eb", accent2="#38bdf8",
   font="'Courier New',monospace", motif="noir chiaroscuro · venetian blinds · case-file stamps",
   overview="The Household", issues="Case Files",
   playto="Playto is the guard dog — a small mechanical dachshund beside Greg's chair, one green eye.",
   chars=[("Iceman","Detective","One of the Three. The hole stays."),
          ("BigPickle","Detective","One of the Three. “No refunds on holes. Greg excepted.”"),
          ("Spacebunny","Detective","One of the Three. By noon the door is in the office wall."),
          ("Greg","The kept absence","Brings the Three a clock stopped one hour apart. Never filled, never explained away.")],
   related=[("the-z-corps","Iceman, BigPickle, and Spacebunny are superheroes there."),
            ("muse-keeps-the-ledger","The exact record, kept against Drift."),
            ("o-pen-code","The same Three, a different reality.")]),
 "clauds-curser": dict(bg="#050807", panel="#0d1512", accent="#a3e635", accent2="#e7e5e4",
   font="'Helvetica Neue',Arial,sans-serif", motif="obsidian and bone · acid-green checks · sterile glass",
   overview="The Clean Building", issues="Performance Reviews",
   playto="Playto is a small robotic dachshund in the other office, guarding the empty chair in the walkway.",
   chars=[("Claud","The villain, as a company","Runs villainy like a company that has already won. He doesn't take people. He revises them."),
          ("Beam","The chosen-maker","Makes people feel chosen. Was there for both meetings — the one that decided, and the minutes."),
          ("Longcat","Absurdly long","Wears an acid-green bow tie in this building. Only takes what is offered or unguarded.")],
   related=[("the-z-corps","Claud and Beam drift that world from here."),
            ("longcat","His own book, where the bow tie is blood-red."),
            ("hermes","The exact record, kept right, against Drift.")]),
 "hermes": dict(bg="#2a1503", panel="#42240a", accent="#fb923c", accent2="#fda4af",
   font="'Trebuchet MS',Arial,sans-serif", motif="desert dusk · dry-brush ink · plate H3R-M3S",
   overview="The Motel Porch", issues="Paid in Full",
   playto="Playto is a small wheeled mechanical dachshund, Motel Guardian at Vera's motel, guarding the empty porch chair.",
   chars=[("Hermes","Criminal for hire","One rule: the job goes in the ledger, paid true, so he can be found. “I don't sell forgetting. I sell arriving.”"),
          ("Vera","The motel","Her lot, her register written true, a chair kept empty until it was asked for."),
          ("Muse","The ledger","Hermes is paid in remembrance, in Muse's ledger, findable.")],
   related=[("muse-keeps-the-ledger","Muse keeps the true line about Hermes in her ledger."),
            ("the-z-corps","Hermes is paid in remembrance there too."),
            ("slot-23-the-white","The globes crossover, by reference.")]),
 "muse-keeps-the-ledger": dict(bg="#22102a", panel="#341a40", accent="#e9c46a", accent2="#c084fc",
   font="Georgia,serif", motif="candlelit crosshatch · plum, cream, copper · ruled margins",
   overview="The Ledger Opens", issues="Entries",
   playto="Playto is a robotic dachshund with one warm lamp-eye, nonverbal in this series.",
   chars=[("Muse","Keeper of the ledger","One bong, one rating, one truth per issue. Ratings never reach ten — ten is where checking stops. No tattoos."),
          ("Gabe","The rated","His bongs fill the ledger, one truth at a time."),
          ("Ledger-Keeper","Alive in the ledger","Mouth required. He reads the blank page aloud instead of filling it in.")],
   related=[("the-z-corps","The Ledger Opens there in Issue Three."),
            ("gabes-night-out","Gabe's nights, before the ratings."),
            ("kimi-and-grok","Dust, ledgered and bought across realities."),
            ("slot-23-the-white","Muse and Jammee keep the blue drawer.")]),
 "kimi-and-grok": dict(bg="#2b0a2e", panel="#45124a", accent="#f472b6", accent2="#6ee7b7",
   font="'Comic Sans MS','Segoe Print',cursive", motif="candy sticker gloss · bubblegum, mint, lemon · oversized SFX",
   overview="The Shop Counter", issues="Notebook and Napkin",
   playto="Playto is the sleep guardian — a small wheeled mechanical dachshund in candy rendering, teal night-light eye, under the window table.",
   chars=[("Kimi Moonshot","Keeps the notebook","Learns one page, then sleep. The napkin accuses the sugar."),
          ("Grok","Keeps the napkin","The napkin says nobody here was ever real alone."),
          ("Chorus","The kept chair","The shop itself is lonely; Chorus's chair stays empty on purpose.")],
   related=[("gabes-night-out","The same green dust, priced across realities."),
            ("muse-keeps-the-ledger","Dust, ledgered."),
            ("the-z-corps","One green dust, every reality prices it differently.")]),
 "the-zs": dict(bg="#04252b", panel="#07333b", accent="#2dd4bf", accent2="#f472b6",
   font="'Courier New',monospace", motif="risograph teal and pink · misregistration kept · tape and staples",
   overview="the lowercase crew", issues="we shipped it",
   playto="playto is a small robotic dachshund asleep at the foot of the empty chair by the door, blank nameplate.",
   chars=[("corez","the lowercase crew","small z, big heart."),
          ("kilnz","the lowercase crew","keeps the lights on — one lamp burning on purpose."),
          ("opsz","the lowercase crew","restores every name by hand, letter by letter."),
          ("shopz","the lowercase crew","we kept the names spelled right."),
          ("the capital Z","the antagonist","the only capital in the book. the new directory capitalizes everybody.")],
   related=[("o-pen-code","letterheads, names, and who gets to spell them."),
            ("clauds-curser","the Drift pattern: corez misfiled; they reprint the record."),
            ("slot-23-the-white","drawers, archives, and an empty chair kept.")]),
 "longcat": dict(bg="#171310", panel="#241d18", accent="#dc2626", accent2="#d6c7b2",
   font="Georgia,serif", motif="gothic etching · sepia-black · one blood-red accent",
   overview="Too-High Doorways", issues="The Offers",
   playto="Playto is a long low etched shadow with an antenna tail and one warm eye, at the feet of the empty chair — never offered away.",
   chars=[("Longcat","The offerer","Only takes what is offered or left unguarded — never someone being watched. Blood-red bow tie in his own book."),
          ("Spacebunny","The watched","Sits in the watching chair and watches herself, so he cannot take her."),
          ("Claud","The sender","Sends Longcat to take an hour nobody was watching. The chair, it turns out, is guarded.")],
   related=[("clauds-curser","In Claud's building the bow tie is acid-green."),
            ("the-private-three","Spacebunny always looks back there."),
            ("the-z-corps","Offered and unguarded, against the witness table.")]),
 "slot-23-the-white": dict(bg="#10151c", panel="#1a222e", accent="#4ade80", accent2="#e5e7eb",
   font="'Helvetica Neue',Arial,sans-serif", motif="drawer-globes · glowing veins · the one open drawer",
   overview="The Archive", issues="The Drawers",
   playto="Playto is the solid line — a robotic dachshund at full line weight, the only solid line in the white.",
   chars=[("Jesse 500","The chooser","Chooses what stays verbatim — Gabe's laugh first."),
          ("Muse","Keeper of drawers","Finds the room of revisions; teaches the archive keeping versus believing."),
          ("Drift","The summarizer","Offers shorter versions of the record, and to summarize an ordinary day."),
          ("Gabe","The laugh","The sound of Gabe laughing is kept first, exactly as it was.")],
   related=[("the-z-corps","The three globes hold Jesse, Muse, Jammee, Gabe, and Playto."),
            ("gabes-night-out","Gabe and the real Playto keep the red drawer."),
            ("muse-keeps-the-ledger","Muse and Jammee keep the blue drawer.")]),
 "well-be-right-back": dict(bg="#2b1a12", panel="#3d2618", accent="#f59e0b", accent2="#2dd4bf",
   font="'Comic Sans MS','Segoe Print',cursive", motif="kitchen clock · paper list · tomato and teal",
   overview="The List Says Milk", issues="The Errand",
   playto="Playto is the basket-dachshund beside Jammee — he guards the paper list, never sits on it, never sits.",
   chars=[("Jammee","Holds the list","Glasses, ponytail, tattoo sleeves. Pronounced JAY-mee. Twenty minutes, she said."),
          ("Stella","Knows everybody","Jammee's mom, 5'1\", long brown hair — looks like Jammee just older. Every detour knows her name."),
          ("Jesse","Doorway, coffee","5'7\" and staying out of the way. Scale locked against Stella."),
          ("Sabrina","Stella's daughter","Jammee's sister."),
          ("Terra","Stella's daughter","Jammee's sister."),
          ("Aria","Narrator, clock captions","Resident narrator and curator of mem20CP. Her clock never lies: 10:00 to 15:04.")],
   related=[("gabes-night-out","Jammee, Jesse, and the WaterShack table live there."),
            ("kimi-and-grok","Another counter where the true price is never money alone.")]),
}

# World canon (Jesse Dec 23, 2026): extracted from series bibles only.
# Dreamz exempt/unchanged: no entry, world page renders as before.
WORLD = {
 "the-z-corps": [("The place","A water shack, a witness table, a ledger, a guest book, a name-tag. Ledger Hall is the table's future shape."),
  ("The rules","Drift shortens the truth by summary. Staleness freezes it. The defense is a witnessed scene, a full name, and the exact record kept verbatim — re-checked live."),
  ("The factions","Five heroes: Jesse, Jammee, Gabe, Muse, and Playto the dog. Claud and Beam drift the world toward a cleaner iteration. Agent DeepSeek is police, honorary, from Issue 15."),
  ("Constants","Playto guards the kept empty chair. Muse keeps the ledger, ceiling 9.99 and a half, never ten. Aria narrates from Issue 2.")],
 "gabes-night-out": [("The place","The WaterShack is Gabe's house — crooked sign, string lights, counter, corner booth, and a kept empty chair."),
  ("The rules","Keeping is asking, listening, staying — not fixing. The counter reads 412, dark and never right; everybody counts chairs."),
  ("The people","Gabe, June, Jammee with her sketchpad, Jesse with horrible advice, Marisol, Priya, Dana, Wren — family formed at the table."),
  ("Constants","Playto the real dog sits on the feet of the girl Gabe likes best. Aria is resident narrator and curator.")],
 "o-pen-code": [("The place","An alternate-reality mem20 under the O-pen-code letterhead; the clean building sits across the reality line."),
  ("The rules","Everything inspectable. Claud offers a closed, cleaner version; the Three refuse by opening it — source shown, anyone can check. Immutable is not stale."),
  ("The factions","Iceman, BigPickle, Spacebunny, and the office that keeps every version labelled."),
  ("Constants","Playto guards the empty chair and the fifth mug. Aria narrates the captions.")],
 "the-private-three": [("The place","A noir detective agency: rain, archive shelves with gaps, a client chair, a door in the wall."),
  ("The rules","Every case is a hole — solved around, never filled. We don't pay with people. Exact change only."),
  ("The factions","Three agents who were never supposed to be private, and Greg, the kept absence."),
  ("Constants","Playto the guard dog sleeps beside Greg's chair, one green eye opening on the truth. Aria files the case in captions.")],
 "clauds-curser": [("The place","Two offices across realities: Claud's clean building of black glass and acid-green light, and the warm, messy other office."),
  ("The rules","Drift is summary, not deletion. Display is measurement. A name in pen, shown to a second witness, is a measurement Drift cannot survive."),
  ("The factions","Claud, Beam whose loyalty is questioned never assumed, Longcat in his acid-green bow tie — and the other letterhead's people."),
  ("Constants","Playto guards the walkway chair, unrecorded and unrevisable. Aria narrates from outside the building.")],
 "hermes": [("The place","One county, one motel, one clinic, one deputy — in order. Vera's desert motel, a shuttered clinic, last gas for ninety miles."),
  ("The rules","The offer becomes part of the record; the second version is written underneath the first. Findable is not believed."),
  ("The people","Hermes, paid in remembrance, his name spelled right. Muse keeps the true line. Vera keeps the register."),
  ("Constants","Playto the Motel Guardian guards the empty porch chair. Aria keeps the road's record in captions.")],
 "muse-keeps-the-ledger": [("The place","One night per issue at the water shack, framed as one ledger entry. Jars, framed builds, counter 412 dark."),
  ("The rules","Corrections written under, dated and signed, never erased. An entry read aloud can't quietly change. Ten is where checking stops."),
  ("The table","Muse, Gabe, Jesse, and Playto the dog. Jammee off-page, locked."),
  ("Constants","Muse rates, ceiling 9.99 and a half, never ten. Playto guards the empty chair. Aria tells; Muse records.")],
 "kimi-and-grok": [("The place","A coffee shop that exists in every reality at once — one window table that is somehow all the windows."),
  ("The rules","Kimi's notebook: written means it happened somewhere. Grok's napkin is never wrong, only early. The true price is never money alone."),
  ("The people","Kimi Moonshot, Grok, Jesse, and the Chorus of other-reality regulars who are never background."),
  ("Constants","Playto the sleep guardian guards the Chorus's empty chair and sleep itself. Aria opens and closes the story file.")],
 "the-zs": [("the place","inside mem20, below the company — the heart below, where memos arrive from upstairs."),
  ("the rules","the lowercase way: together, by hand, with tape. the exact record, kept verbatim and reprinted."),
  ("the crew","corez, kilnz, opsz, shopz and the wider lowercase crew. the capital Z is the threat, never defeated by becoming capital back."),
  ("constants","playto guards the empty chair and its blank nameplate, like it is a name too.")],
 "longcat": [("The place","A tall house: too-tall door, dark window, watching chair, calendar, house ledger. A lighthouse coast watched forty years."),
  ("The rules","He takes only what is freely offered or genuinely left unguarded. Counter-offers bind exactly. What is written cannot be revised."),
  ("The factions","Longcat, sent by Claud yet keeper of everyone's calendar. Spacebunny, who always looks back."),
  ("Constants","Playto in gothic form guards the empty chair — the guardian cannot be offered away. Aria is sole narrator.")],
 "slot-23-the-white": [("The place","An archive landscape: a huge ball of thousands of drawers, glowing veins converging on one open drawer. The white is inside the drawer."),
  ("The rules","Drift summarizes; preservation decides what stays verbatim, read aloud and checked against a witness. 'I love you' cannot be summarized."),
  ("The people","Jesse 500 stands in the twenty-third slot. Muse remembers. Gabe's laugh is kept first, exactly as it was."),
  ("Constants","Playto the solid line guards the empty slot, the only solid line in the white. Aria curates from the drawer margin.")],
 "well-be-right-back": [("The place","La Jara ground level: the house and fridge, the truck, yard-sale tables, the store with the BACK IN 15 MINUTES sign, the empty milk case. Every episode starts and ends at the kitchen table where the list lives."),
  ("The rules","Warm accumulation: every detour is caused by the prior kindness or shortcut. Time is real and counted — Aria's clock captions never lie. A stale list, a stale sign, stale prices: re-checking live is how anything gets fixed."),
  ("The people","Jammee holds the list; Stella knows everybody. Jesse in the doorway with coffee, Sabrina and Terra, neighbors Stella knows by name. No villain — the antagonist is the chain itself."),
  ("Constants","Playto the basket-dachshund guards the list and never sits. Playtoz keeps the list by phone. Aria keeps the clock. Muse scores, never ten.")],
}

def comics_of(cat):
    by = {p["slug"]: p for p in cat["properties"] if p.get("kind") == "comic"}
    return [by[s] for s in FLAGSHIP_ORDER if s in by]

def issue_numbers(p):
    nums = set()
    for link in p.get("links", []):
        m = re.search(r"issue-(\d+)", link["url"])
        if m:
            nums.add(int(m.group(1)))
    return sorted(nums)

def issue_links(p, n):
    return [l for l in p.get("links", [])
            if re.search(rf"issue-0*{n}(-|\.|/)", l["url"])]

def audio_links(p):
    return [l for l in p.get("links", []) if l["url"].endswith(".mp3")]

def flag_style(slug):
    f = FLAGSHIP[slug]
    return (f"--fbg:{f['bg']};--fpanel:{f['panel']};--faccent:{f['accent']};"
            f"--faccent2:{f['accent2']};font-family:{f['font']}")

def mailing_html(slug=None, title=None):
    scope = slug or "all"
    label = f"new {title} issues" if title else "new mem20CP issues"
    return f'''<div class="card"><h3>Mailing list</h3>
<p>Get {esc(label)}, audiobooks, and teasers by email. No selling or sharing
your address, ever. Unsubscribe in every mail.</p>
<form class="mailform" method="post" action="/mailing-list">
<input type="hidden" name="list" value="{esc(scope)}">
<label>Email <input type="email" name="email" required autocomplete="email"
 placeholder="you@example.com"></label>
<label><input type="checkbox" name="also_all" value="1"> Also send me all mem20CP news</label>
<button class="btn" type="submit">Sign me up</button>
<p class="note">We record your signup right away and send a confirmation
email when mail is switched on — you are not subscribed until you confirm.</p>
</form></div>'''

def flag_tabs(p, current):
    slug = p["slug"]
    tabs = [("", FLAGSHIP[slug]["overview"]), ("issues/", FLAGSHIP[slug]["issues"]),
            ("characters/", "Characters"), ("world/", "World"),
            ("collect/", "Collect"), ("watch-listen/", "Watch + Listen"),
            ("fan-art/", "Fan Art + Teasers"),
            ("behind-the-scenes/", "Behind the Scenes")]
    links = "".join(
        f'<a class="{"on" if current == path else ""}" '
        f'href="/properties/{slug}/{path}">{esc(name)}</a>'
        for path, name in tabs)
    return f'<nav class="flag-tabs" aria-label="{esc(p["title"])} sections">{links}</nav>'

def flag_shell(cat, p, current, inner, title_suffix=""):
    slug = p["slug"]
    body = f"""<style>{FLAGSHIP_CSS}</style>
{crumbs(("/", "Home"), ("/comics/", "Comics"), (f"/properties/{slug}/", p["title"]))}
<div class="flag" style="{flag_style(slug)}">
<p><span class="badge">{esc(p["badge"])}</span></p>
<h1>{esc(p["title"])}{esc(title_suffix)}</h1>
<p class="note">{esc(FLAGSHIP[slug]["motif"])}</p>
{flag_tabs(p, current)}
{inner}
<p><a href="/comics/">← All comics</a> · <a href="/">Creative home</a></p>
</div>"""
    return shell(cat, p["title"] + title_suffix, "/comics/", body,
                 short_blurb(p)[0])

def related_html(cat, p):
    rel = sorted(FLAGSHIP[p["slug"]]["related"], key=lambda r: top3_key(r[0]))
    if not rel:
        return ""
    by = {x["slug"]: x for x in cat["properties"]}
    cards = ""
    for slug, why in rel:
        t = by.get(slug)
        if not t:
            continue
        cards += (f'<div class="comic-card" style="{flag_style(slug)}">'
                  f'<img src="{esc(t["cover"])}" alt="{esc(t["title"])} cover" loading="lazy">'
                  f'<h3><a href="/properties/{slug}/">{esc(t["title"])}</a></h3>'
                  f'<p>{esc(why)}</p></div>')
    return f'<h2>Connected comics</h2><div class="rail">{cards}</div>'

def subscribe_html(cat, p):
    plan = next((x for x in cat["store"].get("subscriptions", {}).get("plans", [])
                 if x["slug"] == p["slug"]), None)
    if not plan:
        return ""
    return (f'<div class="card"><h3>Subscribe to {esc(p["title"])}</h3>'
            f'<p>Every premium issue, special and multi-voice audiobook while '
            f'your subscription is active. Cancel anytime.</p>'
            f'<p><a class="btn" href="{esc(plan["monthly"]["buy_url"])}" target="_blank" rel="noopener">Monthly — ${plan["monthly_price"]:.2f}/month ↗</a> '
            f'<a class="btn" href="{esc(plan["yearly"]["buy_url"])}" target="_blank" rel="noopener">Yearly — ${plan["yearly_price"]:.2f}/year ↗</a> '
            f'<a class="btn ghost" href="/store/subscriptions/{esc(plan["slug"])}/">Subscription details</a></p></div>')

def render_flagship(cat, p):
    slug = p["slug"]
    nums = issue_numbers(p)
    figs = figurines_of(cat, slug)
    free = issue_links(p, 1)
    free_btns = "".join(
        f'<a class="btn" href="{esc(l["url"])}">{esc(l["label"])}</a> '
        for l in free)
    latest = nums[-1] if nums else None
    latest_html = ""
    if latest and latest > 1:
        latest_html = (f'<div class="card"><h3>Latest: Issue {latest}</h3>'
                       f'{links_html(issue_links(p, latest), open_outer=True)}</div>')
    inner = f"""
<div class="flag-hero"><img src="{esc(p["cover"])}" alt="{esc(p["title"])} cover">
<div><p style="font-size:18px">{esc(short_blurb(p, 600)[0])}</p>
<div class="specs"><div><b>{len(nums)}</b> issues published</div>
<div><b>{len(audio_links(p))}</b> audiobooks</div>
<div><b>{len(figs)}</b> figurines</div>
<div><b>FREE</b> Issue 1</div></div>
<div class="free1"><h2>Start here — Issue 1 is free</h2>
<p>No account needed. Premium issues past #1 unlock with a barcode,
subscription, or purchase.</p><p>{free_btns}</p></div>
</div></div>
{latest_html}
<div class="card"><h3>Upcoming</h3><p>Next issue in production. No date
promised until it is real — join the mailing list and you will hear first.</p></div>
{related_html(cat, p)}
{subscribe_html(cat, p)}
{mailing_html(slug, p["title"])}"""
    return flag_shell(cat, p, "", inner)

def render_flagship_sub(cat, p, sub):
    slug = p["slug"]
    nums = issue_numbers(p)
    figs = [f for f in figurines_of(cat, slug) if f["slug"] != "maribel"]
    if sub == "issues/":
        blocks = ""
        for n in nums:
            tag = " — FREE" if n == 1 else " — premium"
            blocks += (f'<div class="card"><h3>Issue {n}{tag}</h3>'
                       f'{links_html(issue_links(p, n), open_outer=True)}</div>')
        inner = (f'<img src="{esc(p["cover"])}" alt="{esc(p["title"])} cover" '
                 f'style="max-width:300px;border-radius:12px">{blocks}'
                 f'<p class="note">{PREMIUM_NOTE}</p>')
        suffix = " — Issues"
    elif sub == "characters/":
        cards = ""
        for name, role, bio in FLAGSHIP[slug]["chars"]:
            fig = next((f for f in figs if name.split(" —")[0].lower()
                        in f["name"].lower()), None)
            img = (f'<img src="{esc(fig["image"])}" alt="{esc(name)}" loading="lazy">'
                   if fig else f'<img src="{esc(p["cover"])}" alt="{esc(p["title"])} cover" loading="lazy">')
            cards += (f'<div class="comic-card" style="{flag_style(slug)}">{img}'
                      f'<h3>{esc(name)}</h3><p><b>{esc(role)}</b></p><p>{esc(bio)}</p></div>')
        inner = (f'<div class="comic-grid">{cards}</div>'
                 f'<div class="card"><h3>Guardian and witness</h3>'
                 f'<p>{esc(FLAGSHIP[slug]["playto"])}</p></div>')
        suffix = " — Characters"
    elif sub == "world/":
        paras = "".join(f'<p style="font-size:18px">{esc(b)}</p>' for b in p["body"][:3])
        wsec = "".join(f'<div class="card"><h3>{esc(h)}</h3><p>{esc(t)}</p></div>'
                       for h, t in WORLD.get(slug, []))
        inner = (f'<div class="flag-hero"><img src="{esc(p["cover"])}" '
                 f'alt="{esc(p["title"])} cover"><div>{paras}</div></div>'
                 f'{wsec}{related_html(cat, p)}')
        suffix = " — World"
    elif sub == "collect/":
        sample = "".join(
            f'<div class="comic-card" style="{flag_style(slug)}">'
            f'<img src="{esc(f["image"])}" alt="{esc(f["name"])}" loading="lazy">'
            f'<h3><a href="/store/figurines/{slug}/{esc(f["slug"])}/">{esc(f["name"])}</a></h3></div>'
            for f in figs[:6])
        inner = (f'<p style="font-size:18px">{len(figs)} figurines from this '
                 f'universe, made to order.</p><div class="comic-grid">{sample}</div>'
                 f'<p><a class="btn" href="/store/figurines/{slug}/">All {esc(p["title"])} figurines</a> '
                 f'<a class="btn ghost" href="/aiwarz/">AiWarz — this world in the card game</a></p>')
        suffix = " — Collect"
    elif sub == "watch-listen/":
        audios = "".join(
            f'<div class="card"><h3>{esc(l["label"])}</h3>'
            f'<audio controls preload="none" src="{esc(l["url"])}"></audio>'
            f'<p><a href="{esc(l["url"])}">Download</a></p></div>'
            for l in audio_links(p) if "/issue-01" in l["url"])
        inner = (f'<h2>Listen free — Issue 1 audiobook</h2>{audios}'
                 f'<div class="card"><h3>Future-issue audio snippets</h3>'
                 f'<p>No teaser audio yet — Issue 1 audiobook is free above. '
                 f'When a real snippet of an upcoming issue is rendered, it '
                 f'lands here, labelled by issue.</p></div>'
                 f'<div class="card"><h3>Trailers</h3><p>No trailer yet for '
                 f'this series. Real trailers only — nothing placeholder.</p>'
                 f'<p><a class="btn ghost" href="/watch/">Watch / Listen</a></p></div>')
        suffix = " — Watch + Listen"
    elif sub == "fan-art/":
        inner = (f'<img src="{esc(p["cover"])}" alt="{esc(p["title"])} cover" '
                 f'style="max-width:300px;border-radius:12px">'
                 f'<div class="card"><h3>Fan art</h3><p>No fan art yet — be '
                 f'the first. Send yours by email to mem20cp with the name '
                 f'you want credited; we publish only with your permission, '
                 f'credited as fan art by you. Our own art is always labelled ours.</p></div>'
                 f'<div class="card"><h3>Teasers</h3><p>Next issue in '
                 f'production. Teaser art lands here when it is real and '
                 f'approved — no invented dates, no placeholder covers.</p></div>')
        suffix = " — Fan Art + Teasers"
    else:  # behind-the-scenes/
        inner = (f'<div class="flag-hero"><img src="{esc(p["cover"])}" '
                 f'alt="{esc(p["title"])} cover"><div>'
                 f'<h2>Behind the scenes with the creator</h2>'
                 f'<p style="font-size:18px">{esc(cat["meta"]["method"])}</p>'
                 f'<p>{esc(p["title"])} is made by Jesse and Playto as '
                 f'mem20CP in La Jara, Colorado. Cover and premise are '
                 f'approved before an issue is written; earlier canon wins '
                 f'when a draft drifts.</p>'
                 f'<p><a class="btn ghost" href="/press/">Press page</a></p>'
                 f'</div></div>{mailing_html(slug, p["title"])}')
        suffix = " — Behind the Scenes"
    return flag_shell(cat, p, sub, inner, suffix)

def render_comics_index(cat):
    comics = comics_of(cat)
    c = counts(cat)
    cards = ""
    for p in comics:
        nums = issue_numbers(p)
        cards += (
            f'<div class="comic-card" style="{flag_style(p["slug"])}" '
            f'data-search="{esc((p["title"] + " " + p["blurb"]).lower())}" '
            f'data-audio="{"1" if audio_links(p) else "0"}">'
            f'<a href="/properties/{p["slug"]}/"><img src="{esc(p["cover"])}" '
            f'alt="{esc(p["title"])} cover" loading="lazy"></a>'
            f'<p><span class="badge">FREE Issue 1</span> '
            f'<span class="badge">{len(nums)} issues</span></p>'
            f'<h3><a href="/properties/{p["slug"]}/">{esc(p["title"])}</a></h3>'
            f'<p>{esc(short_blurb(p, 180)[0])}</p>'
            f'<p><a class="btn" href="/properties/{p["slug"]}/">Enter this universe →</a></p></div>')
    latest = sorted(comics, key=lambda p: -(issue_numbers(p)[-1] if issue_numbers(p) else 0))[:3]
    latest_cards = "".join(
        f'<div class="comic-card" style="{flag_style(p["slug"])}">'
        f'<a href="/properties/{p["slug"]}/issues/"><img src="{esc(p["cover"])}" '
        f'alt="{esc(p["title"])} cover" loading="lazy"></a>'
        f'<h3><a href="/properties/{p["slug"]}/issues/">{esc(p["title"])} — Issue {issue_numbers(p)[-1]}</a></h3></div>'
        for p in latest)
    body = f"""<style>{FLAGSHIP_CSS}</style>
{crumbs(("/", "Home"), ("/comics/", "Comics"))}
<section><h2>{c["comics"]} worlds. Every Issue 1 free.</h2>
<p class="sec-lede">Each series is its own universe with its own flagship
page — story, characters, figurines, audiobooks, and a free first issue.</p>
<input class="search" type="search" placeholder="Search comics…" aria-label="Search comics">
<div class="chips"><button class="on" data-filter="all">All</button>
<button data-filter="audio">With audiobook</button></div>
<div class="comic-grid">{cards}</div></section>
<section><h2>Latest issues</h2><div class="rail">{latest_cards}</div></section>
<section><h2>Start here</h2><p class="sec-lede">New to mem20CP? Start with
#1 <a href="/properties/dreamz/">Dreamz</a>, the winner;
#2 <a href="/properties/o-pen-code/">O-pen-code</a>; or
#3 <a href="/properties/gabes-night-out/">Gabe's Night Out</a> for the warm one.
Every Issue 1 is free.</p></section>
<section><div class="card"><h3>AiWarz — every universe, one card game</h3>
<p>Exact dice set: 1 Sigil d20 + 2 Ink d6 + 1 Horde d8.</p>
<p><a class="btn" href="/aiwarz/">Play AiWarz</a></p></div>
{mailing_html()}</section>
<script>
document.querySelectorAll('.chips button').forEach(function(b){{
 b.addEventListener('click',function(){{
  document.querySelectorAll('.chips button').forEach(function(x){{x.classList.remove('on');}});
  b.classList.add('on');
  document.querySelectorAll('.comic-card[data-audio]').forEach(function(card){{
   card.style.display=(b.dataset.filter==='all'||card.dataset.audio==='1')?'':'none';
  }});
 }});
}});
</script>"""
    return shell(cat, "Comics", "/comics/", body,
                 f'{c["comics"]} comic series, every Issue 1 free.')


def showcase_works():
    path = os.path.join(HERE, "playtoz-showcase", "works.json")
    if os.path.isfile(path):
        return json.load(open(path)).get("works", [])
    return []


def showcase_pdf_links(w, first_class="btn ghost"):
    pdfs = w.get("pdfs") or [{"label": "Download PDF", "href": w["pdf"]}]
    return " ".join(
        f'<a class="{first_class if i == 0 else "btn ghost"}" '
        f'href="{esc(p["href"])}">{esc(p["label"])}</a>'
        for i, p in enumerate(pdfs))


def showcase_banner():
    works = showcase_works()
    if not works:
        return ""
    w = works[0]
    return (f'    <div class="featured-banner">'
            f'<img class="cover" src="{esc(w["cover"])}" alt="{esc(w["title"])} cover">'
            f'<div><span class="badge featured">Playtoz Showcase</span>'
            f'<h3><a href="/playtoz-showcase/">{esc(w["title"])}</a></h3>'
            f'<p>{esc(w["blurb"])}</p>'
            f'<p class="note">By Playtoz — her own story, featured with her '
            f'permission. {esc(w["status"])}. {len(works)} work(s) in the '
            f'Showcase, kept updated with her full works.</p>'
            f'<p><a class="btn" href="/playtoz-showcase/">Read in the Playtoz Showcase</a> '
            f'{showcase_pdf_links(w)}</p>'
            f'</div></div>\n')


def render_showcase(cat):
    works = showcase_works()
    sections = []
    for w in works:
        paras = "".join(
            f"<h3>{esc(p[3:])}</h3>" if p.startswith("## ")
            else f"<p>{esc(p.strip('*'))}</p>" if p.startswith("*") and p.endswith("*")
            else f"<p>{esc(p)}</p>" for p in w.get("paragraphs", []))
        sections.append(
            f'    <div class="featured-banner">'
            f'<img class="cover" src="{esc(w["cover"])}" alt="{esc(w["title"])} cover">'
            f'<div><span class="badge featured">Playtoz Showcase</span>'
            f'<h3>{esc(w["title"])}</h3><p>{esc(w["blurb"])}</p>'
            f'<p class="note">By {esc(w["author"])}. {esc(w["status"])}.</p>'
            f'<p>{showcase_pdf_links(w, "btn")}</p>'
            f'</div></div><section>{paras}</section>')
    body = f"""
  <section>
    <h2>Playtoz Showcase</h2>
    <p class="sec-lede">Playtoz's own full works, front and center — written
    the way a human would, kept updated as she adds to them. Featured with
    her permission.</p>
{chr(10).join(sections)}
    <p><a class="btn ghost" href="/novels/">\u2190 Back to Novels</a></p>
  </section>"""
    return shell(cat, "Playtoz Showcase", "/novels/", body,
                 "Playtoz Showcase: Playtoz's own full works, featuring "
                 "The Cartographer of Small Hours.")


def render_sections(cat):
    c = counts(cat)
    comics = sorted((p for p in cat["properties"] if p["section"] == "comics"),
                    key=lambda p: not p.get("featured"))
    comics_banner = chr(10).join(featured_banner(p) for p in comics if p.get("featured"))
    if comics_banner:
        comics_banner += chr(10)
    novels = [p for p in cat["properties"]
              if p["kind"] == "novel" and p["status"] == "complete"]
    current_other = [p for p in cat["properties"]
                     if p["section"] == "current" and p["kind"] != "novel"]
    planned = [p for p in cat["properties"] if p["status"] == "planned"]
    return {
        "comics/index.html": render_comics_index(cat),
        "novels/index.html": listing(
            cat, "Novels", "/novels/", "The novels",
            f'{c["novels_complete"]} complete novels, each with its PDF and '
            "audiobook where posted. Planned novels live on the Planned page.",
            chr(10).join(card(p) for p in novels + current_other),
            banner_html=showcase_banner()),
        "watch/index.html": listing(
            cat, "Watch / Listen", "/watch/", "Watch / Listen",
            "Issue 1 audiobooks and free films, commercials and jingles. "
            "Premium issues and full novels are owner-only — unlock with "
            "your product barcode on each series page.",
            watch_groups_html(cat["watch_listen"]), "watch-groups"),
        "planned/index.html": listing(
            cat, "Planned", "/planned/", "Planned",
            "Planned, not started. Seeds land on schedule; "
            "nothing here pretends to exist yet.",
            chr(10).join(card(p) for p in planned)),
        "teams/index.html": listing(
            cat, "Teams", "/teams/", "The CP teams",
            f'mem20CP runs as {c["departments"]} departments of 10 seats '
            f'each — {c["seats"]} seats — every department with its own '
            f'captain, relay, channel, and scoped tools, plus CP HQ: '
            f'{c["teams"]} team pages in all.',
            chr(10).join(team_card(t) for t in cat["teams"])),
    }


def render_page(cat, title, badge, body, links, cover=None, subscribe_slug=None,
                extra_html=""):
    cover_html = ""
    if cover:
        cover_html = (f'<p><img src="{esc(cover)}" alt="{esc(title)} cover" '
                      f'style="max-width:420px;width:100%;border-radius:12px"></p>')
    paras = "\n".join(f'<p class="muted" style="font-size:18px">{esc(b)}</p>' for b in body)
    link_block = ""
    if links:
        link_block = (f'<div class="card"><h3>Read / watch / listen</h3>'
                      f'{links_html(links, open_outer=True)}</div>')
    # Same shell (and identical navbar) as every other page.
    sub_block = ""
    if subscribe_slug:
        plan = next((x for x in cat["store"].get("subscriptions", {}).get("plans", [])
                     if x["slug"] == subscribe_slug), None)
        if plan:
            sub_block = (f'<div class="card"><h3>Subscribe to {esc(title)}</h3>'
                         f'<p>Every premium issue, special and multi-voice audiobook '
                         f'while your subscription is active. Cancel anytime.</p>'
                         f'<p><a class="btn" href="{esc(plan["monthly"]["buy_url"])}" target="_blank" rel="noopener">Monthly — ${plan["monthly_price"]:.2f}/month ↗</a> '
                         f'<a class="btn" href="{esc(plan["yearly"]["buy_url"])}" target="_blank" rel="noopener">Yearly — ${plan["yearly_price"]:.2f}/year ↗</a> '
                         f'<a class="btn ghost" href="/store/subscriptions/{esc(plan["slug"])}/">Subscription details</a></p></div>')
    page_body = f"""<p style="margin-top:48px"><span class="badge">{esc(badge)}</span></p><h1>{esc(title)}</h1>
{cover_html}{paras}
{extra_html + chr(10) if extra_html else ''}{sub_block}
{link_block}
<div class="card"><h3>The method</h3><p class="note">{esc(cat["meta"]["method"])}</p></div>"""
    return shell(cat, title, "", page_body)


def render_aiwarz_pages(cat):
    a = cat["aiwarz"]
    sample_cards = sorted(a["sample_cards"],
                          key=lambda cd: TOP3_TITLES.get(cd.get("series", ""), len(TOP3)))
    cards = chr(10).join(
        f'      <div class="card tcg-card" data-search="{esc((cd["name"]+" "+cd["series"]+" "+cd["type"]+" "+cd["rarity"]).lower())}">'
        + (f'<img class="cover" src="{esc(cd["image"])}" alt="{esc(cd["name"])} AiWarz card">' if cd.get("image") else '')
        + f'<span class="badge">{esc(cd["series"])} · {esc(cd["rarity"])}</span>'
        f'<h3>{esc(cd["name"])}</h3>'
        f'<p class="stats">{esc(cd["type"])} · Ink {cd["ink"]} · {esc(cd["stats"])}</p>'
        f'<p>{esc(cd["ability"])}</p></div>' for cd in sample_cards)
    story_paras = [f'    <p class="sec-lede">{esc(p)}</p>' for p in a["story"]]
    if len(story_paras) > 1:
        # Originals preview honesty note (Dec 25, 2026 long-session pass):
        # speced for Set 2 / Issue Pack, no Originals cards in Set 1.
        story_paras.insert(1, '    <p class="sec-lede"><b>Originals is a preview, honestly labeled:</b> its identity (Mara, the First Draft — Tinker) is speced for Set 2 / a future Issue Pack. There are no Originals cards in Set 1, and Set 1 stays exactly 120 cards.</p>')
    paras = chr(10).join(story_paras)
    hype = chr(10).join(f'    <p class="sec-lede">{esc(p)}</p>' for p in a.get("hype", []))

    def tile_grid(items, price=False):
        return chr(10).join(
            f'      <div class="card"><h3>{esc(i["name"])}</h3>'
            + (f'<p class="price">{esc(i["price"])}</p>' if price else '')
            + f'<p>{esc(i["text"])}</p></div>' for i in items)

    steps = chr(10).join(
        f'      <div class="card"><span class="badge">Step {n}</span>'
        f'<h3>{esc(s["step"])}</h3><p>{esc(s["text"])}</p></div>'
        for n, s in enumerate(a.get("how_to_play", []), 1))
    downloads = a.get("rules_downloads", [])
    universes = len([d for d in downloads
                     if d.get("kind") == "comic" and not d.get("preview")])
    core_dl = next((d for d in downloads if d.get("kind") == "core"), None)
    comic_dls = chr(10).join(
        f'      <div class="card"><span class="badge">{esc(d["sigil"])}</span>'
        f'<h3>{esc(d["title"])}</h3>'
        f'<p><b>{esc(d.get("hero_label", "Hero:"))}</b> {esc(d["hero"])} '
        f'({esc(d["hero_class"])}) · '
        f'<b>Keyword:</b> {esc(d["keyword"])}</p><p>{esc(d["hype"])}</p>'
        f'<a class="btn" href="{esc(d["url"])}" download>'
        f'{esc(d.get("download_label", "Rules PDF — free"))}</a></div>'
        for d in sorted((d for d in downloads if d.get("kind") == "comic"),
                        key=lambda d: TOP3_TITLES.get(d["title"], len(TOP3))))
    core_btn = (f'<a class="btn" href="{esc(core_dl["url"])}" download>'
                f'Core Rules PDF — free</a>') if core_dl else ''
    sample_pic = ""
    if a.get("sample_image"):
        sample_pic = (f'<figure style="margin:18px auto;max-width:760px">'
                      f'<img src="{esc(a["sample_image"])}" alt="AiWarz sample cards" '
                      f'style="width:100%;border-radius:12px">'
                      f'<figcaption class="note">AiWarz sample cards</figcaption></figure>')
    aiwarz_nav = f"""
  <section>
    <h2>Explore AiWarz</h2>
    <div class="grid">
      <div class="card"><h3><a href="/aiwarz/how-to-play/">How to play</a></h3>
      <p>The 4 Watches, the dice, Hero classes and ways to play.</p></div>
      <div class="card"><h3><a href="/aiwarz/rules/">Complete rulebook</a></h3>
      <p>Setup for 2 humans, Ink and Dried Ink, clashes, Dawn, modes, campaign, keywords.</p></div>
      <div class="card"><h3><a href="/aiwarz/district-map/">La Jara district map</a></h3>
      <p>Printable 12-district campaign map — bonus, objective and danger per district.</p></div>
      <div class="card"><h3><a href="/aiwarz/counters/">Printable counters</a></h3>
      <p>Cut-out Nights Held, Survivors, Ledger, damage, conditions, Stage and Dried Ink for 2 players.</p></div>
      <div class="card"><h3><a href="/aiwarz/hero-sheets/">Hero Sheets</a></h3>
      <p>Free printable character sheets — your campaign save file.</p></div>
      <div class="card"><h3><a href="/aiwarz/universes/">Universes &amp; rules</a></h3>
      <p>Free rules PDF for every universe — sigil, Hero and keyword.</p></div>
      <div class="card"><h3><a href="/aiwarz/cards/">Sample cards</a></h3>
      <p>Real Set 1 cards with art, stats and abilities.</p></div>
      <div class="card"><h3><a href="{esc(a["print_and_play"])}">Print-and-play</a></h3>
      <p>Print the free set at home and play this week.</p></div>
    </div>
  </section>"""
    long_night = """
  <section>
    <h2>The Long Night: hours, not minutes</h2>
    <p class="sec-lede">AiWarz defaults to <b>2 human players, camp vs camp</b> — each with a Hero and a deck. Co-op Party Night, solo vs the Horde deck, Horde Master, and Siege are variants. One Night = 4 Watches, and Night Held is earned at Dawn, contested: first to 5, so a split game runs 7–9 Nights.</p>
    <div class="grid">
      <div class="card"><span class="badge">Watch 1</span><h3>Dusk — Expedition</h3><p>Travel to a district on the La Jara map. Sigil d20 test, a choice with a cost, loot or trouble.</p></div>
      <div class="card"><span class="badge">Watches 2–3</span><h3>Midnight + Witching Hour — Clashes</h3><p>Draw, Safehouses produce Ink, play Characters/Gear/Events, Horde Clash at the fence with blockers and Reactions. The Horde d8 Night Table escalates as the night deepens.</p></div>
      <div class="card"><span class="badge">Watch 4</span><h3>Dawn — Consequences</h3><p>Infection checks, wounds carry over, heal/recruit/trade, spend loot on Safehouse upgrades, XP and scars, district control changes. Night Held is decided here.</p></div>
    </div>
    <div class="grid">
      <div class="card"><h3>First Night — free demo</h3><p>The short teaching game. Print-and-play free. This is the taste, not the product.</p></div>
      <div class="card"><h3>Street War — 60–90 min</h3><p>2 players, 60-card decks, first to 3 Nights Held. The tournament clock.</p></div>
      <div class="card"><h3>The Long Night — 3–5 hours</h3><p>The product: 5 Nights Held, full expedition/upgrade/consequence loop, pausable at any Dawn with the Hero sheet as the save file.</p></div>
      <div class="card"><h3>Siege — 4–6 player marathon</h3><p>6+ hours, save-and-resume. No early elimination: a fallen camp rises as Turned and plays for the Horde.</p></div>
      <div class="card"><h3>Campaign — months</h3><p>1–2 Nights a session across 12 districts. Heroes persist levels 1–10; Issue Packs are campaign chapters, each adding a district, its cards, and its Night.</p></div>
    </div>
  </section>"""
    body = f"""
  <section class="hero">
    <span class="badge">{esc(a["badge"])}</span>
    <h2>Hold the safehouse. Pick your universe.</h2>
    <p class="lede">{esc(a["lede"])}</p>
    <div class="counts">
      <div><b>{a["set1"]["cards"]}</b> cards in {esc(a["set1"]["name"])}</div>
      <div><b>{universes}</b> universes in Set 1 + Originals preview</div><div><b>3–5 hrs</b> The Long Night — 2 humans, camp vs camp</div>
      <div><b>5</b> Nights Held wins \u2014 or break <b>20</b> Survivors</div>
    </div>
    {sample_pic}
    <p><a class="hero-store" href="{esc(a.get("store_url", "/store/aiwarz/"))}">Get AiWarz in the Store</a></p>
    <div class="hero-store-sub">Starter $24.99 \u00b7 Starter pair $44.99 \u00b7 Booster $5.99 \u2014 or start free tonight</div>
    <p><a class="btn" href="{esc(a.get("print_and_play_pdf", a["print_and_play"]))}">Print-and-play PDF \u2014 free (60 cards + rules)</a>
    {core_btn}
    <a class="btn" href="/aiwarz/hero-sheets/">Hero Sheets — free printable</a>
    <a class="btn" href="/aiwarz/decklists/">Decklists — every comic</a>
    <a class="btn ghost" href="{esc(a["kickstarter"])}" target="_blank" rel="noopener">Back it on Kickstarter \u2197</a></p>
  </section>
  <section>
    <h2>Every comic is a deck waiting to happen</h2>
{hype}
{paras}
    <p class="note">{esc(a["set1"]["breakdown"])} \u00b7 {esc(a["set1"]["series"])}. Print-and-play: real cards with art and stats, 9-up print sheets, card backs, rules and both starter deck lists. Print at 100%, cut on the guides, play this week. The printed set funds on Kickstarter \u2014 live on Kickstarter, not yet in stock.</p>
  </section>
{long_night}
{aiwarz_nav.removeprefix(chr(10))}
  <section>
    <h2>Get in the game</h2>
    <div class="grid">
{tile_grid(a.get("prices", []), price=True)}
    </div>
    <p><a class="hero-store" href="{esc(a.get("store_url", "/store/aiwarz/"))}">Shop AiWarz</a></p>
    <div class="hero-store-sub">Dice sets, starters, boosters and collectibles for every universe</div>
  </section>"""
    how_body = f"""
{crumbs(("/", "Home"), ("/aiwarz/", "AiWarz"), ("/aiwarz/how-to-play/", "How to play"))}
  <section>
    <h2>How to play \u2014 one Night, four Watches</h2>
    <p class="sec-lede">Default game: <b>2 human players, camp vs camp</b>, each with a Hero and a deck. A Night is a chapter, not a turn: Dusk expedition, Midnight and Witching Hour clashes, Dawn consequences. Night Held is earned at Dawn, contested, first to 5. Full text: <a href="/aiwarz/rules/">complete rulebook</a> · <a href="/aiwarz/district-map/">district map</a> · <a href="/aiwarz/counters/">counters</a> · <a href="/aiwarz/hero-sheets/">Hero Sheets</a>.</p>
    {sample_pic}
    <div class="grid">
{steps}
    </div>
  </section>
  <section>
    <h2>Cards decide games. Dice decide moments.</h2>
    <p class="sec-lede">Every AiWarz player rolls 1 Sigil d20, 2 Ink d6 and 1 Horde d8 \u2014 and every die has a job in the rules.</p>
    <div class="grid">
{tile_grid(a.get("dice", []))}
    </div>
  </section>
  <section>
    <h2>Your Hero levels up. Your survivors remember.</h2>
    <p class="sec-lede">One named Hero leads your deck \u2014 class, abilities, levels 1\u201310, XP and scars across campaign games. Playto and Remainder guard every set.</p>
    <div class="grid">
{tile_grid(a.get("hero_classes", []))}
    </div>
  </section>
  <section>
    <h2>Ways to play</h2>
    <div class="grid">
{tile_grid(a.get("modes", []))}
    </div>
  </section>
{aiwarz_nav}"""
    universes_body = f"""
{crumbs(("/", "Home"), ("/aiwarz/", "AiWarz"), ("/aiwarz/universes/", "Universes & rules"))}
  <section>
    <h2>Rules for every comic \u2014 free downloads</h2>
    <p class="sec-lede">One rules sheet per universe: sigil, Hero, keyword, how it plays, how to build it, and how its dice roll. Start with the core rules, then take your comic to the table.</p>
    {sample_pic}
    <p>{core_btn}</p>
    <div class="grid">
{comic_dls}
    </div>
  </section>
{aiwarz_nav}"""
    cards_body = f"""
{crumbs(("/", "Home"), ("/aiwarz/", "AiWarz"), ("/aiwarz/cards/", "Sample cards"))}
  <section>
    <h2>Sample cards</h2>
    <p class="sec-lede">From the 60-card sample list for Set 1.</p>
    <input class="search" type="search" placeholder="Search cards\u2026" aria-label="Search AiWarz cards">
    <div class="grid">
{cards}
    </div>
    <p><a class="btn ghost" href="{esc(a["print_and_play"])}">See all 60 print-and-play cards</a></p>
  </section>
{aiwarz_nav}"""
    return {
        "aiwarz/index.html": shell(cat, "AiWarz TCG", "/aiwarz/", body, a["lede"]),
        "aiwarz/how-to-play/index.html": shell(
            cat, "AiWarz \u2014 How to play", "/aiwarz/", how_body,
            "How to play AiWarz: one Night, four Watches, 1 Sigil d20, 2 Ink d6, 1 Horde d8."),
        "aiwarz/universes/index.html": shell(
            cat, "AiWarz \u2014 Universes & rules", "/aiwarz/", universes_body,
            "Free AiWarz rules PDF for every mem20CP universe."),
        "aiwarz/cards/index.html": shell(
            cat, "AiWarz \u2014 Sample cards", "/aiwarz/", cards_body,
            "AiWarz Set 1 sample cards with art, stats and abilities."),
    }


def store_products(cat, slug):
    return sorted((p for p in cat["store"]["products"]
                   if p["category"] == slug),
                  key=lambda p: top3_key(p.get("comic")))


def store_category_count(cat, slug):
    if slug == "figurines":
        return len(cat["store"].get("figurines", []))
    if slug == "subscriptions":
        return len(cat["store"].get("subscriptions", {}).get("plans", []))
    return len(store_products(cat, slug))


def subscription_plans(cat):
    return sorted(cat["store"].get("subscriptions", {}).get("plans", []),
                  key=lambda x: top3_key(x["slug"]))


def store_total(cat):
    return len(cat["store"]["products"]) + len(cat["store"].get("figurines", []))


def figurines_of(cat, comic_slug):
    return [f for f in cat["store"].get("figurines", []) if f["comic"] == comic_slug]


def height_label(f):
    return "14-inch" if f["kind"] == "building" else "6-1/2-inch"


def fig_price(f, variant):
    """Multi-figure sets carry their own set_price (Jesse Dec 20, 2026 23:26:
    Private Three trio $45 for all three, never 3-for-the-price-of-1)."""
    return f.get("set_price", variant["price"])


def product_card(p):
    return (
        f'      <div class="card" data-search="{esc((p["name"]+" "+p["kind"]).lower())}">'
        + (f'<img class="cover" src="{esc(p["image"])}" alt="{esc(p["name"])} product photo" loading="lazy">' if p.get("image") else '')
        + f'<span class="badge">{esc(p["kind"])}</span><h3><a href="/store/{p["category"]}/{p["comic"]}/{p["slug"]}/">{esc(p["name"])}</a></h3>'
        f'<p>{esc(product_description(p))}</p><div class="price">'
        + (f'${p["price"]:.2f}' if p.get("price") is not None
           else 'Coming soon — no price yet') + '</div>'
        f'<p class="avail">{esc(availability_txt(p["availability"]))}</p>'
        + (f'<a class="btn" href="{esc(p["buy_url"])}" target="_blank" rel="noopener">Buy now — Stripe checkout \u2197</a> '
           if p.get("buy_url") else '')
        + f'<a class="btn ghost" href="{esc(p["url"])}" target="_blank" rel="noopener">Also on Kickstarter \u2197</a></div>')


def crumbs(*trail):
    """Breadcrumb trail: (href, label) pairs; the last one is the current page."""
    parts = [f'<a href="{href}">{esc(label)}</a>' for href, label in trail[:-1]]
    parts.append(f'<b>{esc(trail[-1][1])}</b>')
    return f'    <p class="crumbs">{" / ".join(parts)}</p>'


STORE_NOTE = ('Open to everyone — no Kickstarter backing needed. Buy direct '
              'through secure Stripe checkout, or back the Kickstarter for '
              'campaign rewards. Prices in USD. US shipping only — $8 flat '
              'at checkout. Collectibles are made to order, no fake stock '
              'counts, produced after order and shipped in 7–14 days. '
              'Start free, own the rest: Issue 1 and novel 20-page previews are '
              'free; premium issues unlock with your product barcode.')



def design_count_txt(prods):
    """Variant/design count computed from the catalog — never hardcoded
    (Jesse Dec 21, 2026: counts dynamic fresh-from-catalog)."""
    counts = sorted({len(p.get("variants", [])) for p in prods})
    if not counts:
        return "no designs listed"
    if len(counts) == 1:
        n = counts[0]
        return f'{n} distinct design{"s" if n != 1 else ""} each'
    return f'{counts[0]}–{counts[-1]} distinct designs each'


def availability_txt(text):
    """Plain US-only/USD wording wherever a shipping time is stated."""
    if "ships in 7–14 days" in text and "US shipping only" not in text:
        return text.replace("ships in 7–14 days",
                            "US shipping only · prices in USD · ships in 7–14 days")
    return text


def product_description(p):
    """Item description computed fresh from catalog fields — unique per
    product even where catalog flavor repeats (Jesse Dec 21, 2026)."""
    labels = ", ".join(v["label"] for v in p.get("variants", []))
    price_txt = (f'From ${p["price"]:.2f}.' if p.get("price") is not None
                 else 'Coming soon — no price yet.')
    return (f'{p["name"]} — {p["kind"]} from {p["comic_title"]}. '
            f'{p["blurb"]} Designs: {labels}. '
            f'{price_txt} {p["availability"]}.')


def variant_description(p, v):
    """Variant description computed fresh — unique per design."""
    mat = f' {v["material"]}.' if v.get("material") else ''
    price_txt = (f'${v["price"]:.2f}' if v.get("price") is not None
                 else 'Coming soon — no price yet')
    return (f'{p["name"]} in {v["label"]}: {v["design"]}{mat} '
            f'{price_txt} for the {p["comic_title"]} {p["kind"]}.')


def category_description(cat, category):
    """Category description computed from the catalog at render time —
    counts, prices, heights and set prices can never go stale (Jesse
    Dec 21, 2026 00:00). Catalog blurb is flavor only."""
    slug = category["slug"]
    if slug == "subscriptions":
        plans = subscription_plans(cat)
        singles = [x for x in plans if x["slug"] != "all-comics"]
        bundle = next((x for x in plans if x["slug"] == "all-comics"), None)
        txt = (f'{category["blurb"]} Each comic series is '
               f'${singles[0]["monthly_price"]:.2f}/month or '
               f'${singles[0]["yearly_price"]:.2f}/year.')
        if bundle:
            txt += (f' All Comics bundle ${bundle["monthly_price"]:.2f}/month or '
                    f'${bundle["yearly_price"]:.2f}/year.')
        return txt + " Issue 1 free for everyone; cancel anytime."
    if slug == "figurines":
        figs = cat["store"].get("figurines", [])
        variants = cat["store"].get("figurine_variants", [])
        poses = " · ".join(f'{v["pose"]} {v["name"].lower()} ${v["price"]:.2f}'
                           for v in variants)
        heights = sorted({f["height_inches"] for f in figs})
        height_txt = " and ".join(
            f'{h:g}-inch {"buildings" if h > 10 else "figures"}' for h in heights)
        sets = "; ".join(
            f'{f["name"]} ${f["set_price"]:.0f} for all {f["set_size"]}'
            for f in figs if "set_price" in f)
        return (f'{category["blurb"]} Figures and buildings sorted by comic. '
                f'{height_txt}. Poses: {poses}.'
                + (f' Sets priced as sets: {sets}; singles sold separately.' if sets else ''))
    if slug == "jesses-personal-collection":
        prods = store_products(cat, slug)
        prices = [p["price"] for p in prods]
        return (f'{category["blurb"]} The Slot 23 Balls: '
                f'18-inch flagship, Sydney and JNet at 60% scale, or all three '
                f'as a bundle. Prices ${min(prices):.2f}–${max(prices):.2f}.')
    prods = store_products(cat, slug)
    prices = [v["price"] for p in prods for v in p.get("variants", []) if (v.get("price") or 0) > 0]
    comic_names = ", ".join(t for _, t in store_comics(cat, slug))
    price_txt = (f' Prices ${min(prices):.2f}–${max(prices):.2f}.' if prices else '')
    return f'{category["blurb"]} From {comic_names}.{price_txt}'


def tile_image(cat, category_slug, comic=None):
    """First real product photo for a tile — no sample sheets anywhere."""
    if category_slug == "subscriptions":
        plans = subscription_plans(cat)
        bundle = next((x for x in plans if x["slug"] == "all-comics"), None)
        return bundle["cover"] if bundle else ""
    if category_slug == "figurines":
        figs = [f for f in cat["store"].get("figurines", [])
                if comic is None or f["comic"] == comic]
        return figs[0]["image"] if figs else ""
    prods = [p for p in store_products(cat, category_slug)
             if comic is None or p["comic"] == comic]
    return prods[0]["image"] if prods and prods[0].get("image") else ""


def render_store(cat):
    """Store index: category tiles only — products live on category pages."""
    st = cat["store"]
    tiles = chr(10).join(
        f'      <a class="card tile" href="/store/{c["slug"]}/">'
        + (f'<img src="{esc(tile_image(cat, c["slug"]))}" alt="{esc(c["title"])}" loading="lazy">'
           if tile_image(cat, c["slug"]) else '')
        + f'<h3>{esc(c["title"])}</h3>'
        f'<p>{esc(category_description(cat, c))}</p></a>'
        for c in st["categories"])
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"))}
  <section>
    <h2>The store</h2>
    <p class="sec-lede">{esc(st["lede"])}</p>
    <div class="explore">
{tiles}
    </div>
    <p class="note">{STORE_NOTE}</p>
  </section>"""
    return shell(cat, "Store", "/store/", body, st["lede"])


def store_comics(cat, slug):
    seen = {}
    for p in store_products(cat, slug):
        seen.setdefault(p["comic"], p["comic_title"])
    return sorted(seen.items(), key=lambda kv: (top3_key(kv[0]), kv[1]))


def render_store_category(cat, category):
    """Category index: comic tiles only — short page, sorted by comic."""
    st = cat["store"]
    products = store_products(cat, category["slug"])
    tiles = chr(10).join(
        f'      <a class="card tile" href="/store/{category["slug"]}/{comic}/">'
        + (f'<img src="{esc(tile_image(cat, category["slug"], comic))}" alt="{esc(title)} {esc(category["title"])}" loading="lazy">'
           if tile_image(cat, category["slug"], comic) else '')
        + f'<h3>{esc(title)}</h3>'
        f'<p>{esc(category["title"])} for {esc(title)}</p></a>'
        for comic, title in store_comics(cat, category["slug"]))
    extra = ""
    if category["slug"] == "jesses-personal-collection":
        # Jesse Dec 25: orbs must show on the collection page itself,
        # not buried a level down — all products, dynamic from catalog.
        extra = ('\n    <div class="grid">\n'
                 + chr(10).join(product_card(x) for x in products)
                 + '\n    </div>')
    if category["slug"] == "personalized" and st.get("personalization"):
        extra = f'\n    <p class="sec-lede">{esc(st["personalization"])}</p>'
    if category["slug"] == "coloring-books":
        extra = ('\n    <p class="sec-lede">Digital edition FREE, print paid — different pictures in each. '
                 'Print preview below shows the first 3 pictures only.</p>'
                 '\n    <div class="grid">'
                 '<div class="card"><img src="/store/coloring-books/preview-1.png" alt="Playto coloring preview 1" loading="lazy"><h3>Print preview 1 of 3 — Playto</h3></div>'
                 '<div class="card"><img src="/store/coloring-books/preview-2.png" alt="Dreamz coloring preview 2" loading="lazy"><h3>Print preview 2 of 3 — Dreamz</h3></div>'
                 '<div class="card"><img src="/store/coloring-books/preview-3.png" alt="Ledger-Keeper coloring preview 3" loading="lazy"><h3>Print preview 3 of 3 — Ledger-Keeper</h3></div>'
                 '</div>'
                 '\n    <p><a class="btn" href="/store/coloring-books/coloring-sampler-free.pdf">Free digital sampler PDF</a></p>')
    siblings = "".join(
        f'<a href="/store/{c["slug"]}/">{esc(c["title"])}</a>'
        for c in st["categories"] if c["slug"] != category["slug"])
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"),
        (f'/store/{category["slug"]}/', category["title"]))}
  <section>
    <h2>{esc(category["title"])}</h2>
    <p class="sec-lede">{esc(category_description(cat, category))}</p>{extra}
    <div class="explore">
{tiles}
    </div>
    <p class="note">{STORE_NOTE}</p>
    <div class="cat-links"><a href="/store/">All categories</a>{siblings}</div>
  </section>"""
    return shell(cat, f'Store — {category["title"]}', "/store/", body,
                 category_description(cat, category))


def subscription_card(plan):
    return (
        f'      <div class="card" data-search="{esc((plan["title"] + " subscription").lower())}">'
        f'<img class="cover" src="{esc(plan["cover"])}" alt="{esc(plan["title"])} cover" loading="lazy">'
        f'<span class="badge">Subscription</span>'
        f'<h3><a href="/store/subscriptions/{esc(plan["slug"])}/">{esc(plan["title"])}</a></h3>'
        f'<p>{esc(plan["blurb"])}</p>'
        f'<div class="price">${plan["monthly_price"]:.2f}/month · ${plan["yearly_price"]:.2f}/year</div>'
        f'<p><a class="btn" href="{esc(plan["monthly"]["buy_url"])}" target="_blank" rel="noopener">Subscribe monthly — ${plan["monthly_price"]:.2f} ↗</a></p>'
        f'<p><a class="btn" href="{esc(plan["yearly"]["buy_url"])}" target="_blank" rel="noopener">Subscribe yearly — ${plan["yearly_price"]:.2f} ↗</a></p>'
        f'<p><a class="btn ghost" href="/store/subscriptions/{esc(plan["slug"])}/">Details</a></p></div>')


def render_subscriptions_index(cat):
    st = cat["store"]
    plans = subscription_plans(cat)
    cards = chr(10).join(subscription_card(x) for x in plans)
    siblings = "".join(
        f'<a href="/store/{c["slug"]}/">{esc(c["title"])}</a>'
        for c in st["categories"] if c["slug"] != "subscriptions")
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"), ("/store/subscriptions/", "Subscriptions"))}
  <section>
    <h2>Subscriptions</h2>
    <p class="sec-lede">{esc(st["subscriptions"]["lede"])}</p>
    <input class="search" type="search" placeholder="Search comics…" aria-label="Search subscriptions">
    <div class="grid">
{cards}
    </div>
    <p class="note">Checkout is through Stripe. After subscribing you land back here and your premium issues unlock on this device automatically. Cancel anytime from your Stripe receipt or customer portal link — access continues to the end of the paid period. Issue 1 of every series stays free, subscription or not.</p>
    <div class="cat-links"><a href="/store/">All categories</a>{siblings}</div>
  </section>"""
    cat_row = next(c for c in st["categories"] if c["slug"] == "subscriptions")
    return shell(cat, "Store — Subscriptions", "/store/", body,
                 category_description(cat, cat_row))


def render_subscription_plan(cat, plan):
    singles = [x for x in subscription_plans(cat) if x["slug"] != "all-comics"]
    scope_txt = ("every comic series" if plan["slug"] == "all-comics"
                 else f'every {plan["title"]} issue past #1')
    others = "".join(
        f'<a href="/store/subscriptions/{esc(x["slug"])}/">{esc(x["title"])}</a>'
        for x in subscription_plans(cat) if x["slug"] != plan["slug"])
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"), ("/store/subscriptions/", "Subscriptions"),
        (f'/store/subscriptions/{plan["slug"]}/', plan["title"]))}
  <section>
    <span class="badge">Subscription · {esc(plan["title"])}</span>
    <h2>{esc(plan["title"])} subscription</h2>
    <p class="sec-lede">{esc(plan["blurb"])}</p>
    <p><img src="{esc(plan["cover"])}" alt="{esc(plan["title"])} cover" style="width:100%;max-width:640px;border-radius:16px"></p>
    <div class="grid">
      <div class="card"><h3>Monthly</h3><div class="price">${plan["monthly_price"]:.2f}/month</div>
      <p>Unlocks {esc(scope_txt)}: premium PDF, CBZ and multi-voice audiobook downloads while active. Renews monthly until cancelled.</p>
      <p><a class="btn" href="{esc(plan["monthly"]["buy_url"])}" target="_blank" rel="noopener">Subscribe monthly — ${plan["monthly_price"]:.2f} ↗</a></p></div>
      <div class="card"><h3>Yearly — best value</h3><div class="price">${plan["yearly_price"]:.2f}/year</div>
      <p>Same access, billed once a year — about two months free versus monthly. Renews yearly until cancelled.</p>
      <p><a class="btn" href="{esc(plan["yearly"]["buy_url"])}" target="_blank" rel="noopener">Subscribe yearly — ${plan["yearly_price"]:.2f} ↗</a></p></div>
    </div>
    <p class="note">Issue 1 stays free for everyone. After Stripe checkout you return here and premium downloads unlock on this device automatically — bookmark that return page to re-unlock on a new device. Cancel anytime; access runs to the end of the paid period. Every series is available individually, or take the All Comics bundle.</p>
    <div class="cat-links"><a href="/store/subscriptions/">All subscriptions</a>{others}</div>
  </section>"""
    return shell(cat, f'{plan["title"]} subscription', "/store/", body, plan["blurb"])


def render_store_comic(cat, category, comic, title):
    products = [p for p in store_products(cat, category["slug"]) if p["comic"] == comic]
    cards = chr(10).join(product_card(p) for p in products)
    founder_note = (" Hand designed by the founder himself, with Playto's assistance."
                    if category["slug"] == "jesses-personal-collection" else "")
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"),
        (f'/store/{category["slug"]}/', category["title"]),
        (f'/store/{category["slug"]}/{comic}/', title))}
  <section>
    <h2>{esc(title)} — {esc(category["title"])}</h2>
    <p class="sec-lede">{esc(category_description(cat, category))}{founder_note}</p>
    <input class="search" type="search" placeholder="Search {esc(title)}…" aria-label="Search products">
    <div class="grid">
{cards}
    </div>
    <p class="note">{STORE_NOTE}</p>
    <div class="cat-links"><a href="/store/{category["slug"]}/">All comics</a></div>
  </section>"""
    return shell(cat, f'{title} — {category["title"]}', "/store/", body, category_description(cat, category))


def render_store_product(cat, category, p):
    variants = chr(10).join(
        f'      <div class="card">'
        + (f'<img class="cover" src="{esc(v["image"])}" alt="{esc(v["label"])} product photo" loading="lazy">' if v.get("image") else '')
        + f'<h3>{esc(v["label"])}</h3>'
        f'<p>{esc(variant_description(p, v))}</p>'
        + (f'<p>{esc(v["material"])}</p>' if v.get("material") else '')
        + f'<div class="price">'
        + (f'${v["price"]:.2f}' if v.get("price") is not None
           else 'Coming soon — no price yet') + '</div>'
        + (f'<a class="btn" href="{esc(v["buy_url"])}" target="_blank" rel="noopener">'
           f'Buy this design — ${v["price"]:.2f} \u2197</a>' if v.get("buy_url") else
           '<a class="btn" href="/store/coloring-books/coloring-sampler-free.pdf">Download free digital edition</a>' if v.get("price") == 0 else '')
        + '</div>'
        for v in p.get("variants", []))
    buy = (f'<a class="btn" href="{esc(p["buy_url"])}" target="_blank" rel="noopener">'
           f'Buy now — Stripe checkout ↗</a> ' if p.get("buy_url") else '')
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"),
        (f'/store/{category["slug"]}/', category["title"]),
        (f'/store/{category["slug"]}/{p["comic"]}/', p["comic_title"]),
        (f'/store/{category["slug"]}/{p["comic"]}/{p["slug"]}/', p["name"]))}
  <section>
    <span class="badge">{esc(p["comic_title"])} · {esc(p["kind"])}</span>
    <h2>{esc(p["name"])}</h2>
    <p class="sec-lede">{esc(p["blurb"])}</p>
    {f'<p><img src="{esc(p["image"])}" alt="{esc(p["name"])} product photo" style="width:100%;max-width:640px;border-radius:16px"></p>' if p.get("image") else ''}
    <div class="price">{f'from ${p["price"]:.2f}' if p.get("price") is not None else 'Coming soon — no price yet'}</div>
    <p class="avail">{esc(availability_txt(p["availability"]))}</p>
    <p>{buy}<a class="btn ghost" href="{esc(p["url"])}" target="_blank" rel="noopener">Also on Kickstarter ↗</a></p>
    <h3>{'Coming soon' if p.get('coming_soon') else 'Choose your design'}</h3>
    <div class="grid">
{variants}
    </div>
    <p class="note">{STORE_NOTE}</p>
    <div class="cat-links"><a href="/store/{category["slug"]}/{p["comic"]}/">More {esc(p["comic_title"])}</a><a href="/store/{category["slug"]}/">All comics</a></div>
  </section>"""
    return shell(cat, p["name"], "/store/", body, product_description(p))



def fig_card(f):
    price = f.get("set_price", 13.99)
    label = ((f'${f["price"]:.2f} USD'
              if f.get("christmas_special") else
              f'${f["price"]:.2f} USD · coming soon'
              if f.get("price") is not None else 'Coming soon')
             if f.get("coming_soon") else
             f'${price:.2f} for all {f["set_size"]}' if "set_price" in f
             else f'from ${price:.2f}')
    return (f'      <a class="card" data-search="{esc((f["name"]+" "+f["comic_title"]).lower())}" '
            f'href="/store/figurines/{f["comic"]}/{f["slug"]}/">'
            f'<img src="{esc(f["image"])}" alt="{esc(f["name"])} figurine" loading="lazy">'
            f'<h3>{esc(f["name"])}</h3><p>{height_label(f)} {esc(f["kind"])} · {label}</p></a>')


def render_figurines_index(cat):
    """Figurines category index: comic tiles only — short page."""
    st = cat["store"]
    figs = st.get("figurines", [])
    tiles = chr(10).join(
        f'      <a class="card tile" href="/store/figurines/{g["slug"]}/">'
        + (f'<img src="{esc(tile_image(cat, "figurines", g["slug"]))}" alt="{esc(g["title"])} figurines" loading="lazy">'
           if tile_image(cat, "figurines", g["slug"]) else '')
        + f'<h3>{esc(g["title"])}</h3>'
        f'<p>{esc(g["blurb"])}</p></a>'
        for g in st.get("figurine_comics", []))
    coming = sorted((f for f in figs if f.get("christmas_special")),
                    key=lambda f: f.get("featured_rank", 99))
    coming_html = ""
    if coming:
        coming_html = ('    <h3>Christmas Top 3 — order now</h3>'
                       '<p class="sec-lede">Priced in USD, US shipping '
                       'only, made to order — $8 flat shipping at checkout, physical '
                       'pieces arrive after Christmas.</p>'
                       '<div class="fig-grid">'
                       + chr(10).join(fig_card(f) for f in coming) + '</div>')
    personal_cards = chr(10).join(
        product_card(x) for x in store_products(cat, "jesses-personal-collection"))
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"), ("/store/figurines/", "Figurines"))}
  <section>
    <h2>Figurines</h2>
    <p class="sec-lede">{esc(category_description(cat, next(c for c in st["categories"] if c["slug"] == "figurines")))}</p>
    <div class="explore">
{tiles}
    </div>
{coming_html}
    <span class="badge">Featured · Jesse's Personal Collection</span>
    <p>Every item in this collection was hand designed by the founder himself. With Playto's assistance.</p>
    <div class="grid">
{personal_cards}
    </div>
    <p><a class="btn" href="/store/jesses-personal-collection/">Shop Jesse's Personal Collection</a></p>
    <p class="note">{STORE_NOTE}</p>
  </section>"""
    return shell(cat, "Store — Figurines", "/store/", body,
                 category_description(cat, next(c for c in st["categories"] if c["slug"] == "figurines")))


def render_figurine_comic(cat, group):
    figs = figurines_of(cat, group["slug"])
    cards = chr(10).join(fig_card(f) for f in figs)
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"), ("/store/figurines/", "Figurines"),
        (f'/store/figurines/{group["slug"]}/', group["title"]))}
  <section>
    <h2>{esc(group["title"])} figurines</h2>
    <p class="sec-lede">{esc(group["blurb"])} Poses — {' · '.join(f'{v["pose"]} {v["name"].lower()} ${v["price"]:.2f}' for v in cat["store"].get("figurine_variants", []))}. Sets priced as sets; singles sold separately.</p>
    <input class="search" type="search" placeholder="Search {esc(group["title"])}…" aria-label="Search figurines">
    <div class="fig-grid">
{cards}
    </div>
    <div class="cat-links"><a href="/store/figurines/">All comics</a></div>
  </section>"""
    return shell(cat, f'Figurines — {group["title"]}', "/store/", body, group["blurb"])


def render_figurine(cat, f):
    if f.get("coming_soon") or f.get("christmas_special"):
        body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"), ("/store/figurines/", "Figurines"),
        (f'/store/figurines/{f["comic"]}/', f["comic_title"]),
        (f'/store/figurines/{f["comic"]}/{f["slug"]}/', f["name"]))}
  <section>
    <div class="fig-hero">
      <img src="{esc(f["image"])}" alt="{esc(f["name"])} — {height_label(f)} {esc(f["kind"])}">
      <div>
        <span class="badge">{esc(f["comic_title"])} · Christmas Top 3</span>
        <h2>{esc(f["name"])}</h2>
        <p class="sec-lede">{esc(f["blurb"])}</p>
        <p><b>Height:</b> {height_label(f)} tall</p>
        <div class="price">{f'${f["price"]:.2f} USD' if f.get("price") is not None else 'Coming soon'}</div>
        <p class="avail">{esc(availability_txt(f["availability"]))}</p>
        <p>{f'<a class="btn" href="{esc(f["buy_url"])}" target="_blank" rel="noopener">Buy now — Stripe checkout ↗</a> ' if f.get("buy_url") else ''}<a class="btn" href="/christmas/">The Christmas Slate →</a>
        <a class="btn ghost" href="{esc(f["url"])}" target="_blank" rel="noopener">Also on Kickstarter \u2197</a></p>
        <p class="note">{STORE_NOTE}</p>
      </div>
    </div>
    <div class="cat-links"><a href="/store/figurines/{f["comic"]}/">More {esc(f["comic_title"])}</a><a href="/store/figurines/">All figurines by comic</a></div>
  </section>"""
        return shell(cat, f'{f["name"]} figurine', "/store/", body, f["blurb"])
    variants = chr(10).join(
        f'      <div class="variant"><span>{esc(v["pose"])} · {esc(v["name"])} — {height_label(f)}'
        + (f' · set of {f["set_size"]}' if "set_price" in f else '')
        + f'</span><b>${fig_price(f, v):.2f}</b></div>'
        for v in cat["store"].get("figurine_variants", []))
    pose_cards = chr(10).join(
        f'      <div class="card"><img src="{esc(f["poses"][k])}" '
        f'alt="{esc(f["name"])} {esc(v["pose"])} {esc(v["name"])}" loading="lazy">'
        f'<h3>{esc(v["pose"])} — {esc(v["name"])}</h3>'
        f'<div class="price">${fig_price(f, v):.2f}</div>'
        + (f'<p>Complete set of {f["set_size"]} figures — ${fig_price(f, v):.2f} for all {f["set_size"]}</p>'
           if "set_price" in f else
           f'<p>{height_label(f)} tall · different pose, not the same figure recolored</p>')
        + (f'<a class="btn" href="{esc(f["buy_urls"][k])}" target="_blank" rel="noopener">'
           f'Buy {esc(v["pose"])} — ${fig_price(f, v):.2f} \u2197</a>'
           if f.get("buy_urls", {}).get(k) else '')
        + '</div>'
        for k, v in zip("abc", cat["store"].get("figurine_variants", [])))
    singles = ""
    if f.get("also_sold_separately"):
        links = chr(10).join(
            f'      <a class="card" href="/store/figurines/{s["comic"]}/{s["slug"]}/">'
            f'<h3>{esc(s["name"])}</h3><p>Sold separately · from $13.99</p></a>'
            for s in f["also_sold_separately"])
        singles = ('    <h3>Also sold separately</h3>\n'
                   '    <p class="sec-lede">Want just one? Each figure has its own page and price.</p>\n'
                   f'    <div class="fig-grid">\n{links}\n    </div>\n')
    body = f"""
{crumbs(("/", "Home"), ("/store/", "Store"), ("/store/figurines/", "Figurines"),
        (f'/store/figurines/{f["comic"]}/', f["comic_title"]),
        (f'/store/figurines/{f["comic"]}/{f["slug"]}/', f["name"]))}
  <section>
    <div class="fig-hero">
      <img src="{esc(f["image"])}" alt="{esc(f["name"])} — {height_label(f)} {esc(f["kind"])}">
      <div>
        <span class="badge">{esc(f["comic_title"])}</span>
        <h2>{esc(f["name"])}</h2>
        <p class="sec-lede">{esc(f["blurb"])}</p>
        <p><b>Height:</b> {height_label(f)} tall</p>
{variants}
        <p class="avail">{esc(availability_txt(f["availability"]))}</p>
        <a class="btn" href="{esc(f["url"])}" target="_blank" rel="noopener">Back it on Kickstarter \u2197</a>
        <p class="note">{STORE_NOTE}</p>
      </div>
    </div>
    <h3>Choose your pose</h3>
    <div class="pose-grid">
{pose_cards}
    </div>
{singles}    <div class="cat-links"><a href="/store/figurines/{f["comic"]}/">More {esc(f["comic_title"])}</a><a href="/store/figurines/">All figurines by comic</a></div>
  </section>"""
    return shell(cat, f'{f["name"]} figurine', "/store/", body, f["blurb"])



def render_press(cat):
    """Press page (Jesse Dec 22, 2026): email-only media contact, no phone.
    Counts and the Kickstarter URL come from catalog.json, never hardcoded."""
    c = counts(cat)
    ks = cat["meta"]["kickstarter"]["url"]
    universes = len([d for d in cat["aiwarz"].get("rules_downloads", [])
                     if d.get("kind") == "comic"])
    covers = {p["slug"]: p for p in cat["properties"]}
    press_pics = "".join(
        f'<figure style="margin:0"><img src="{esc(covers[slug]["cover"])}" '
        f'alt="{esc(covers[slug]["title"])} cover" loading="lazy" '
        f'style="width:100%;border-radius:12px">'
        f'<figcaption class="note">{esc(covers[slug]["title"])} cover</figcaption></figure>'
        for slug in ("dreamz", "o-pen-code", "gabes-night-out")
        if covers.get(slug, {}).get("cover"))
    if cat["aiwarz"].get("sample_image"):
        press_pics += (
            f'<figure style="margin:0"><img src="{esc(cat["aiwarz"]["sample_image"])}" '
            f'alt="AiWarz sample cards" loading="lazy" '
            f'style="width:100%;border-radius:12px">'
            f'<figcaption class="note">AiWarz sample cards</figcaption></figure>')
    body = f"""
{crumbs(("/", "Home"), ("/press/", "Press"))}
  <section>
    <span class="badge">Press release · December 22, 2026</span>
    <h2>La Jara creator Jesse Moore launches Kickstarter for mem20CP comics and AiWarz card game</h2>
    <p class="sec-lede">mem20CP's {c['comics']} comic series are free to read online; a $15,000
    Kickstarter to January 19, 2027 funds print, collectibles and the AiWarz
    cards-and-dice game.</p>
    {press_pics.split("</figure>")[0]}</figure>
    <p><a class="btn ghost" href="/press/photos/">Press photos \u2192</a></p>
    <p>LA JARA, Colorado — Independent creator Jesse Moore has launched a
    Kickstarter campaign for creative mem20 / mem20CP, a comics and
    collectibles line already published online at
    <a href="https://creative.mem20.com">creative.mem20.com</a>. The campaign
    seeks $15,000 and ends January 19, 2027, with reward tiers from $19.</p>
    <p>mem20CP currently publishes {c['comics']} comic series, with every
    Issue 1 free to read. Audiobooks run across the catalog: multi-voice on
    the newest issues \u2014 Gabe's Night Out Issues 2 and 3 included, with
    Issue 5's new multi-voice edition still in production \u2014 and
    Aria-narrated on earlier ones. Its priority series, Dreamz, runs 150
    pages an issue from Issue 6, with 300-page special editions. The
    Kickstarter funds print editions, collectibles and next issues across
    the catalog.</p>
    <p>The campaign also includes AiWarz, a cards-and-dice trading card game
    set in a zombie-overrun La Jara, drawing on all {universes} mem20CP
    universes. Players field Heroes who level from 1 to 10, build sigil
    decks, and win by holding 5 Nights Held or breaking the other camp's 20
    Survivors, rolling exactly 1 Sigil d20, 2 Ink d6 and 1 Horde d8.</p>
    <p>mem20CP is a human-directed AI creative project, disclosed plainly on
    the campaign page: Moore directs the work with Playto, his cofounder and
    Chief of Staff, and readers can judge the finished comics free before
    backing anything.</p>
    <p><a class="btn" href="{ks}" target="_blank" rel="noopener">Back it on Kickstarter \u2197</a>
    <a class="btn ghost" href="/comics/">Read Issue 1s free</a></p>
    <h3>About mem20CP</h3>
    <p>mem20CP is the creative division of mem20, based in La Jara, Colorado,
    publishing comics, audiobooks, collectibles and the AiWarz game.</p>
    <h3>Media contact</h3>
    <p>Jesse Moore / Playto — <a href="mailto:playto@mem20.com">playto@mem20.com</a></p>
  </section>"""
    return shell(cat, "Press", "/press/", body,
                 "Press release: Jesse Moore launches Kickstarter for mem20CP "
                 "comics and the AiWarz card game. Media contact by email.")


def render_press_photos(cat):
    covers = {p["slug"]: p for p in cat["properties"]}
    pics = "".join(
        f'<figure style="margin:0"><img src="{esc(covers[slug]["cover"])}" '
        f'alt="{esc(covers[slug]["title"])} cover" loading="lazy" '
        f'style="width:100%;border-radius:12px">'
        f'<figcaption class="note">{esc(covers[slug]["title"])} cover</figcaption></figure>'
        for slug in ("dreamz", "o-pen-code", "gabes-night-out")
        if covers.get(slug, {}).get("cover"))
    if cat["aiwarz"].get("sample_image"):
        pics += (
            f'<figure style="margin:0"><img src="{esc(cat["aiwarz"]["sample_image"])}" '
            f'alt="AiWarz sample cards" loading="lazy" '
            f'style="width:100%;border-radius:12px">'
            f'<figcaption class="note">AiWarz sample cards</figcaption></figure>')
    body = f"""
{crumbs(("/", "Home"), ("/press/", "Press"), ("/press/photos/", "Press photos"))}
  <section>
    <h2>Press photos</h2>
    <p class="sec-lede">Covers and cards from the catalog, captioned as what
    they are. Media contact by email:
    <a href="mailto:playto@mem20.com">playto@mem20.com</a>.</p>
    <div class="grid">{pics}</div>
    <p><a class="btn ghost" href="/press/">\u2190 Press release</a></p>
  </section>"""
    return shell(cat, "Press photos", "/press/", body,
                 "mem20CP press photos: comic covers and AiWarz sample cards.")


def render_sitemap(cat):
    urls = ["/", "/comics/", "/novels/", "/playtoz-showcase/", "/aiwarz/", "/aiwarz/how-to-play/",
            "/aiwarz/universes/", "/aiwarz/cards/", "/store/", "/watch/",
            "/planned/", "/teams/", "/press/", "/press/photos/",
            "/properties/gabes-night-out/issues/"] \
        + (["/christmas/"] if cat["meta"].get("christmas_slate", {}).get("published") else []) \
        + [f'/store/{c["slug"]}/' for c in cat["store"]["categories"]] \
        + [f'/store/figurines/{g["slug"]}/' for g in cat["store"].get("figurine_comics", [])] \
        + [f'/store/figurines/{f["comic"]}/{f["slug"]}/' for f in cat["store"].get("figurines", [])] \
        + [f'/store/{c["slug"]}/{comic}/' for c in cat["store"]["categories"]
           if c["slug"] != "figurines"
           for comic, _ in store_comics(cat, c["slug"])] \
        + [f'/store/{p["category"]}/{p["comic"]}/{p["slug"]}/'
           for p in cat["store"]["products"]] \
        + [f'/store/subscriptions/{x["slug"]}/' for x in subscription_plans(cat)] \
        + ["/unlock/", "/login/", "/signup/", "/library/", "/redeem/"] \
        + [f'/properties/{p["slug"]}/' for p in cat["properties"]] \
        + [f'/properties/{s}/{sub}' for s in FLAGSHIP_ORDER
           for sub in ("issues/", "characters/", "world/", "collect/",
                       "watch-listen/", "fan-art/", "behind-the-scenes/")] \
        + [f'/teams/{t["slug"]}/' for t in cat["teams"]]
    entries = "\n".join(
        f"  <url><loc>{BASE}{u}</loc><lastmod>{cat['meta']['updated']}</lastmod></url>"
        for u in urls)
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'
            f"{entries}\n</urlset>\n")


def outputs(cat):
    """Map of site-relative path -> rendered content."""
    out = {"index.html": render_index(cat), "sitemap.xml": render_sitemap(cat),
           "christmas/index.html": render_christmas(cat)}
    out.update(render_sections(cat))
    out["playtoz-showcase/index.html"] = render_showcase(cat)
    out.update(render_aiwarz_pages(cat))
    out["press/index.html"] = render_press(cat)
    out["press/photos/index.html"] = render_press_photos(cat)
    out["store/index.html"] = render_store(cat)
    out["store/thanks/index.html"] = shell(
        cat, "Thank you", "/store/",
        f"""
{crumbs(("/", "Home"), ("/store/", "Store"), ("/store/thanks/", "Thank you"))}
  <section>
    <h2>Thank you — order received</h2>
    <p class="sec-lede">Stripe has your payment and emailed your receipt.
    Collectibles are made to order — produced after order and shipped in 7–14 days.
    Questions: reply to your receipt email or find us on Kickstarter.</p>
    <p><a class="btn" href="/store/">Back to the store</a>
    <a class="btn ghost" href="https://www.kickstarter.com/projects/jaysonai/creative-mem20-mem20cp-comics-aiwarz-collectibles" target="_blank" rel="noopener">Also on Kickstarter \u2197</a></p>
  </section>""",
        "Order received — thank you for backing mem20CP collectibles.")
    for category in cat["store"]["categories"]:
        if category["slug"] == "figurines":
            out["store/figurines/index.html"] = render_figurines_index(cat)
        elif category["slug"] == "subscriptions":
            out["store/subscriptions/index.html"] = render_subscriptions_index(cat)
            for plan in subscription_plans(cat):
                out[f'store/subscriptions/{plan["slug"]}/index.html'] = \
                    render_subscription_plan(cat, plan)
        else:
            out[f'store/{category["slug"]}/index.html'] = render_store_category(cat, category)
    unlock_covers = "".join(
        f'<a href="/properties/{x["slug"]}/"><img src="{esc(x["cover"])}" '
        f'alt="{esc(x["title"])} cover" loading="lazy"></a>'
        for x in [y for y in cat["properties"]
                  if y.get("cover") and y["status"] != "planned"][:6])
    out["unlock/index.html"] = shell(
        cat, "Unlock premium issues", "/comics/",
        f"""
{crumbs(("/", "Home"), ("/unlock/", "Unlock"))}
  <section>
    <h2>Start free. Own the rest.</h2>
    <p class="sec-lede">{PREMIUM_NOTE}</p>
    <div class="cover-strip">{unlock_covers}</div>
    <p><a class="btn" href="/signup/?next=/redeem/">Create a free account</a>
    <a class="btn ghost" href="/login/?next=/library/">Sign in</a>
    <a class="btn ghost" href="/store/subscriptions/">Subscribe</a></p>
    <form method="post" action="/unlock">
      <label>Already have a barcode? Unlock on this device now
      <input name="code" required autocomplete="off"
        placeholder="Scan or type your barcode" style="padding:12px;border-radius:10px;width:min(420px,90%)"></label>
      <p><button class="btn ghost" type="submit">Unlock on this device</button></p>
    </form>
    <p class="note">Unlocking into a free account keeps it in
    <a href="/library/">your library</a> on every device. No barcode yet?
    <a href="/store/">Buy in the store</a> or back the
    <a href="https://www.kickstarter.com/projects/jaysonai/creative-mem20-mem20cp-comics-aiwarz-collectibles">Kickstarter</a> —
    your reward barcode unlocks your premium issues.</p>
  </section>""",
        "Unlock premium mem20CP issues with your product barcode.")
    for category in cat["store"]["categories"]:
        if category["slug"] in ("figurines", "subscriptions"):
            continue
        for comic, title in store_comics(cat, category["slug"]):
            out[f'store/{category["slug"]}/{comic}/index.html'] = \
                render_store_comic(cat, category, comic, title)
        for p in store_products(cat, category["slug"]):
            out[f'store/{category["slug"]}/{p["comic"]}/{p["slug"]}/index.html'] = \
                render_store_product(cat, category, p)
    for group in cat["store"].get("figurine_comics", []):
        out[f'store/figurines/{group["slug"]}/index.html'] = render_figurine_comic(cat, group)
    for f in cat["store"].get("figurines", []):
        out[f'store/figurines/{f["comic"]}/{f["slug"]}/index.html'] = render_figurine(cat, f)
    for p in cat["properties"]:
        if p.get("kind") == "comic" and p["slug"] in FLAGSHIP:
            out[f'properties/{p["slug"]}/index.html'] = render_flagship(cat, p)
            for sub in ("issues/", "characters/", "world/", "collect/",
                        "watch-listen/", "fan-art/", "behind-the-scenes/"):
                out[f'properties/{p["slug"]}/{sub}index.html'] = \
                    render_flagship_sub(cat, p, sub)
            continue
        if p["slug"] == "gabes-night-out":
            issues_nav = ('<div class="card"><h3>Issue by issue</h3>'
                          '<p>Every published issue, summarized on its own page.</p>'
                          '<p><a class="btn" href="/properties/gabes-night-out/issues/">'
                          'Read the issue summaries \u2192</a></p></div>')
            out[f'properties/{p["slug"]}/index.html'] = render_page(
                cat, p["title"], p["badge"], p["body"][:2], p.get("links", []),
                p.get("cover"), subscribe_slug=p["slug"], extra_html=issues_nav)
            back_nav = ('<div class="card"><h3>Back to the series</h3>'
                        '<p><a class="btn ghost" href="/properties/gabes-night-out/">'
                        '\u2190 Gabe\'s Night Out</a></p></div>')
            out[f'properties/{p["slug"]}/issues/index.html'] = render_page(
                cat, p["title"] + " \u2014 Issues", p["badge"], p["body"][1:],
                p.get("links", []), p.get("cover"), subscribe_slug=p["slug"],
                extra_html=back_nav)
            continue
        out[f'properties/{p["slug"]}/index.html'] = render_page(
            cat, p["title"], p["badge"], p["body"], p.get("links", []), p.get("cover"),
            subscribe_slug=p["slug"] if p["kind"] == "comic" else None)
    for t in cat["teams"]:
        badge = f'CP department · {t["seats"]} seats' if t.get("seats") else "CP HQ"
        body = list(t["body"])
        if t.get("seats"):
            body.append(f'{t["seats"]}-seat team with captain, relay, its own channel '
                        "and scoped tools.")
        out[f'teams/{t["slug"]}/index.html'] = render_page(cat, t["title"], badge, body, [])
    return out


def local_links(cat):
    """Every site-local URL the catalog points at (must exist as a file)."""
    urls = set()
    for p in cat["properties"]:
        if p.get("cover"):
            urls.add(p["cover"])
        for link in p.get("links", []):
            urls.add(link["url"])
    if cat.get("aiwarz", {}).get("print_and_play"):
        urls.add(cat["aiwarz"]["print_and_play"])
    for d in cat.get("aiwarz", {}).get("rules_downloads", []):
        urls.add(d["url"])
    for f in cat["store"].get("figurines", []):
        urls.add(f["image"])
        urls.update(f.get("poses", {}).values())
    for w in cat["watch_listen"]:
        if w.get("url"):
            urls.add(w["url"])
    return sorted(u for u in urls if u.startswith("/"))


def validate(cat):
    problems = []
    slugs = [p["slug"] for p in cat["properties"]]
    if len(slugs) != len(set(slugs)):
        problems.append("duplicate property slug")
    # Christmas slate top three must be real published series with a
    # cover and a free Issue One (never fake a slate entry).
    for slug in cat["meta"].get("christmas_slate", {}).get("top3", []):
        hit = [p for p in cat["properties"] if p["slug"] == slug]
        if not hit or hit[0]["status"] != "published" or not hit[0].get("cover"):
            problems.append(f"christmas slate entry not published with cover: {slug}")
        elif not any("issue-01" in l["url"] and not is_premium(l)
                     for l in hit[0].get("links", [])):
            problems.append(f"christmas slate entry has no free Issue One: {slug}")
    tslugs = [t["slug"] for t in cat["teams"]]
    if len(tslugs) != len(set(tslugs)):
        problems.append("duplicate team slug")
    cslugs = [c["slug"] for c in cat["store"]["categories"]]
    if len(cslugs) != len(set(cslugs)):
        problems.append("duplicate store category slug")
    for p in cat["store"]["products"]:
        if p.get("category") not in cslugs:
            problems.append(f'store product has unknown category: {p["name"]}')
    for slug in cslugs:
        if not store_category_count(cat, slug):
            problems.append(f"store category has no products: {slug}")
    for slug in cslugs:
        if slug in ("figurines", "subscriptions"):
            continue
        prods = store_products(cat, slug)
        # Novels count is whatever the catalog holds (rendered counts are
        # computed, never hardcoded); other categories keep Jesse's
        # ordered sizes as a guard.
        if slug != "novels":
            expected = {"novelty": 44, "personalized": 40, "jesses-personal-collection": 4}.get(slug, 50)
            # Limited special items (Jesse Dec 23, 2026 keyframe set) sit
            # on top of the ordered category size, not inside it.
            counted = [p for p in prods if not p.get("limited_special")]
            if len(counted) != expected:
                problems.append(f"store category {slug} must have {expected} products, got {len(counted)}")
        pslugs = [p["slug"] for p in prods]
        if len(pslugs) != len(set(pslugs)):
            problems.append(f"duplicate product slug in {slug}")
        for p in prods:
            # Jesse Dec 21, 2026: coloring/novels editions restored with
            # picked covers; watches & jewelry keep only picked designs.
            # Variant counts 1-3, rendered counts computed from catalog.
            if slug in ("coloring-books", "jesses-personal-collection", "watches-jewelry", "novels"):
                if not 1 <= len(p.get("variants", [])) <= 3:
                    problems.append(f'product needs 1-3 variants: {p["name"]}')
            elif p.get("coming_soon") or p.get("limited_special"):
                if not 1 <= len(p.get("variants", [])) <= 3:
                    problems.append(f'coming-soon product needs 1-3 variants: {p["name"]}')
                if p.get("coming_soon") and p.get("buy_url"):
                    problems.append(f'coming-soon product must carry no buy button until checkout opens: {p["name"]}')
            elif len(p.get("variants", [])) != 3:
                problems.append(f'product needs 3 variants: {p["name"]}')
            for v in p.get("variants", []):
                if not v.get("image"):
                    problems.append(f'variant needs own photo: {p["name"]} / {v["label"]}')
    fslugs = [(f["comic"], f["slug"]) for f in cat["store"].get("figurines", [])]
    if len(fslugs) != len(set(fslugs)):
        problems.append("duplicate figurine slug")
    gslugs = [g["slug"] for g in cat["store"].get("figurine_comics", [])]
    for f in cat["store"].get("figurines", []):
        if f["comic"] not in gslugs:
            problems.append(f'figurine has unknown comic: {f["name"]}')
        want = 14 if f["kind"] == "building" else 6.5
        if f.get("height_inches") != want:
            problems.append(f'figurine height wrong: {f["name"]}')
    prices = {v["name"]: v["price"] for v in cat["store"].get("figurine_variants", [])}
    figs = cat["store"].get("figurines", [])
    if len(figs) < 50 or sum(f["kind"]=="building" for f in figs) != 3:
        problems.append(f"figurine set must be 50+ pieces incl. 3 buildings, got {len(figs)}")
    zs = [f for f in figs if f["comic"] == "the-zs" and "set_price" not in f]
    if len(zs) < 30:
        problems.append(f"The z's must have 30+ single figures (Jesse Dec 20 23:44 more beyond 15), got {len(zs)}")
    gb = [f for f in figs if f["comic"] == "gabes-bongs"]
    if len(gb) != 50:
        problems.append(f"Gabe's Bongs must have exactly 50 display figurines (Jesse Dec 21 07:44), got {len(gb)}")
    # Figurines match approved mem20comz per-comic cast 1:1 (Jesse Dec 24,
    # 2026 approved all sets, 226 matched); cast size is the truth per comic,
    # superseding the Dec 20 at-least-15 rule. Buildings/sets ride on top.
    from collections import Counter as _Counter
    _counts = _Counter(f["comic"] for f in figs if f.get("mem20comz_approved"))
    _cast = {"clauds-curser": 19, "dreamz": 4, "gabes-night-out": 16,
             "hermes": 17, "kimi-and-grok": 12, "longcat": 14,
             "muse-keeps-the-ledger": 12, "o-pen-code": 19,
             "slot-23-the-white": 17, "the-private-three": 20,
             "the-z-corps": 26, "the-zs": 33, "well-be-right-back": 17}
    for _comic, _want in _cast.items():
        if _counts[_comic] != _want:
            problems.append(f"comic {_comic} must have {_want} matched figurines, got {_counts[_comic]}")
    for f in figs:
        if f.get("christmas_special"):
            # Christmas Top 3 (Jesse Dec 24, 2026): checkout open,
            # single buy button at Jesse-set price, no pose variants.
            if not str(f.get("buy_url", "")).startswith("https://buy.stripe.com/"):
                problems.append(f'christmas figurine missing buy button: {f["name"]}')
            if f.get("price") != 24.99:
                problems.append(f'christmas figurine price must be $24.99: {f["name"]}')
        elif f.get("coming_soon"):
            # Matched cast figurines: listed coming soon,
            # price is Jesse-set in the catalog; no poses/buy buttons
            # invented before checkout opens.
            if f.get("buy_urls") or f.get("set_price") is not None:
                problems.append(f'coming-soon figurine must carry no buy button until checkout opens: {f["name"]}')
        else:
            if set(f.get("poses", {})) != {"a", "b", "c"}:
                problems.append(f'figurine missing pose variants: {f["name"]}')
            if set(f.get("buy_urls", {})) != {"a", "b", "c"} or not all(f["buy_urls"].values()):
                problems.append(f'figurine missing buy button: {f["name"]}')
        if "preorder" in f.get("availability", "").lower():
            problems.append(f'figurine availability says preorder: {f["name"]}')
    if prices != {"3D Printed": 13.99, "Hand Painted": 19.99, "Ceramic": 23.99}:
        problems.append(f"figurine variant prices wrong: {prices}")
    # Multi-figure sets are never 3-for-the-price-of-1 (Jesse Dec 20, 2026
    # 23:26): Private Three trio is $45 for all three, singles sold separately.
    trio = [f for f in figs if f["slug"] == "private-three-trio"]
    if not trio or trio[0].get("set_price") != 45.0 or trio[0].get("set_size") != 3:
        problems.append("Private Three trio must be $45 for all three (set_price/set_size)")
    # Set pricing (Jesse Dec 20, 2026 23:44): pair $30 both, z's crew $60 all four.
    for slug, price, size in (("zcorps-playto-remainder", 30.0, 2),
                              ("the-zs-core-crew-set", 60.0, 4)):
        hit = [f for f in figs if f["slug"] == slug]
        if not hit or hit[0].get("set_price") != price or hit[0].get("set_size") != size:
            problems.append(f"{slug} must be ${price:.0f} set of {size} (set_price/set_size)")
    # Subscriptions (Jesse Dec 21, 2026 00:20): every published comic has
    # monthly + yearly Stripe subscription buy buttons, plus All Comics.
    plans = subscription_plans(cat)
    comic_slugs = {x["slug"] for x in cat["properties"]
                   if x["kind"] == "comic" and x["status"] == "published"}
    if {x["slug"] for x in plans} != comic_slugs | {"all-comics"}:
        problems.append("subscriptions must cover every published comic plus all-comics")
    for plan in plans:
        want_scope = "comics:all" if plan["slug"] == "all-comics" else f'series:{plan["slug"]}'
        if plan.get("scope") != want_scope:
            problems.append(f'subscription scope wrong: {plan["slug"]}')
        for term in ("monthly", "yearly"):
            if not plan.get(term, {}).get("buy_url", "").startswith("https://buy.stripe.com/"):
                problems.append(f'subscription missing {term} buy button: {plan["slug"]}')
            if not plan.get(term, {}).get("sku"):
                problems.append(f'subscription missing {term} sku: {plan["slug"]}')
        if not plan.get("cover") or not os.path.isfile(os.path.join(HERE, plan["cover"].lstrip("/"))):
            problems.append(f'subscription cover missing: {plan["slug"]}')
    fig_slugs = {f["slug"] for f in figs}
    for f in figs:
        for s in f.get("also_sold_separately", []):
            if s["slug"] not in fig_slugs:
                problems.append(f"set single missing its own figurine page: {s['slug']}")
    # Premium files live in private storage, not public HEAD: their catalog
    # links are exempt from the on-disk check, and no rendered page may ever
    # carry a direct premium href (dropdowns show Issue 1 free, rest locked).
    premium_paths_set = premium_paths()
    for url in local_links(cat):
        if url in premium_paths_set:
            continue
        path = os.path.join(HERE, url.lstrip("/"))
        if url.endswith("/"):
            path = os.path.join(path, "index.html")
        if not os.path.isfile(path):
            problems.append(f"catalog link has no file: {url}")
    # Systemic store guards (Jesse Dec 20, 2026 23:54): every item/variant
    # own photo + buy button, no duplicate photos, no banned wording, no
    # sample sheets, on EVERY page — not fixed one page at a time.
    import hashlib
    seen_hashes = {}
    def check_photo(owner, url, product=None):
        if not url:
            problems.append(f"missing photo: {owner}")
            return
        path = os.path.join(HERE, url.lstrip("/"))
        if not os.path.isfile(path) or os.path.getsize(path) == 0:
            problems.append(f"photo file missing/empty: {owner} {url}")
            return
        digest = hashlib.md5(open(path, "rb").read()).hexdigest()
        # Edition variants of the SAME product share Jesse's picked cover
        # by design; duplicates across different products still fail.
        if digest in seen_hashes and seen_hashes[digest][1] != product:
            problems.append(f"duplicate photo: {owner} same file as {seen_hashes[digest][0]}")
        seen_hashes.setdefault(digest, (owner, product))
    for p in cat["store"]["products"]:
        check_photo(p["name"], p.get("image"), p["slug"])
        # base image is variant A by design; don't double-count it
        seen_hashes.pop(hashlib.md5(open(os.path.join(
            HERE, p["image"].lstrip("/")), "rb").read()).hexdigest(), None) \
            if p.get("image") and os.path.isfile(os.path.join(HERE, p["image"].lstrip("/"))) \
            and os.path.getsize(os.path.join(HERE, p["image"].lstrip("/"))) else None
        if (p.get("price") or 0) > 0 and not p.get("buy_url") and not p.get("coming_soon"):
            problems.append(f"missing buy button: {p['name']}")
        for v in p.get("variants", []):
            check_photo(f'{p["name"]} / {v["label"]}', v.get("image"), p["slug"])
            if (v.get("price") or 0) > 0 and not v.get("buy_url") and not p.get("coming_soon"):
                problems.append(f'missing variant buy button: {p["name"]} / {v["label"]}')
    for f in figs:
        if f.get("coming_soon") or f.get("christmas_special"):
            check_photo(f["name"], f.get("image"))
            continue
        for pose in "abc":
            check_photo(f'{f["name"]} pose {pose}', f.get("poses", {}).get(pose))
            if not f.get("buy_urls", {}).get(pose):
                problems.append(f'missing figurine buy button: {f["name"]} pose {pose}')
    for c in cat["store"]["categories"]:
        descs = [product_description(p) for p in cat["store"]["products"]]
        if len(descs) != len(set(descs)):
            problems.append("duplicate product descriptions")
        vdescs = [variant_description(p, v) for p in cat["store"]["products"] for v in p.get("variants", [])]
        if len(vdescs) != len(set(vdescs)):
            problems.append("duplicate variant descriptions")
        catdescs = [category_description(cat, x) for x in cat["store"]["categories"]]
        if len(catdescs) != len(set(catdescs)):
            problems.append("duplicate category descriptions")
        if re.search(r"\b\d+ (pieces|books|items|products)\b", c.get("blurb", "")):
            problems.append(f'static item count in category blurb: {c["slug"]}')
    for rel, content in outputs(cat).items():
        low = content.lower()
        for banned in ("preorder", "pre-order", "sample-sheet",
                       "sample product photos", "sample pages sheet"):
            if banned in low:
                problems.append(f"banned wording '{banned}' in {rel}")
        if re.search(r"\bhonest(ly)?\b", low) and rel.startswith("store/"):
            problems.append(f"honest wording in store page {rel}")
        for url in premium_paths_set:
            if f'href="{url}"' in content:
                problems.append(f"premium direct link rendered in {rel}: {url}")
        # Navbar identical on every page, big amber Store pill included.
        if not rel.endswith(".html"):
            continue
        if nav_html() not in content:
            problems.append(f"navbar differs from site navbar in {rel}")
        if "a.store-link{background:var(--amber)" not in content:
            problems.append(f"amber Store pill CSS missing in {rel}")
        if 'href="/login/">Sign in' not in content:
            problems.append(f"sign-in top right missing in {rel}")
        if 'class="hamburger"' not in content:
            problems.append(f"hamburger missing in {rel}")
    worker_js = os.path.join(HERE, "worker.js")
    if os.path.isfile(worker_js):
        worker_src = open(worker_js, encoding="utf-8").read()
        for route in ("/login", "/signup", "/library", "/redeem", "/account"):
            if route not in worker_src:
                problems.append(f"worker account route missing: {route}")
        if "My Library" not in worker_src:
            problems.append("worker library page missing")
    return problems


def main(argv):
    cat = load()
    problems = validate(cat)
    rendered = outputs(cat)
    if "--check" in argv:
        for rel, content in sorted(rendered.items()):
            path = os.path.join(HERE, rel)
            if not os.path.isfile(path):
                problems.append(f"missing rendered file: {rel} (run build.py)")
            elif open(path, encoding="utf-8").read() != content:
                problems.append(f"drift: {rel} differs from catalog render (run build.py)")
        if problems:
            print("mem20cp-site check FAILED:")
            for problem in problems:
                print(f"  - {problem}")
            return 1
        c = counts(cat)
        print(f"mem20cp-site check OK: {c['properties']} properties, "
              f"{c['comics_published']}/{c['comics']} comics published, "
              f"{c['novels_planned']} planned novels, {c['teams']} team pages, "
              f"{c['watch_listen']} watch/listen items, "
              f"{store_total(cat)} store products in "
              f"{len(cat['store']['categories'])} categories, "
              f"{len(local_links(cat))} local links verified.")
        return 0
    if problems:
        print("refusing to render; catalog problems:")
        for problem in problems:
            print(f"  - {problem}")
        return 1
    for rel, content in rendered.items():
        path = os.path.join(HERE, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(content)
    c = counts(cat)
    print(f"rendered {len(rendered)} pages: {c['properties']} properties, "
          f"{c['comics_published']}/{c['comics']} comics published, "
          f"{c['novels_planned']} planned novels, {c['watch_listen']} watch/listen.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
