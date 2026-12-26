#!/usr/bin/env python3
"""WITL auto-publish for the Playtoz Showcase (Cartographer).

WARDEN/system bound: detects a new chapter in the source story, and on
--apply updates works.json, copies the chapter PDF, rebuilds the site
(build.py + --check), validates, appends a ledger receipt, and with
--commit-push commits/pushes slice-only to main (push = deploy; the
worker serves main). Dry-run is the default and changes nothing.

Fail-closed: missing cover/picture, missing chapter PDF, broken canon
continuity, missing end marker, thin chapter, or any private-series
material in the chapter or rendered output stops the publish entirely.
Idempotent: no new chapter = NO_OP, no ledger duplicate.
"""
import argparse, hashlib, json, os, re, shutil, subprocess, sys, time
from datetime import date, datetime
from zoneinfo import ZoneInfo

HERE = os.path.dirname(os.path.abspath(__file__))
SITE = os.path.dirname(HERE)
# Source moved Dec 24 cleanup into private books (was ~/workspace/playtoz-own-story,
# removed). Published Showcase text/PDFs are public by Jesse's feature
# permission; source/art/private PDFs stay in the private books repo.
DEFAULT_SOURCE = os.path.expanduser(
    "~/workspace/mem20cp-books/playtoz-showcase")
WORDS = ["Zero", "One", "Two", "Three", "Four", "Five", "Six", "Seven",
         "Eight", "Nine", "Ten", "Eleven", "Twelve", "Thirteen",
         "Fourteen", "Fifteen", "Sixteen", "Seventeen", "Eighteen",
         "Nineteen", "Twenty"]
NUM = {w.lower(): i for i, w in enumerate(WORDS)}
# Private material that must never reach the public Showcase. Built from
# parts so this file itself stays clean under a plain grep of the folder.
PRIVATE_TERMS = ["different" + " from yesterday",
                 "different" + "-from-yesterday",
                 "secret" + " frame", "sealed" + " frame",
                 "jesse only", "never publish"]
CANON_ANCHORS = ["Ines", "Ticket", "tram", "small hours"]


def parse_chapters(md):
    """[{n, word, title, paragraphs}] from '## Chapter <Word>: <Title>'."""
    out, cur = [], None
    for block in re.split(r"\n\s*\n", md):
        block = block.strip()
        m = re.match(r"## Chapter (\w+): (.+)", block)
        if m:
            cur = {"word": m.group(1), "n": NUM.get(m.group(1).lower()),
                   "title": m.group(2).strip(), "paragraphs": []}
            out.append(cur)
        elif cur is not None and block and not block.startswith("#"):
            cur["paragraphs"].append(block.replace("\n", " "))
    return out


def published_numbers(works):
    nums = []
    for p in works["works"][0].get("paragraphs", []):
        m = re.match(r"## Chapter (\w+):", p)
        if m and m.group(1).lower() in NUM:
            nums.append(NUM[m.group(1).lower()])
    return nums


def validate(source_dir, showcase_dir, chapters, new):
    """Return violations; empty = safe to publish."""
    v = []
    cover = os.path.join(showcase_dir, "cartographer-cover.webp")
    if not (os.path.isfile(cover) and os.path.getsize(cover) > 1000):
        v.append("cover-picture-missing")
    art = os.path.join(source_dir, "art")
    if not (os.path.isdir(art) and any(
            f.lower().endswith((".webp", ".png", ".jpg", ".jpeg"))
            for f in os.listdir(art))):
        v.append("source-art-missing")
    ns = [c["n"] for c in chapters]
    if None in ns or ns != list(range(1, len(ns) + 1)):
        v.append(f"chapter-sequence-broken:{ns}")
    for c in new:
        text = "\n".join(c["paragraphs"])
        low = text.lower()
        for term in PRIVATE_TERMS:
            if term in low:
                v.append(f"private-material:ch{c['n']}:{term}")
        if not any(a.lower() in low for a in CANON_ANCHORS):
            v.append(f"canon-anchor-missing:ch{c['n']}")
        if f"End of Chapter {c['word']}" not in text:
            v.append(f"end-marker-missing:ch{c['n']}")
        if len(c["paragraphs"]) < 5 or len(text.split()) < 300:
            v.append(f"chapter-too-thin:ch{c['n']}")
        if not find_pdf(source_dir, c):
            v.append(f"chapter-pdf-missing:ch{c['n']}")
    return v


def pdf_name(c):
    return (f"the-cartographer-of-small-hours-chapter-"
            f"{c['word'].lower()}.pdf")


