"""Tests for scripts/verify_competitive_matrix.py (issue #450).

The verifier must pass on the live tree by reading VERSION and
docs/surface.json, while still checking the dated matrix against its frozen
2026-11-01 figures. Expected live values are derived from the canonical
files, never hard-coded here -- hard-coding them is the defect under test.
"""

from __future__ import annotations

import json
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class VerifyCompetitiveMatrixTests(unittest.TestCase):
    def run_verifier(self) -> subprocess.CompletedProcess:
        return subprocess.run(
            ["python3", "scripts/verify_competitive_matrix.py"],
            cwd=ROOT, capture_output=True, text=True,
        )

    def test_passes_on_live_tree(self) -> None:
        proc = self.run_verifier()
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        self.assertIn("PASS", proc.stdout)

    def test_reports_live_surface_from_canonical_source(self) -> None:
        surface = json.loads((ROOT / "docs" / "surface.json").read_text())
        version = (ROOT / "VERSION").read_text().strip()
        proc = self.run_verifier()
        self.assertIn(
            f"live (VERSION + docs/surface.json): v{version}, "
            f"{surface['tools']} tools / {surface['domains']} domains",
            proc.stdout,
        )

    def test_reports_frozen_row_separately(self) -> None:
        proc = self.run_verifier()
        self.assertIn("frozen (2026-11-01): v3.1.0, 270 tools / 27 domains",
                      proc.stdout)


if __name__ == "__main__":
    unittest.main()
