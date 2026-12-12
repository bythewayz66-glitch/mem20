#!/usr/bin/env python3
"""Regenerate the Contents index at the top of ``docs/app/README.md``.

The web shell under ``docs/app/`` is rebuilt by
``.github/workflows/mem20-web.yml``, which replaces ``assets/`` (content-hashed
filenames) and ``index.html``. The README index used to be maintained by hand,
so every rebuild left it linking the previous bundle hash -- a dead link
(issue #452). This script is the generator half and the gate half:

    python3 scripts/gen_docs_app_readme.py           # rewrite the index
    python3 scripts/gen_docs_app_readme.py --check   # exit 1 if it is stale

Only the header and the ``## Contents`` list are generated. Everything from
the next ``## `` heading onward is hand-written monitor documentation and is
preserved verbatim.

The file list comes from ``git ls-files --cached --others
--exclude-standard`` filtered to files that exist on disk, so a just-published
bundle (new hashed asset still untracked, old one deleted but not yet staged)
is indexed as it will be committed, not as the index last saw it.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "docs" / "app"
README = APP / "README.md"

HEADER = "# App / product narrative — `docs/app/`\n"


def app_files(root: Path = ROOT) -> list[str]:
    """Repo-relative paths under docs/app/ that exist on disk, sorted."""
    out = subprocess.run(
        ["git", "ls-files", "--cached", "--others", "--exclude-standard", "--", "docs/app"],
        cwd=root,
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    files = sorted({line.strip() for line in out.splitlines() if line.strip()})
    return [f for f in files if (root / f).is_file()]


def render(files: list[str], existing: str) -> str:
    """Header + Contents for ``files``, preserving the hand-written tail."""
    rel = [f.removeprefix("docs/app/") for f in files]
    lines = [
        HEADER.rstrip("\n"),
        "",
        f"Entry point for the `docs/app/` documentation set. **{len(rel)} tracked file(s).**",
        "",
        "## Contents",
        "",
    ]
    lines += [f"- [`{r}`]({r})" for r in rel if r != "README.md"]
    head = "\n".join(lines) + "\n"

    # Preserve everything from the first hand-written section onward. The
    # generated part ends where the next "## " heading after Contents begins.
    tail = ""
    marker = "\n## Contents\n"
    idx = existing.find(marker)
    if idx != -1:
        rest = existing[idx + len(marker):]
        nxt = rest.find("\n## ")
        if nxt != -1:
            tail = rest[nxt + 1:]
    elif existing.startswith("## "):
        tail = existing
    if tail:
        return head + "\n" + tail
    return head


def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    existing = README.read_text(encoding="utf-8") if README.exists() else ""
    rendered = render(app_files(), existing)
    if "--check" in argv:
        if rendered != existing:
            print("::error::docs/app/README.md Contents index is stale")
            print("Fix: python3 scripts/gen_docs_app_readme.py")
            return 1
        print("OK: docs/app/README.md Contents index matches the tree")
        return 0
    if rendered != existing:
        README.write_text(rendered, encoding="utf-8")
        print(f"wrote {README.relative_to(ROOT)}")
    else:
        print("docs/app/README.md already current")
    return 0


if __name__ == "__main__":
    sys.exit(main())