def find_pdf(source_dir, c):
    for cand in (pdf_name(c),
                 pdf_name(c).replace(".pdf", "-PRIVATE.pdf")):
        p = os.path.join(source_dir, cand)
        if os.path.isfile(p) and os.path.getsize(p) > 1000:
            return p
    return None


def plan(source_dir, showcase_dir):
    md = open(os.path.join(source_dir, "THE-CARTOGRAPHER-OF-SMALL-HOURS.md"),
              encoding="utf-8").read()
    works = json.load(open(os.path.join(showcase_dir, "works.json"),
                           encoding="utf-8"))
    chapters = parse_chapters(md)
    done = published_numbers(works)
    new = [c for c in chapters if c["n"] not in done]
    return works, chapters, new, validate(source_dir, showcase_dir,
                                          chapters, new)


def apply(source_dir, showcase_dir, works, chapters, today=None):
    today = today or date.today().isoformat()
    w = works["works"][0]
    paras, pdfs = [], []
    for c in chapters:
        paras.append(f"## Chapter {c['word']}: {c['title']}")
        paras.extend(c["paragraphs"])
        src = find_pdf(source_dir, c)
        shutil.copyfile(src, os.path.join(showcase_dir, pdf_name(c)))
        pdfs.append({"label": f"Chapter {c['word']} PDF",
                     "href": f"/playtoz-showcase/{pdf_name(c)}"})
    last = chapters[-1]["word"]
    w["paragraphs"] = paras
    w["pdfs"] = pdfs
    w["pdf"] = pdfs[0]["href"]
    w["status"] = (f"Chapters One–{last} published {today} — ongoing"
                   if len(chapters) > 1 else
                   f"Chapter One published {today} — ongoing")
    works["updated"] = today
    works["note"] = ("Playtoz Showcase: Playtoz's own full works, front and "
                     "center on Novels. Auto-published by auto_publish.py "
                     "(WARDEN/system bound) when a new chapter lands.")
    with open(os.path.join(showcase_dir, "works.json"), "w",
              encoding="utf-8") as f:
        json.dump(works, f, indent=1, ensure_ascii=False)
        f.write("\n")
    return w


def check_public_clean(paths):
    hits = []
    for p in paths:
        if os.path.isfile(p):
            low = open(p, encoding="utf-8", errors="ignore").read().lower()
            hits += [f"{os.path.basename(p)}:{t}"
                     for t in PRIVATE_TERMS if t in low]
    return hits


