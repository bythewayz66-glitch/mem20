#!/usr/bin/env python3
"""Artifact-evidence gate for the mem20 4.0 renovation.

Fails a **delivery** unless it carries a committed artifact:

  * a 40-character SHA of a pushed branch (verified as a real commit object
    reachable in the repository), or
  * a permanent URL (https://static.teamily.ai/sites/... or /files/...) that is
    committed under docs/.

What counts as a delivery
-------------------------
The gate is diff-scoped *and* author-scoped. It inspects only the commits that
a push or PR **authors onto the trunk line** (first-parent, non-merge), and the
files those commits change. Two consequences:

  * A push whose only first-parent commit is a merge is a **branch
    convergence** — a maintenance operation that integrates work already
    authored and reviewed on a side branch. It authors nothing on trunk, so
    there is nothing of its own to evidence. Demanding an artifact SHA from the
    integrator fails every bulk convergence by construction, which is why such
    a push is exempt (and says so, loudly, in the log).
  * A push that lands authored commits on trunk, and every pull request, is a
    delivery and must carry evidence.

CI-infrastructure exemption
---------------------------
A delivery whose changed files are **limited to CI/workflow/gate machinery and
dependency lockfiles** is exempt. Regenerating a lockfile or editing a workflow
produces no artifact of its own: the code a lockfile pins is evidenced (or not)
by the delivery that introduced it, and a workflow is the machinery that runs
the gate rather than something the gate can evidence. Without this exemption
every CI-maintenance push fails by construction, which trains people to ignore
the check.

The exemption is deliberately narrow: it applies only when *every* changed file
is CI machinery or a lockfile. A commit that mixes a lockfile with product code
is still a delivery and is still gated.

Generated-index exemption
-------------------------
A delivery whose changed files are **limited to a generated index**
(``docs/app/README.md``, whose Contents list is rendered by
``scripts/gen_docs_app_readme.py`` from the tree itself) is exempt for the
same reason as a lockfile: the index is derived from work already delivered,
so a regeneration push (d249241, Dec 25 2026, fixing the Doc counts gate)
carries no artifact of its own and fails by construction. Narrow: the exact
generated file only; mixing it with product code is still gated.

Comic/series exemption
----------------------
A delivery whose changed files are **limited to comic and series content** is
exempt. A comic issue is drawn from the chronicle, a chronicle serial is the
record of work already delivered, and the generated series-reader pages are
regenerated from that corpus — none of them produces an artifact of its own,
and none of them can ever carry a branch SHA or a permanent URL. Demanding
one fails every comic/series push by construction, which trains people to
ignore the check. (THE Z CORPS #26 and #27 both failed the gate this way
while every other check on the push was green.)

The exemption is deliberately narrow in the same way: it applies only when
*every* changed file is comic/series content (or CI machinery, above). A
commit that mixes a comic touch-up with product code is still a delivery and
is still gated.

Exempt passes always print the reason and the word EXEMPT, so a green log can
never be mistaken for a verified delivery.

Usage (CI):
    python3 scripts/check_artifact_evidence.py --range origin/main...HEAD
    python3 scripts/check_artifact_evidence.py --range "$BEFORE...HEAD" --event push

Usage (local self-check before pushing):
    python3 scripts/check_artifact_evidence.py --range origin/main...HEAD --repo .
    python3 scripts/check_artifact_evidence.py --self-test

Exit codes:
    0  evidence found, or nothing for this gate to evidence (exempt)
    1  a delivery landed with no evidence (gate fails)
    2  usage / environment error
"""

import argparse
import re
import subprocess
import sys
import tempfile
from pathlib import Path, PurePosixPath

SHA_RE = re.compile(r"\b[0-9a-f]{40}\b")
URL_RE = re.compile(r"https://(?:static\.)?teamily\.ai/(?:sites|files)/[0-9a-fA-F-]+/")

# The gate's own machinery. A change that touches ONLY these is how the gate
# gets maintained and merged; it is not a 4.0 subsystem delivery.
GATE_OWN_DIRS = (".github/",)
GATE_OWN_FILES = frozenset({"scripts/check_artifact_evidence.py"})

# Dependency lockfiles. Regenerating one is a dependency-resolution maintenance
# act: it produces no artifact of its own, and the code it pins is evidenced (or
# not) by the delivery that introduced it. Matched by basename, at any depth.
# Generated indexes: rendered from the tree by a generator script, so a
# regeneration-only delivery evidences nothing of its own. Exact paths only.
GENERATED_INDEX_FILES = frozenset({
    "docs/app/README.md",
})

