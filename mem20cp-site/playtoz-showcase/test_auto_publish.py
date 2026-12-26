#!/usr/bin/env python3
import json, os, shutil, tempfile, unittest
import auto_publish as ap

CH3 = """
## Chapter Three: The Platform of Returned Things

Ines found the platform at 12:07, where Ticket sat beside a bench of
lost umbrellas, gloves, and one small brass lantern still warm. """ + \
    " ".join(["The tram waited while the small hours sorted what people "
              "meant to keep from what they only feared to lose."] * 30) + """

A woman took back her umbrella and laughed at the rain that had
waited forty years to be forgiven by somebody carrying it home.

A boy took back his glove, still warm, and waved at the tram with
the hand that had been cold since the winter he stopped waving.

Ticket stood up, and Ines drove the returned things home by streets
that existed only for people ready to receive them again at dawn.

*— End of Chapter Three*
"""


class AutoPublish(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.src = os.path.join(self.tmp, "src")
        self.show = os.path.join(self.tmp, "show")
        shutil.copytree(ap.DEFAULT_SOURCE, self.src)
        # Fixture baseline is chapters One-Two published, even
        # after a real Chapter Three lands in the source.
        md = os.path.join(self.src,
                          "THE-CARTOGRAPHER-OF-SMALL-HOURS.md")
        text = open(md, encoding="utf-8").read()
        cut = text.find("\n## Chapter Three:")
        if cut > 0:
            open(md, "w", encoding="utf-8").write(text[:cut] + "\n")
        for f in ("the-cartographer-of-small-hours-chapter-"
                  "three-PRIVATE.pdf", ".publish-hold-until"):
            q = os.path.join(self.src, f)
            if os.path.exists(q):
                os.remove(q)
        os.makedirs(self.show)
        for f in ("works.json", "cartographer-cover.webp", "index.html"):
            shutil.copy(os.path.join(ap.HERE, f), self.show)

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def test_real_state_no_op(self):
        # Real source may carry an unpublished chapter held
        # for the shutout; sequence must be valid, no
        # violations, new chapters only past published ones.
        works, chapters, new, v = ap.plan(ap.DEFAULT_SOURCE, ap.HERE)
        ns = [c["n"] for c in chapters]
        self.assertEqual(ns, list(range(1, len(ns) + 1)))
        self.assertEqual(v, [])
        self.assertTrue(all(c["n"] > 2 for c in new))

    def test_new_chapter_dry_run_then_apply(self):
        with open(os.path.join(self.src, "THE-CARTOGRAPHER-OF-SMALL-HOURS.md"),
                  "a", encoding="utf-8") as f:
            f.write(CH3)
        open(os.path.join(
            self.src, "the-cartographer-of-small-hours-chapter-three-PRIVATE.pdf"),
            "wb").write(b"%PDF-fake" + b"x" * 2000)
        works, chapters, new, v = ap.plan(self.src, self.show)
        self.assertEqual(([c["n"] for c in new], v), ([3], []))
        w = ap.apply(self.src, self.show, works, chapters, today="2026-12-25")
        self.assertIn("One–Three", w["status"])
        self.assertEqual(len(w["pdfs"]), 3)
        self.assertTrue(os.path.isfile(os.path.join(
            self.show, "the-cartographer-of-small-hours-chapter-three.pdf")))
        # Idempotent: re-plan sees nothing new.
        _, _, new2, v2 = ap.plan(self.src, self.show)
        self.assertEqual((new2, v2), ([], []))
        self.assertEqual(ap.check_public_clean(
            [os.path.join(self.show, "works.json")]), [])

    def test_private_material_fail_closed(self):
        with open(os.path.join(self.src, "THE-CARTOGRAPHER-OF-SMALL-HOURS.md"),
                  "a", encoding="utf-8") as f:
            f.write(CH3.replace("returned things",
                                "different" + " from yesterday"))
        open(os.path.join(
            self.src, "the-cartographer-of-small-hours-chapter-three-PRIVATE.pdf"),
            "wb").write(b"%PDF-fake" + b"x" * 2000)
        _, _, new, v = ap.plan(self.src, self.show)
        self.assertTrue(any(x.startswith("private-material") for x in v), v)

    def test_missing_pdf_fail_closed(self):
        with open(os.path.join(self.src, "THE-CARTOGRAPHER-OF-SMALL-HOURS.md"),
                  "a", encoding="utf-8") as f:
            f.write(CH3)
        _, _, _, v = ap.plan(self.src, self.show)
        self.assertIn("chapter-pdf-missing:ch3", v)

    def test_default_source_is_private_books(self):
        self.assertTrue(ap.DEFAULT_SOURCE.endswith(
            os.path.join("mem20cp-books", "playtoz-showcase")))
        self.assertTrue(os.path.isfile(os.path.join(
            ap.DEFAULT_SOURCE, "THE-CARTOGRAPHER-OF-SMALL-HOURS.md")))

    def test_missing_source_fail_closed_no_crash(self):
        rc = ap.main(["--source", os.path.join(self.tmp, "gone"),
                      "--showcase", self.show])
        self.assertEqual(rc, 1)

    def test_ledger_no_duplicate(self):
        r = {"chapters_sha256": "abc123", "chapters": [1, 2]}
        self.assertTrue(ap.ledger_append(self.show, r))
        self.assertFalse(ap.ledger_append(self.show, r))


if __name__ == "__main__":
    unittest.main()
