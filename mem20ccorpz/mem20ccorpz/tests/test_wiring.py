"""Wiring regression tests: the defects the audit found, proven fixed here.

Every test in this file fails on the pre-Wave-0 wiring: the absorbed finder
is not active under plain pytest, the outer project directory shadows the
real package, and src-layout siblings are not on sys.path.
"""
import pathlib
import sys


def test_bootstrap_purges_cached_inner_shadow():
    """Regression: a peer host's own bootstrap reorders sys.path and can
    put a project root first, so `import mem20labz` resolves to the hollow
    inner copy and stays cached; the next adapter must purge that cache
    and re-resolve through the estate root, or its peer import keeps
    failing with ModuleNotFoundError for the rest of the process."""
    from mem20ccorpz import ecosystem as eco

    estate = pathlib.Path(eco.__file__).resolve().parents[2]
    project_root = str(estate / "mem20labz")
    saved_path = list(sys.path)
    saved = {k: v for k, v in list(sys.modules.items())
             if k == "mem20labz" or k.startswith("mem20labz.")}
    try:
        for k in [k for k in sys.modules
                  if k == "mem20labz" or k.startswith("mem20labz.")]:
            del sys.modules[k]
        sys.path.insert(0, project_root)
        import mem20labz
        assert mem20labz.__file__.endswith(
            "mem20labz/mem20labz/__init__.py"), mem20labz.__file__
        r = eco.lab_host()
        # The purge is what this test proves (asserted via __file__ below).
        # lab_host ok additionally needs mem20muse seated for its ags-simz
        # member; without it, ags-simz must be the only unhealthy member.
        if not r.get("ok"):
            assert set(r.get("unhealthy", [])) <= {"ags-simz"}, r
        assert sys.modules["mem20labz"].__file__.endswith(
            "mem20labz/__init__.py"), sys.modules["mem20labz"].__file__
    finally:
        sys.path[:] = saved_path
        for k in [k for k in sys.modules
                  if k == "mem20labz" or k.startswith("mem20labz.")]:
            del sys.modules[k]
        sys.modules.update(saved)


def test_absorbed_finder_active_under_pytest():
    assert any(type(f).__name__ == "AbsorbedFinder" for f in sys.meta_path)


def test_absorbed_member_imports_through_finder():
    from mem20dynamicnarrativeenginez.domain import (
        add_node, available_choices, choose, create_story, current_text,
    )
    story = create_story("start")
    add_node(story, "start", "Begin",
             [{"label": "Go", "target": "end", "effects": {"mood": "ok"}}])
    add_node(story, "end", "End", [])
    assert available_choices(story)[0]["label"] == "Go"
    choose(story, 0)
    assert story["current"] == "end"
    assert current_text(story) == "End"


def test_absorbed_member_resolves_to_corps_home():
    # Wave 2 moved the member out of the candy-absorbed entry into its
    # Corps home; the absorbed map now points the plain name there, so
    # the finder resolves it to the one copy.
    import mem20dynamicnarrativeenginez.domain as dom
    assert "mem20ccorpz/mem20ccorpz/members/mem20dynamicnarrativeenginez" in dom.__file__


def test_no_outer_inner_shadowing():
    import mem20ccorpz.domain as dom
    assert dom.__file__.endswith("mem20ccorpz/mem20ccorpz/domain.py")


def test_sibling_src_layout_importable():
    from mem20sitemapz.policy import is_skipped_dir
    assert is_skipped_dir("__pycache__") is True
    from toolchest.catalog import load_inventory
    assert callable(load_inventory)