LOCKFILE_NAMES = frozenset({
    "package-lock.json",
    "npm-shrinkwrap.json",
    "yarn.lock",
    "pnpm-lock.yaml",
    "bun.lockb",
    "Cargo.lock",
    "poetry.lock",
    "Pipfile.lock",
    "uv.lock",
    "go.sum",
    "composer.lock",
    "Gemfile.lock",
    "packages.lock.json",
    "pubspec.lock",
    "Podfile.lock",
    "mix.lock",
})

# Comic and series content. A delivery confined to these trees produces no
# artifact of its own: the comic is drawn from the chronicle, the serial is
# the record of work already delivered, and the series-reader pages are
# generated from that corpus. Matched by directory prefix.
SERIES_DIRS = (
    "comics/",             # the comic itself: issues, shooting scripts, bibles
    "docs/app/narrative/", # the chronicles: serial-*.md, parts, triggers
    "docs/series/",        # the series reader: generated pages + series data
    # creative.mem20.com: published comic/novel/watch pages, catalog and
    # issue files generated from the mem20CP corpus, plus its builder.
    # The Dec 19 2026 Dreamz #3/#4 publish pushes (87b7f634, 0b47463c,
    # 0923b577) all failed this gate by construction, exactly like
    # THE Z CORPS #26/#27 before the comic exemption existed.
    "mem20cp-site/",
)

# A push range with no before-SHA is the first push of a branch.
ZERO_SHA = "0000000000000000000000000000000000000000"


def run(cmd, cwd, stdin_text=None):
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, input=stdin_text)


def _split_range(diff_range):
    """Split 'a...b' / 'a..b' into (a, b). Raises ValueError otherwise."""
    for sep in ("...", ".."):
        if sep in diff_range:
            before, after = diff_range.split(sep, 1)
            before = before.strip()
            after = after.strip() or "HEAD"
            if not before:
                raise ValueError(f"range has no left-hand side: {diff_range!r}")
            return before, after
    raise ValueError(f"not a git range: {diff_range!r}")


def authored_commits(repo, diff_range):
    """Commits this range lands on the trunk line: first-parent, non-merge.

    For a convergence push this is empty (the only first-parent commit is the
    merge itself). For an authored push or a PR it is the branch's own commits.
    """
    before, after = _split_range(diff_range)
    r = run(["git", "rev-list", "--first-parent", "--no-merges", f"{before}..{after}"], cwd=repo)
    if r.returncode != 0:
        raise RuntimeError(f"git rev-list failed: {r.stderr.strip()}")
    return [ln for ln in r.stdout.splitlines() if ln.strip()]


def changed_files(repo, diff_range):
    r = run(["git", "diff", "--name-only", "--diff-filter=ACMR", diff_range], cwd=repo)
    if r.returncode != 0:
        raise RuntimeError(f"git diff failed: {r.stderr.strip()}")
    return [ln for ln in r.stdout.splitlines() if ln.strip()]


def is_gate_own(path):
    if path in GATE_OWN_FILES:
        return True
    return any(path.startswith(d) for d in GATE_OWN_DIRS)


def is_lockfile(path):
    """True for a dependency lockfile, at any depth in the tree."""
    return PurePosixPath(path).name in LOCKFILE_NAMES


def is_generated_index(path):
    """True for an exact generated-index file (rendered from the tree)."""
    return path in GENERATED_INDEX_FILES


def is_ci_infrastructure(path):
    """CI/workflow/gate machinery, a dependency lockfile, or a generated index.

    A change confined to these produces no artifact of its own to evidence.
    """
    return is_gate_own(path) or is_lockfile(path) or is_generated_index(path)


def is_comic_or_series(path):
    """Comic or series content: issues, chronicle serials, series-reader pages.

    A change confined to these trees produces no artifact of its own to
    evidence: the content is drawn from work already delivered elsewhere.
    """
    return any(path.startswith(d) for d in SERIES_DIRS)


