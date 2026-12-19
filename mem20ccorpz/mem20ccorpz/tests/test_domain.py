"""Domain tests for mem20ccorpz Wave 0: registry, lint, surface, checklist."""
import importlib

from mem20ccorpz import domain as d


def _m():
    return importlib.import_module("mem20ccorpz.domain")


def _write_pkg(root, name, body):
    pkg = root / name
    pkg.mkdir(parents=True)
    (pkg / "__init__.py").write_text("", encoding="utf-8")
    (pkg / "domain.py").write_text(body, encoding="utf-8")
    (pkg / "runtime.py").write_text("# runtime\n", encoding="utf-8")
    return pkg


def test_registry_empty_in_wave_0():
    # Wave 0 moved no members. Wave 1 homed the first two; Wave 2 homed
    # six more; the registry now lists exactly the eight, and nothing else.
    assert [m["name"] for m in d.list_members()] == [
        "mem20assetremixstudioz",
        "mem20audiovoiceandmusicpipelinez",
        "mem20dynamicnarrativeenginez",
        "mem20dynamicquestrewardcomposerz",
        "mem20executablegameconceptandscopepipelinez",
        "mem20gamebalancesimulatorz",
        "mem20productionplanningandtaskorchestrationpipelinez",
        "mem20rigginganimationandmotionpipelinez",
    ]
    assert d.member_record("mem20nosuchmemberz") is None
    assert d.member_record("mem20gamebalancesimulatorz")["kind"] == "member"


def test_registry_discovers_a_members_dir(tmp_path):
    members = tmp_path / "members"
    _write_pkg(members, "mem20alphaz", "def alpha():\n    return 1\n")
    found = d.list_members(members)
    assert [m["name"] for m in found] == ["mem20alphaz"]
    assert d.member_record("mem20alphaz", members)["kind"] == "member"
    assert d.member_record("mem20bravoz", members) is None


def test_hash_normalises_the_package_name(tmp_path):
    a = _write_pkg(tmp_path / "a", "mem20alphaz", 'NAME = "mem20alphaz"\n\n\ndef alpha():\n    return 1\n')
    b = _write_pkg(tmp_path / "b", "mem20bravoz", 'NAME = "mem20bravoz"\n\n\ndef alpha():\n    return 1\n')
    assert d.implementation_hash(a) == d.implementation_hash(b)


def test_hash_differs_for_different_implementations(tmp_path):
    a = _write_pkg(tmp_path / "a", "mem20alphaz", "def alpha():\n    return 1\n")
    b = _write_pkg(tmp_path / "b", "mem20bravoz", "def alpha():\n    return 2\n")
    assert d.implementation_hash(a) != d.implementation_hash(b)


def test_lint_finds_identical_twins_and_passes_distinct(tmp_path):
    _write_pkg(tmp_path / "a", "mem20alphaz", "def alpha():\n    return 1\n")
    _write_pkg(tmp_path / "b", "mem20bravoz", "def alpha():\n    return 1\n")
    _write_pkg(tmp_path / "c", "mem20charliez", "def alpha():\n    return 2\n")
    r = d.lint_duplicates([tmp_path])
    assert r["ok"] is False
    assert r["checked"] == 3
    assert len(r["duplicates"]) == 1
    assert sorted(r["duplicates"][0]["homes"]) == sorted(
        [str(tmp_path / "a" / "mem20alphaz"), str(tmp_path / "b" / "mem20bravoz")])


def test_lint_ignores_init_only_shim_dirs(tmp_path):
    for side in ("a", "b"):
        pkg = tmp_path / side / "mem20shimz"
        pkg.mkdir(parents=True)
        (pkg / "__init__.py").write_text('"""Root package shim."""\n', encoding="utf-8")
    r = d.lint_duplicates([tmp_path])
    assert r["checked"] == 0
    assert r["ok"] is True
    assert r["duplicates"] == []


def test_surface_map_counts_real_registrations():
    sm = d.surface_map("ags-simz")
    assert sm["toolchest_mentions"] > 0
    assert sm["sitemap_mentions"] > 0
    assert sm["gateway_registered"] is True
    assert sm["mcp_tools_present"] is True
    assert sm["mcp_admitted"] is True


def test_surface_map_has_all_keys_for_ccorpz():
    sm = d.surface_map("mem20ccorpz")
    assert set(sm) == {
        "name", "toolchest_mentions", "sitemap_mentions",
        "sitemap_md_mentions", "gateway_registered", "mcp_tools_present",
        "mcp_admitted",
    }
    assert sm["name"] == "mem20ccorpz"
    assert sm["mcp_tools_present"] is True


def test_absorb_checklist_on_a_real_absorbed_member():
    c = d.absorb_checklist("mem20dynamicnarrativeenginez")
    assert c["member"] == "mem20dynamicnarrativeenginez"
    assert len(c["homes"]) == 1
    # Wave 2 moved the member out of the candy-absorbed entry into its
    # Corps home; the plain name still resolves there via the finder.
    assert "mem20ccorpz/mem20ccorpz/members/mem20dynamicnarrativeenginez" in c["homes"][0]
    items = c["items"]
    assert items["code_present"] is True
    assert items["cli_present"] is True
    assert items["readme_present"] is True
    assert items["domain_present"] is True
    assert items["mcp_tools"] is True
    assert items["mcp_admitted"] is True
    assert items["toolchest_entry"] is True
    assert items["sitemap_entry"] is True
    assert items["original_removed"] is True
    assert items["single_copy"] is True
    # Wave 2: the gateway lists hosts only, so a member's gateway coverage
    # is its host's entry — mem20ccorpz is registered, and every other
    # item is True, so this member now passes the whole checklist.
    assert items["gateway_entry"] is True
    assert c["ok"] is True


