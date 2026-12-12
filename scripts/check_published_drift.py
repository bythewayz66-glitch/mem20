#!/usr/bin/env python3
"""Gate: published bundles must not drift from their source tree (issue #452).

``published/sites/*/documents/*/README.md`` files are copies of deliverables.
One of them -- the Ruby SDK bundle -- froze at v0.2.0 advertising the retired
2.1.0rc2 / 268-tool surface and linking five files the publish step never
copied, while its source moved to 0.3.0. No gate compared the copy against
the source, so nothing went red.

This script is both halves, like ``gen_manifest.py``:

    python3 scripts/check_published_drift.py           # check, exit 1 on drift
    python3 scripts/check_published_drift.py --write   # re-publish from source

Every ``published/sites/*/documents/*/README.md`` must be accounted for in
one of two registries below:

- ``BUNDLES``: a live bundle with a source tree in this repo. Every mapped
  file must be byte-identical to its source, every relative link in the
  published README must resolve inside the bundle, and the versioned
  tarball must contain exactly the tracked source files, byte-identical.
- ``ARCHIVAL``: a one-off deliverable with no source tree in this repo (a
  dated report, deploy record, or research bundle). These are preserved
  records; there is nothing to drift against. Listing them explicitly means
  a *new* published README cannot appear unaccounted for -- the gate fails
  until someone decides which kind it is.

After ``--write``, regenerate the integrity manifest:
``python3 scripts/gen_manifest.py``.
"""

from __future__ import annotations

import gzip
import io
import re
import subprocess
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

RUBY_PUBLISHED = (
    "published/sites/01481ab9-9ff8-43bc-8d9f-87f154d3bb61"
    "/documents/mem20-ruby-sdk"
)
RUBY_SOURCE = "mem20-sdk-ruby"

# published path -> source path, relative to the bundle / source roots.
# EVIDENCE.md at the bundle root is the historical top-level copy of
# docs/EVIDENCE.md; it is kept and synced rather than deleted.
RUBY_FILES = {
    "README.md": "README.md",
    "CHANGELOG.md": "CHANGELOG.md",
    "LICENSE": "LICENSE",
    "EVIDENCE.md": "docs/EVIDENCE.md",
    "docs/API.md": "docs/API.md",
    "docs/EVIDENCE.md": "docs/EVIDENCE.md",
    "docs/INSTALL.md": "docs/INSTALL.md",
    "docs/USAGE.md": "docs/USAGE.md",
}

BUNDLES = [
    {
        "published": RUBY_PUBLISHED,
        "source": RUBY_SOURCE,
        "files": RUBY_FILES,
        # Tarball: mem20-sdk-ruby-<VERSION>.tar.gz holding the tracked
        # source tree under a mem20-ruby-sdk/ prefix (the 0.2.0 layout).
        "tarball_prefix": "mem20-ruby-sdk",
        "tarball_name": "mem20-sdk-ruby-{version}.tar.gz",
        "version_file": "lib/mem20/version.rb",
        "version_re": r'VERSION\s*=\s*"([^"]+)"',
    },
]

# One-off deliverables with no source tree in this repo. Preserved records,
# not live copies -- see published/README.md.
ARCHIVAL = {
    "published/sites/0325f63d-8afb-4994-bd20-3a11882a4830/documents/mem20-webpages-deploy/README.md",
    "published/sites/538c6667-b0b7-410b-934d-44a3c34973b4/documents/mem20-design-research/README.md",
    "published/sites/5f8951cd-65fc-4338-935b-e10b97cd5d01/documents/mem20-distributed-research/README.md",
    "published/sites/6c283fdf-9619-4cca-902c-2828a8c99e03/documents/mem20-finance-report/README.md",
    "published/sites/77bade22-9904-42b3-9220-858d9f78e58d/documents/mem20-distributed-impl/README.md",
    "published/sites/95faa9b1-e4cb-4495-b4bf-0fd3f1e581cb/documents/mem20-packaging/README.md",
    "published/sites/fb74dacb-26d1-429a-98ff-2765e0e7b61a/documents/mem20-launch-deploy/README.md",
}

LINK_RE = re.compile(r"\]\(([^)\s]+)\)")


def bundle_version(root: Path, bundle: dict) -> str:
    text = (root / bundle["source"] / bundle["version_file"]).read_text(encoding="utf-8")
    match = re.search(bundle["version_re"], text)
    if not match:
        raise ValueError(f"no version in {bundle['source']}/{bundle['version_file']}")
    return match.group(1)