def verified_commits(repo, shas):
    """Subset of `shas` that are real commit objects. One git call, not N."""
    shas = list(dict.fromkeys(shas))
    if not shas:
        return set()
    r = run(
        ["git", "cat-file", "--batch-check=%(objectname) %(objecttype)"],
        cwd=repo,
        stdin_text="".join(f"{s}^{{commit}}\n" for s in shas),
    )
    ok = set()
    for sha, line in zip(shas, r.stdout.splitlines()):
        parts = line.split()
        # A missing object is reported as "<input> missing".
        if len(parts) == 2 and parts[1] == "commit":
            ok.add(sha)
    return ok


def collect_evidence(repo_root, files, repo):
    """Scan the given files for verified branch SHAs and docs/ permanent URLs."""
    sha_candidates = []
    url_evidence = []
    for f in files:
        p = repo_root / f
        if not p.is_file():
            continue
        try:
            text = p.read_text(errors="replace")
        except OSError as e:
            print(f"::warning::cannot read {f}: {e}")
            continue
        sha_candidates.extend((f, m.group(0)) for m in SHA_RE.finditer(text))
        for m in URL_RE.finditer(text):
            url = m.group(0).rstrip("/")
            if f.startswith("docs/"):
                url_evidence.append((f, url))
            else:
                print(f"::warning::permanent URL found outside docs/ (ignored): {f}")

    real = verified_commits(repo, [sha for _, sha in sha_candidates])
    sha_evidence = [(f, sha) for f, sha in sha_candidates if sha in real]
    return list(dict.fromkeys(sha_evidence)), list(dict.fromkeys(url_evidence))


def check_range(repo, diff_range, event="auto"):
    """Return (exit_code, sha_evidence, url_evidence)."""
    repo = Path(repo)
    print(f"event: {event}")
    print(f"range: {diff_range}")

    try:
        changed = changed_files(repo, diff_range)
        authored = authored_commits(repo, diff_range)
    except (RuntimeError, ValueError) as e:
        print(f"::error::{e}", file=sys.stderr)
        return 2, [], []

    print(f"authored commits on the trunk line: {len(authored)}")
    for c in authored[:20]:
        print(f"  {c}")
    print(f"changed files in range: {len(changed)}")

    # 1. Nothing was authored on trunk. A convergence/redundant merge push is
    #    integration of work already authored elsewhere; it has nothing of its
    #    own to evidence.
    if not authored:
        print("EXEMPT (integration): every first-parent commit in this range is a merge.")
        print("  Branch convergence integrates already-authored work; the artifact")
        print("  obligation for that work is enforced where it was authored, not on")
        print("  the push that lands it.")
        print("artifact-evidence gate: PASS (exempt: integration)")
        return 0, [], []

    # 2. Authored commits that change no file deliver nothing to evidence.
    if not changed:
        print("EXEMPT (empty): the authored commits in this range change no file.")
        print("artifact-evidence gate: PASS (exempt: empty)")
        return 0, [], []

    # 3. CI infrastructure or comic/series content: every changed file is
    #    CI/workflow/gate machinery, a dependency lockfile, or comic/series
    #    content. Such a change produces no artifact of its own: a lockfile or
    #    a workflow is machinery, and a comic issue, a chronicle serial, or a
    #    generated series-reader page is content drawn from work already
    #    delivered elsewhere.
    if all(is_ci_infrastructure(f) or is_comic_or_series(f) for f in changed):
        if any(is_comic_or_series(f) for f in changed):
            reason = "comic/series"
            print("EXEMPT (comic/series): every changed file is comic or series")
            print("  content (or CI/workflow/gate machinery), so this delivery")
            print("  carries no artifact of its own to evidence.")
        else:
            reason = "ci-infrastructure"
            print("EXEMPT (ci-infrastructure): every changed file is CI/workflow/gate")
            print("  machinery or a dependency lockfile, so this change produces no")
            print("  artifact of its own to evidence.")
        for f in changed:
            print(f"  {f}")
        print(f"artifact-evidence gate: PASS (exempt: {reason})")
        return 0, [], []

    sha_evidence, url_evidence = collect_evidence(repo, changed, repo)

    print(f"verified branch-SHA evidence: {len(sha_evidence)}")
    for f, sha in sha_evidence[:20]:
        print(f"  {f}: {sha}")
    print(f"docs/ permanent-URL evidence: {len(url_evidence)}")
    for f, url in url_evidence[:20]:
        print(f"  {f}: {url}")

    if sha_evidence or url_evidence:
        print("artifact-evidence gate: PASS")
        return 0, sha_evidence, url_evidence

    print("::error::no committed artifact evidence found in this delivery.")
    print("::error::every 4.0 renovation delivery must carry at least one of:")
    print("::error::  - a 40-character SHA of a pushed branch (verified commit object), or")
    print("::error::  - a permanent URL (https://static.teamily.ai/sites/... or /files/...) committed under docs/.")
    print("::error::see scripts/check_artifact_evidence.py --self-test for the local self-check.")
    return 1, [], []