def ledger_append(showcase_dir, receipt):
    # .json (JSON-lines content): *.jsonl is gitignored in this repo.
    path = os.path.join(showcase_dir, "publish-ledger.json")
    key = receipt["chapters_sha256"]
    if os.path.isfile(path) and key in open(path, encoding="utf-8").read():
        return False
    with open(path, "a", encoding="utf-8") as f:
        f.write(json.dumps(receipt, sort_keys=True) + "\n")
    return True


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", default=DEFAULT_SOURCE)
    ap.add_argument("--showcase", default=HERE)
    ap.add_argument("--apply", action="store_true",
                    help="default is dry-run")
    ap.add_argument("--no-build", action="store_true",
                    help="skip build.py (tests)")
    ap.add_argument("--commit-push", action="store_true",
                    help="slice-only commit+push to main (= deploy)")
    a = ap.parse_args(argv)
    src_md = os.path.join(a.source, "THE-CARTOGRAPHER-OF-SMALL-HOURS.md")
    if not os.path.isfile(src_md):
        # Fail closed with a receipt, never a traceback (Dec 24 crash).
        print(json.dumps({"approver": "WARDEN/system",
                          "decision": "FAIL_CLOSED",
                          "violations": [f"source-missing:{src_md}"]}))
        return 1
    works, chapters, new, violations = plan(a.source, a.showcase)
    result = {"approver": "WARDEN/system",
              "published_chapters": published_numbers(works),
              "source_chapters": [c["n"] for c in chapters],
              "new_chapters": [c["n"] for c in new],
              "violations": violations}
    if violations:
        print(json.dumps({**result, "decision": "FAIL_CLOSED"}))
        return 1
    if not new:
        print(json.dumps({**result, "decision": "NO_OP"}))
        return 0
    # Bound publish hold (Dec 25 night, Jesse order): a
    # .publish-hold-until epoch file in the source dir holds
    # a ready chapter for the 00:00-06:00 shutout publish
    # instead of the next hourly tick outside the window.
    # Expired/absent hold = publish normally. NO_OP receipt,
    # never a silent skip.
    hold_path = os.path.join(a.source, ".publish-hold-until")
    try:
        hold_until = float(open(hold_path).read().strip())
    except Exception:
        hold_until = 0
    if hold_until > time.time():
        print(json.dumps({**result, "decision": "NO_OP",
                          "hold_until": hold_until}))
        return 0
    if not a.apply:
        print(json.dumps({**result, "decision": "DRY_RUN_WOULD_PUBLISH"}))
        return 0
    if not a.no_build:
        # build.py rewrites every rendered page: never clobber others'
        # uncommitted work. Fail closed if anything outside our slice
        # (showcase + novels banner) is dirty.
        r = subprocess.run(["git", "status", "--porcelain"], cwd=SITE,
                           capture_output=True, text=True)
        dirty = [ln[3:] for ln in r.stdout.splitlines() if ln.strip()]
        ours = ("mem20cp-site/playtoz-showcase/", "playtoz-showcase/",
                "mem20cp-site/novels/index.html", "novels/index.html")
        foreign = [d for d in dirty if not d.startswith(ours)]
        if foreign:
            print(json.dumps({**result, "decision": "FAIL_CLOSED",
                              "foreign_dirty_paths": foreign,
                              "reason": "build would clobber others work"}))
            return 1
    w = apply(a.source, a.showcase, works, chapters)
    if not a.no_build:
        for cmd in (["python3", "build.py"], ["python3", "build.py", "--check"]):
            r = subprocess.run(cmd, cwd=SITE, capture_output=True, text=True)
            if r.returncode != 0:
                print(json.dumps({**result, "decision": "FAIL_CLOSED",
                                  "build_error": (r.stdout + r.stderr)[-800:]}))
                return 1
    public = [os.path.join(a.showcase, "works.json"),
              os.path.join(a.showcase, "index.html"),
              os.path.join(SITE, "novels", "index.html")]
    hits = check_public_clean(public)
    rendered = ""
    if os.path.isfile(public[1]):
        rendered = open(public[1], encoding="utf-8").read()
    missing = [c["title"] for c in new if c["title"] not in rendered] \
        if not a.no_build else []
    if hits or missing:
        print(json.dumps({**result, "decision": "FAIL_CLOSED",
                          "private_hits": hits, "missing_rendered": missing}))
        return 1
    # Real publish timestamp (Dec 25 shutout audit, N02):
    # date-only ledger could never prove an in-window
    # publish; ts is the actual dark publish moment.
    receipt = {"date": date.today().isoformat(),
               "ts": datetime.now(
                   ZoneInfo("America/Denver")).isoformat(),
               "chapters": [c["n"] for c in chapters],
               "new_chapters": [c["n"] for c in new],
               "status": w["status"],
               "chapters_sha256": hashlib.sha256(json.dumps(
                   w["paragraphs"]).encode()).hexdigest()}
    result["ledger_appended"] = ledger_append(a.showcase, receipt)
    if a.commit_push:
        repo = subprocess.run(["git", "rev-parse", "--show-toplevel"],
                              cwd=a.showcase, capture_output=True,
                              text=True).stdout.strip()
        paths = [os.path.relpath(p, repo) for p in
                 [os.path.join(a.showcase, f) for f in
                  os.listdir(a.showcase) if not f.endswith(".py")]
                 + [os.path.join(SITE, "novels", "index.html")]]
        # --sparse: this tree is a sparse checkout; plain add refuses.
        subprocess.run(["git", "add", "--sparse", "--"] + paths,
                       cwd=repo, check=True)
        msg = (f"Playtoz Showcase auto-publish Chapter "
               f"{', '.join(c['word'] for c in new)} (WARDEN/system bound)")
        r = subprocess.run(["git", "commit", "-m", msg], cwd=repo,
                           capture_output=True, text=True)
        if r.returncode != 0:
            print(json.dumps({**result, "decision": "FAIL_CLOSED",
                              "commit_error": (r.stdout + r.stderr)[-800:]}))
            return 1
        r = subprocess.run(["git", "push", "origin", "HEAD:main"], cwd=repo,
                           capture_output=True, text=True)
        result["push"] = "ok" if r.returncode == 0 else \
            (r.stdout + r.stderr)[-800:]
        if r.returncode != 0:
            print(json.dumps({**result, "decision": "COMMITTED_PUSH_FAILED"}))
            return 1
    print(json.dumps({**result, "decision": "PUBLISHED",
                      "status": w["status"]}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
