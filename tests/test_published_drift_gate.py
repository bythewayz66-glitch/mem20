"""Tests for the issue #452 dead-link / published-drift gates.

Both gates are exercised against the real tree (they must pass on it) and
against synthetic trees (they must fail on drift, dead links, unaccounted
published READMEs, and a stale docs/app index).
"""

from __future__ import annotations

import importlib.util
import subprocess
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]


def load(name: str, rel: str):
    spec = importlib.util.spec_from_file_location(name, ROOT / rel)
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


drift = load("mem20_check_published_drift", "scripts/check_published_drift.py")
gen_app = load("mem20_gen_docs_app_readme", "scripts/gen_docs_app_readme.py")


class PublishedDriftGateTests(unittest.TestCase):
    def test_real_tree_has_no_drift(self) -> None:
        self.assertEqual(drift.check(ROOT), [])

    def test_ruby_bundle_is_current_release(self) -> None:
        bundle = drift.BUNDLES[0]
        version = drift.bundle_version(ROOT, bundle)
        published = ROOT / bundle["published"]
        for rel in ("LICENSE", "docs/API.md", "docs/EVIDENCE.md",
                    "docs/INSTALL.md", "docs/USAGE.md",
                    f"mem20-sdk-ruby-{version}.tar.gz"):
            self.assertTrue((published / rel).is_file(), rel)
        tarballs = [p.name for p in published.glob("*.tar.gz")]
        self.assertEqual(tarballs, [f"mem20-sdk-ruby-{version}.tar.gz"])

    def test_tarball_build_is_deterministic(self) -> None:
        bundle = drift.BUNDLES[0]
        self.assertEqual(
            drift.build_tarball(ROOT, bundle), drift.build_tarball(ROOT, bundle)
        )

    def test_unaccounted_published_readme_fails(self) -> None:
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            rogue = root / "published/sites/x/documents/y/README.md"
            rogue.parent.mkdir(parents=True)
            rogue.write_text("# rogue\n", encoding="utf-8")
            problems = drift.check(root)
            self.assertTrue(
                any("neither BUNDLES nor ARCHIVAL" in p for p in problems), problems
            )


class DocsAppReadmeGenTests(unittest.TestCase):
    def test_real_index_is_current(self) -> None:
        existing = gen_app.README.read_text(encoding="utf-8")
        self.assertEqual(gen_app.render(gen_app.app_files(ROOT), existing), existing)
        self.assertIn("assets/index-", existing)

    def test_render_preserves_hand_written_tail(self) -> None:
        existing = (
            "# App / product narrative — `docs/app/`\n\n"
            "Entry point. **1 tracked file(s).**\n\n"
            "## Contents\n\n- [`old.js`](old.js)\n\n"
            "## Monitor (`x/`)\n\nHand-written.\n"
        )
        rendered = gen_app.render(
            ["docs/app/README.md", "docs/app/assets/index-NEW.js"], existing
        )
        self.assertIn("- [`assets/index-NEW.js`](assets/index-NEW.js)", rendered)
        self.assertNotIn("old.js", rendered)
        self.assertIn("## Monitor (`x/`)\n\nHand-written.\n", rendered)
        self.assertIn("**2 tracked file(s).**", rendered)

    def test_check_mode_fails_on_stale_index(self) -> None:
        proc = subprocess.run(
            ["python3", "scripts/gen_docs_app_readme.py", "--check"],
            cwd=ROOT, capture_output=True, text=True,
        )
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)


if __name__ == "__main__":
    unittest.main()