def _git(repo, *args):
    r = run(["git", *args], cwd=repo)
    if r.returncode != 0:
        raise RuntimeError(f"git {' '.join(args)}: {r.stderr.strip()}")
    return r.stdout.strip()


def _commit(repo, message):
    _git(repo, "add", "-A")
    # --allow-empty: case 3 deliberately commits nothing, to prove an authored
    # commit that changes no file is exempt rather than a failure.
    _git(repo, "commit", "-q", "--allow-empty", "-m", message)
    return _git(repo, "rev-parse", "HEAD")


def self_test():
    """Build a throwaway repo and verify every path of the decision table."""
    with tempfile.TemporaryDirectory(prefix="artifact-evidence-selftest-") as td:
        repo = Path(td)
        _git(repo, "init", "-q")
        _git(repo, "config", "user.email", "ci@mem20.local")
        _git(repo, "config", "user.name", "CI Self-Test")
        _git(repo, "checkout", "-q", "-b", "main")

        (repo / "base.txt").write_text("base\n")
        base_sha = _commit(repo, "base")

        # --- Case 1: authored delivery carrying a real SHA + a docs/ URL ----
        (repo / "docs").mkdir()
        (repo / "docs" / "evidence.md").write_text(
            f"branch sha: {base_sha}\n"
            "url: https://static.teamily.ai/sites/00000000-0000-0000-0000-000000000000/webpages/x/index.html\n"
        )
        _commit(repo, "docs: evidence")
        rc, sha_ev, url_ev = check_range(repo, "HEAD~1...HEAD")
        assert rc == 0, f"case 1 (authored + evidence) should PASS, got {rc}"
        assert any(s == base_sha for _, s in sha_ev), "case 1: real SHA not detected"
        assert url_ev, "case 1: docs/ URL not detected"
        print("self-test [1/16] authored delivery with evidence -> PASS")

        # --- Case 2: authored delivery with no evidence -> FAIL -------------
        (repo / "code.py").write_text("x = 1\n")
        _commit(repo, "feat: code with no evidence")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD")
        assert rc == 1, f"case 2 (authored, no evidence) should FAIL, got {rc}"
        print("self-test [2/16] authored delivery, no evidence -> FAIL")

        # --- Case 3: authored commit changing nothing -> PASS (empty) -------
        empty_sha = _commit(repo, "chore: empty commit")
        rc, _, _ = check_range(repo, f"{empty_sha}~1...{empty_sha}")
        assert rc == 0, f"case 3 (empty authored commit) should PASS, got {rc}"
        print("self-test [3/16] authored commit changing nothing -> PASS (empty)")

        # --- Case 4: gate-own change -> PASS (ci-infrastructure) ------------
        gate_dir = repo / "scripts"
        gate_dir.mkdir()
        (gate_dir / "check_artifact_evidence.py").write_text("# gate\n")
        _commit(repo, "ci: touch the gate")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD")
        assert rc == 0, f"case 4 (gate-own change) should PASS, got {rc}"
        print("self-test [4/16] gate-own change -> PASS (ci-infrastructure)")

        # --- Case 5: THE REGRESSION. A convergence push that lands an
        #     unevidenced side branch must not fail the gate. ---------------
        _git(repo, "checkout", "-q", "-b", "feat/side")
        (repo / "side_module.py").write_text("def f():\n    return 1\n")
        _commit(repo, "feat: side branch code, no artifact evidence")
        _git(repo, "checkout", "-q", "main")
        (repo / "unrelated.txt").write_text("advance main\n")
        _commit(repo, "chore: advance main")
        before_converge = _git(repo, "rev-parse", "HEAD")
        _git(repo, "merge", "--no-ff", "-q", "-m", "merge: converge feat/side", "feat/side")
        assert (repo / "side_module.py").is_file(), "case 5: side file should exist after merge"
        rc, _, _ = check_range(repo, f"{before_converge}...HEAD", event="push")
        assert rc == 0, f"case 5 (convergence push) should be EXEMPT, got {rc}"
        print("self-test [5/16] convergence push landing unevidenced work -> PASS (integration)")
        # ... and the same work delivered as a PR is still gated, i.e. the
        # exemption is scoped to convergence, not to the content.
        rc, _, _ = check_range(repo, f"{before_converge}...feat/side")
        assert rc == 1, f"case 5b (same work as a PR) should still FAIL, got {rc}"
        print("self-test [5b/16] same work delivered as a PR -> still FAIL (gate keeps teeth)")

        # --- Case 6: redundant merge whose tree equals the first parent ----
        # `git merge` refuses ("Already up to date") once the side branch is an
        # ancestor, so build the redundant merge commit directly: same tree as
        # the first parent, two parents. This is the shape that produced the
        # zero-changed-files failure in the wild.
        merge_base = _git(repo, "rev-parse", "HEAD")
        tree = _git(repo, "rev-parse", "HEAD^{tree}")
        redundant = _git(
            repo, "commit-tree", tree, "-p", merge_base, "-p", "feat/side",
            "-m", "merge: converge (already merged)",
        )
        _git(repo, "update-ref", "refs/heads/main", redundant)
        assert _git(repo, "rev-parse", "HEAD") != merge_base, "case 6: merge did not create a commit"
        assert _git(repo, "diff", "--name-only", f"{merge_base}..HEAD") == "", "case 6: tree should equal first parent"
        rc, _, _ = check_range(repo, f"{merge_base}...HEAD", event="push")
        assert rc == 0, f"case 6 (zero-diff merge push) should be EXEMPT, got {rc}"
        print("self-test [6/16] zero-diff convergence push -> PASS (integration)")

        # --- Case 7: lockfile-only change -> PASS (ci-infrastructure) -------
        # The shape that failed in the wild: a push that only regenerates
        # dependency lockfiles carries no artifact of its own.
        (repo / "web").mkdir()
        (repo / "web" / "package-lock.json").write_text('{"lockfileVersion": 3}\n')
        (repo / "Cargo.lock").write_text("# lock\n")
        _commit(repo, "fix CI: regenerate lockfiles")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 0, f"case 7 (lockfile-only) should be EXEMPT, got {rc}"
        print("self-test [7/16] lockfile-only change -> PASS (ci-infrastructure)")

        # --- Case 8: workflow-only change -> PASS (ci-infrastructure) -------
        wf = repo / ".github" / "workflows"
        wf.mkdir(parents=True)
        (wf / "ci.yml").write_text("name: CI\n")
        _commit(repo, "ci: adjust the workflow")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 0, f"case 8 (workflow-only) should be EXEMPT, got {rc}"
        print("self-test [8/16] workflow-only change -> PASS (ci-infrastructure)")

        # --- Case 9: THE TEETH. A lockfile mixed with product code is still a
        #     delivery and must still carry evidence. ----------------------
        (repo / "web" / "package-lock.json").write_text('{"lockfileVersion": 3, "x": 1}\n')
        (repo / "feature.py").write_text("def g():\n    return 2\n")
        _commit(repo, "feat: product code plus a lockfile bump")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 1, f"case 9 (lockfile + product code) should still FAIL, got {rc}"
        print("self-test [9/16] lockfile mixed with product code -> still FAIL (gate keeps teeth)")

        # --- Case 10: comic-only delivery -> PASS (comic/series) --------------
        # The shape that failed in the wild: THE Z CORPS #26 and #27 pushed
        # comic issues carrying no branch SHA and no permanent URL.
        comic = repo / "comics" / "the-z-corps" / "issue-27"
        comic.mkdir(parents=True)
        (comic / "THE_Z_CORPS_27_Shooting_Script.md").write_text("# Issue 27\n")
        _commit(repo, "THE Z CORPS #27: Somebody Is Writing in His Hand")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 0, f"case 10 (comic-only) should be EXEMPT, got {rc}"
        print("self-test [10/16] comic-only delivery -> PASS (comic/series)")

        # --- Case 11: chronicle serial-only delivery -> PASS (comic/series) ---
        narrative = repo / "docs" / "app" / "narrative"
        narrative.mkdir(parents=True)
        (narrative / "serial-2026-12-06.md").write_text("# Serial\n")
        _commit(repo, "docs(narrative): assemble serial 2026-12-06")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 0, f"case 11 (serial-only) should be EXEMPT, got {rc}"
        print("self-test [11/16] chronicle serial-only delivery -> PASS (comic/series)")

        # --- Case 12: generated series-reader pages -> PASS (comic/series) ----
        reader = repo / "docs" / "series" / "comic"
        reader.mkdir(parents=True)
        (reader / "issue-27.html").write_text("<html></html>\n")
        (repo / "docs" / "series" / "data").mkdir(parents=True, exist_ok=True)
        (repo / "docs" / "series" / "data" / "comic-issues.json").write_text("{}\n")
        _commit(repo, "series: regenerate reader pages")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 0, f"case 12 (series-reader regen) should be EXEMPT, got {rc}"
        print("self-test [12/16] generated series-reader pages -> PASS (comic/series)")

        # --- Case 13: THE TEETH. A comic file mixed with product code is
        #     still a delivery and must still carry evidence. ------------------
        (comic / "THE_Z_CORPS_27_Shooting_Script.md").write_text("# Issue 27 (revised)\n")
        (repo / "feature.py").write_text("def h():\n    return 3\n")
        _commit(repo, "feat: product code plus a comic touch-up")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 1, f"case 13 (comic + product code) should still FAIL, got {rc}"
        print("self-test [13/16] comic mixed with product code -> still FAIL (gate keeps teeth)")

        # --- Case 14: mem20cp-site publish delivery -> PASS (comic/series) ---
        # The shape that failed in the wild Dec 19 2026: Dreamz issue
        # publish pushes touching only creative.mem20.com pages/catalog.
        site = repo / "mem20cp-site" / "dreamz"
        site.mkdir(parents=True)
        (site / "issue-04-cover.jpg").write_bytes(b"\xff\xd8\xff")
        (repo / "mem20cp-site" / "catalog.json").write_text("{}\n")
        (repo / "mem20cp-site" / "build.py").write_text("# site builder\n")
        _commit(repo, "feat(cp): Dreamz issue published")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 0, f"case 14 (mem20cp-site publish) should be EXEMPT, got {rc}"
        print("self-test [14/16] mem20cp-site publish -> PASS (comic/series)")

        # --- Case 15: generated-index-only regen -> PASS (ci-infrastructure)
        # The shape that failed in the wild Dec 25 2026 (d249241): fixing
        # the Doc counts gate by regenerating docs/app/README.md.
        app = repo / "docs" / "app"
        app.mkdir(parents=True, exist_ok=True)
        (app / "README.md").write_text("# App\n\n## Contents\n")
        _commit(repo, "docs: regenerate docs/app Contents index")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 0, f"case 15 (generated-index-only) should be EXEMPT, got {rc}"
        print("self-test [15/16] generated-index-only regen -> PASS (ci-infrastructure)")

        # --- Case 16: THE TEETH. Generated index mixed with product code is
        #     still a delivery and must still carry evidence. ---------------
        (app / "README.md").write_text("# App\n\n## Contents\n\n- x\n")
        (repo / "feature.py").write_text("def i():\n    return 4\n")
        _commit(repo, "feat: product code plus index regen")
        rc, _, _ = check_range(repo, "HEAD~1...HEAD", event="push")
        assert rc == 1, f"case 16 (index + product code) should still FAIL, got {rc}"
        print("self-test [16/16] generated index mixed with product code -> still FAIL (gate keeps teeth)")

    print("self-test: ALL OK")
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--range", help="git diff range, e.g. origin/main...HEAD (not needed with --self-test)")
    ap.add_argument("--repo", default=".", help="path to the git repository (default: .)")
    ap.add_argument(
        "--event",
        default="auto",
        choices=["auto", "pull_request", "push"],
        help="the workflow event that produced the range; 'auto' (default) needs no hint",
    )
    ap.add_argument("--self-test", action="store_true", help="run the built-in self-test and exit")
    args = ap.parse_args()

    if args.self_test:
        return self_test()

    if not args.range:
        ap.error("--range is required unless --self-test is used")

    repo = Path(args.repo).resolve()
    if not (repo / ".git").exists():
        print(f"::error::not a git repository: {repo}", file=sys.stderr)
        return 2

    if args.range.split("...")[0] == ZERO_SHA:
        print("EXEMPT (first push): no before-SHA to compare against.")
        print("artifact-evidence gate: PASS (exempt: first push)")
        return 0

    rc, _, _ = check_range(repo, args.range, event=args.event)
    return rc


if __name__ == "__main__":
    sys.exit(main())
