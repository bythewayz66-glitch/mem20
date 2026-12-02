"""Hermetic tests for the mem20ccorpz Wave 0 scaffold slice."""

from __future__ import annotations

import unittest


class TestBranding(unittest.TestCase):
    def test_version_present(self):
        import mem20ccorpz as pkg
        self.assertTrue(pkg.__version__)
        self.assertIsInstance(pkg.__version__, str)

    def test_members_registry_empty_in_wave_0(self):
        # Wave 0 moved no members: an empty registry was the honest state
        # then. Wave 1 homed the first two members and Wave 2 six more, one
        # at a time through the done gate — the registry now lists exactly
        # the eight homed members, sorted.
        import mem20ccorpz as pkg
        self.assertEqual(pkg.MEMBERS, (
            "mem20assetremixstudioz",
            "mem20audiovoiceandmusicpipelinez",
            "mem20dynamicnarrativeenginez",
            "mem20dynamicquestrewardcomposerz",
            "mem20executablegameconceptandscopepipelinez",
            "mem20gamebalancesimulatorz",
            "mem20productionplanningandtaskorchestrationpipelinez",
            "mem20rigginganimationandmotionpipelinez",
        ))
        self.assertIsInstance(pkg.MEMBERS, tuple)


class TestCli(unittest.TestCase):
    def test_version_flag(self):
        from mem20ccorpz import cli
        self.assertEqual(cli.main(["--version"]), 0)

    def test_members_flag(self):
        from mem20ccorpz import cli
        self.assertEqual(cli.main(["--members"]), 0)


if __name__ == "__main__":
    unittest.main()