def tracked_source_files(root: Path, source: str) -> list[str]:
    """Tracked files under ``source``, relative to it, sorted."""
    out = subprocess.run(
        ["git", "ls-files", "--", source],
        cwd=root,
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    prefix = source.rstrip("/") + "/"
    return sorted(
        line.strip().removeprefix(prefix)
        for line in out.splitlines()
        if line.strip()
    )


def build_tarball(root: Path, bundle: dict) -> bytes:
    """Deterministic .tar.gz of the tracked source tree.

    Sorted entries, zero mtime/uid/gid, gzip mtime 0 -- re-publishing an
    unchanged source produces byte-identical output, so the gate can compare
    the committed tarball against a fresh build.
    """
    source = root / bundle["source"]
    prefix = bundle["tarball_prefix"]
    buf = io.BytesIO()
    with gzip.GzipFile(filename="", mode="wb", fileobj=buf, mtime=0) as gz:
        with tarfile.open(fileobj=gz, mode="w") as tar:
            for rel in tracked_source_files(root, bundle["source"]):
                data = (source / rel).read_bytes()
                info = tarfile.TarInfo(f"{prefix}/{rel}")
                info.size = len(data)
                info.mtime = 0
                info.uid = info.gid = 0
                info.uname = info.gname = ""
                info.mode = 0o644
                tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def tarball_name(bundle: dict, version: str) -> str:
    return bundle["tarball_name"].format(version=version)


def expected_bundle_files(root: Path, bundle: dict) -> dict[str, bytes]:
    """Bundle-relative path -> expected bytes, from the source tree."""
    source = root / bundle["source"]
    expected = {
        dest: (source / src).read_bytes() for dest, src in bundle["files"].items()
    }
    expected[tarball_name(bundle, bundle_version(root, bundle))] = build_tarball(
        root, bundle
    )
    return expected


def check(root: Path = ROOT) -> list[str]:
    problems: list[str] = []

    accounted = {f"{b['published']}/README.md" for b in BUNDLES} | ARCHIVAL
    on_disk = {
        p.relative_to(root).as_posix()
        for p in root.glob("published/sites/*/documents/*/README.md")
    }
    for path in sorted(on_disk - accounted):
        problems.append(
            f"{path}: published README is in neither BUNDLES nor ARCHIVAL "
            "in scripts/check_published_drift.py"
        )
    for path in sorted(accounted - on_disk):
        problems.append(f"{path}: registered but missing on disk")

    for bundle in BUNDLES:
        published = root / bundle["published"]
        try:
            expected = expected_bundle_files(root, bundle)
        except (OSError, ValueError, subprocess.CalledProcessError) as exc:
            problems.append(
                f"{bundle['published']}: cannot read source {bundle['source']}: {exc}"
            )
            continue
        for dest, data in sorted(expected.items()):
            target = published / dest
            if not target.is_file():
                problems.append(f"{bundle['published']}/{dest}: missing from bundle")
            elif target.read_bytes() != data:
                problems.append(
                    f"{bundle['published']}/{dest}: drifted from "
                    f"{bundle['source']}/{bundle['files'].get(dest, '(tarball of tracked source)')}"
                )
        # A stale versioned artifact (e.g. the 0.2.0 tarball) must not linger
        # next to the current one.
        for extra in sorted(published.glob("*.tar.gz")):
            if extra.name not in expected:
                problems.append(
                    f"{bundle['published']}/{extra.name}: stale tarball, "
                    f"current is {tarball_name(bundle, bundle_version(root, bundle))}"
                )
        # Every relative link in the published README resolves in the bundle.
        readme = published / "README.md"
        if readme.is_file():
            for link in sorted(set(LINK_RE.findall(readme.read_text(encoding="utf-8")))):
                if "://" in link or link.startswith(("#", "mailto:")):
                    continue
                target = (published / link.split("#")[0]).resolve()
                if not target.is_file():
                    problems.append(
                        f"{bundle['published']}/README.md: dead link {link}"
                    )
    return problems


def write(root: Path = ROOT) -> list[str]:
    written: list[str] = []
    for bundle in BUNDLES:
        published = root / bundle["published"]
        expected = expected_bundle_files(root, bundle)
        for dest, data in sorted(expected.items()):
            target = published / dest
            if not target.is_file() or target.read_bytes() != data:
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(data)
                written.append(f"{bundle['published']}/{dest}")
        for extra in sorted(published.glob("*.tar.gz")):
            if extra.name not in expected:
                extra.unlink()
                written.append(f"{bundle['published']}/{extra.name} (removed, stale)")
    return written


def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    if "--write" in argv:
        for path in write():
            print(f"wrote {path}")
        print("Now regenerate the manifest: python3 scripts/gen_manifest.py")
    problems = check()
    if problems:
        print(f"FAIL ({len(problems)}):")
        for problem in problems:
            print(f"  - {problem}")
        print("Fix: python3 scripts/check_published_drift.py --write")
        return 1
    print(
        f"OK: {len(BUNDLES)} published bundle(s) match their source; "
        f"{len(ARCHIVAL)} archival README(s) accounted for"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