def test_absorb_checklist_gateway_entry_is_the_host(tmp_path):
    """A Corps member's gateway entry is the mem20ccorpz host entry, not
    a per-member entry (the gateway lists hosts only)."""
    member = "mem20alphaz"
    home = tmp_path / "mem20ccorpz" / "mem20ccorpz" / "members" / member
    home.mkdir(parents=True)
    (home / "__init__.py").write_text("")
    (home / "domain.py").write_text("def x():\n    return 1\n")
    (home / "__main__.py").write_text("")
    (home / "README.md").write_text("# alpha\n")
    gw = tmp_path / "gateway"
    gw.mkdir()
    (gw / "mem20_gateway.py").write_text('"mem20ccorpz": {}', encoding="utf-8")
    (tmp_path / "mcp" / "tools").mkdir(parents=True)
    (tmp_path / "mcp" / "tools" / f"{member}_tools.py").write_text("")
    (tmp_path / "mcp" / "server.py").write_text(member, encoding="utf-8")
    (tmp_path / "toolchest").mkdir()
    (tmp_path / "toolchest" / "inventory.json").write_text(member, encoding="utf-8")
    (tmp_path / ".sitemap").mkdir()
    (tmp_path / ".sitemap" / "sitemap.json").write_text(member, encoding="utf-8")
    c = d.absorb_checklist(member, tmp_path)
    assert c["items"]["gateway_entry"] is True
    assert c["ok"] is True
    # Without the host in the gateway, the same member fails that item.
    (gw / "mem20_gateway.py").write_text('"mem20otherz": {}', encoding="utf-8")
    assert d.absorb_checklist(member, tmp_path)["items"]["gateway_entry"] is False


def test_original_removed_ignores_stale_bytecode_husk(tmp_path):
    """A leftover dir with only __pycache__/*.pyc (no .py, no __init__.py)
    is not a second copy: the live tree has exactly this husk for
    mem20dynamicnarrativeenginez while the checkout has none."""
    member = "mem20alphaz"
    home = tmp_path / "candy" / "absorbed" / f"mem20enginez__{member}" / member
    home.mkdir(parents=True)
    (home / "__init__.py").write_text("")
    (home / "domain.py").write_text("def x():\n    return 1\n")
    husk = tmp_path / member / member / "__pycache__"
    husk.mkdir(parents=True)
    (husk / "domain.cpython-314.pyc").write_bytes(b"\x00\x01")
    c = d.absorb_checklist(member, tmp_path)
    assert c["homes"] == [str(home)]
    assert c["items"]["original_removed"] is True
    assert c["items"]["single_copy"] is True


def test_original_removed_false_when_source_remains(tmp_path):
    member = "mem20alphaz"
    home = tmp_path / "candy" / "absorbed" / f"mem20enginez__{member}" / member
    home.mkdir(parents=True)
    (home / "__init__.py").write_text("")
    (home / "domain.py").write_text("def x():\n    return 1\n")
    orig = tmp_path / member / member
    orig.mkdir(parents=True)
    (orig / "__init__.py").write_text("")
    (orig / "domain.py").write_text("def x():\n    return 1\n")
    c = d.absorb_checklist(member, tmp_path)
    assert c["items"]["original_removed"] is False
    assert c["items"]["single_copy"] is False


def test_absorb_checklist_on_a_name_that_does_not_exist():
    c = d.absorb_checklist("mem20nosuchmemberz")
    assert c["homes"] == []
    assert c["items"]["code_present"] is False
    assert c["items"]["domain_present"] is False
    assert c["items"]["single_copy"] is False
    assert c["ok"] is False


def test_corps_report_has_six_peers():
    m = _m()
    rep = m.corps_report()
    assert set(rep["peers"]) == {
        "studio_host", "sim_host", "pipe_host",
        "lab_host", "engine_host", "dream_host",
    }
    for key, peer in rep["peers"].items():
        assert "ok" in peer and "subsystem" in peer, key
    # dream_host is in-repo and must be healthy. sim/engine call
    # mem20muse.ags.* and lab_host's ags-simz member does too: healthy
    # where mem20muse is seated, otherwise the failure must name it (lab
    # via its unhealthy member list) rather than fail silently.
    assert rep["peers"]["dream_host"]["ok"] is True
    for key in ("sim_host", "engine_host"):
        peer = rep["peers"][key]
        if not peer["ok"]:
            assert "mem20muse" in peer["error"], (key, peer)
    lab = rep["peers"]["lab_host"]
    if not lab["ok"]:
        assert set(lab["unhealthy"]) <= {"ags-simz"}, lab
    # studio_host and pipe_host likewise report the estate state honestly
    # instead of hiding it, so only structure is asserted here.
    assert rep["peers"]["studio_host"]["subsystem"] == "ags-studioz"
    assert rep["peers"]["pipe_host"]["subsystem"] == "ags-pipelinez"


def test_probe_matches_report():
    m = _m()
    assert m.probe()["checks"].keys() == m.corps_report()["peers"].keys()


def test_estate_context_real_integrations(tmp_path):
    m = _m()
    ctx = m.estate_context(tmp_path / "store")
    assert ctx["engine_status_checked"] is True
    assert ctx["work_recorded"] is True
    assert ctx["path_scripts"] >= 0
    assert "inventory_keys" in ctx
    assert isinstance(ctx["focus_score"], float)
    assert ctx["sitemap_skips_cache"] is True
    assert ctx["peer_count"] == 6
    assert len(ctx["checks"]) == 6
