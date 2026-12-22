"""Two-server refresh/list: the estate is sydney + jnet1, never one alone."""

import json
import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))

from mem20sitemapz import cli, hosts, report, search  # noqa: E402


def _index(names, generated="2026-12-22T01:00:00-0700"):
    return {
        "schema": "mem20-sitemap-v1",
        "generated_at": generated,
        "root": "/opt/mem20",
        "roots": ["/opt/mem20"],
        "totals": {"subsystems": len(names), "files": 10 * len(names),
                   "code_lines": 100 * len(names)},
        "subsystems": [{
            "name": n, "dir": n, "category": "organ", "packaged": True,
            "version": "0.1.0", "license": None, "description": f"{n} does things",
            "readme_summary": "", "file_count": 10, "line_count": 120,
            "code_lines": 100, "test_files": 1, "languages": {"python": 100},
            "keywords": [], "entry_points": {}, "dependencies": [],
            "subdirs": [], "docs": [], "modules": [],
        } for n in names],
    }


SYDNEY = hosts.HostSpec("sydney", "100.108.196.36", "jayson@100.108.196.36", role="PRIMARY")
JNET1 = hosts.HostSpec("jnet1", "100.87.46.34", "sydney@100.87.46.34", role="sites/services")


def _results():
    return [
        hosts.HostResult(SYDNEY, True, index=_index(["mem20kilnz", "mem20ops"]),
                         binaries={}),
        hosts.HostResult(JNET1, True, index=_index(["mem20kilnz", "mem20sitez"]),
                         binaries={"mem20kilnz": ["engine/kiln"]}),
    ]


def test_default_estate_is_both_servers():
    names = [h.name for h in hosts.resolve_hosts()]
    assert names == ["sydney", "jnet1"]


def test_parse_hosts_roundtrip_and_rejects_garbage():
    parsed = hosts.parse_hosts("a=u@1.2.3.4:/opt/mem20,b=v@5.6.7.8:/srv")
    assert [(h.name, h.address, h.root) for h in parsed] == [
        ("a", "1.2.3.4", "/opt/mem20"), ("b", "5.6.7.8", "/srv")]
    with pytest.raises(ValueError):
        hosts.parse_hosts("nonsense")


def test_merge_annotates_every_entry_with_its_servers():
    merged = hosts.merge_indexes(_results())
    by_name = {e["name"]: e for e in merged["subsystems"]}
    assert by_name["mem20kilnz"]["hosts"] == ["sydney", "jnet1"]
    assert by_name["mem20kilnz"]["on_all_hosts"] is True
    assert by_name["mem20ops"]["only_on"] == "sydney"
    assert by_name["mem20sitez"]["only_on"] == "jnet1"
    assert merged["totals"] == {"subsystems": 3, "on_all_hosts": 1,
                                 "only_on": {"sydney": 1, "jnet1": 1}}
    # The Kilnz case: source on both, engine binary only on jnet1.
    details = by_name["mem20kilnz"]["host_details"]
    assert details["jnet1"]["binaries"] == ["engine/kiln"]
    assert details["sydney"]["binaries"] == []
    assert [s["status"] for s in merged["servers"]] == ["ok", "ok"]


def test_failed_server_is_reported_never_omitted():
    results = _results()
    results[1] = hosts.HostResult(JNET1, False, error="ssh: connect timeout")
    merged = hosts.merge_indexes(results)
    assert merged["servers_ok"] == 1 and merged["server_count"] == 2
    failed = next(s for s in merged["servers"] if s["name"] == "jnet1")
    assert failed["status"] == "FAILED" and "timeout" in failed["error"]
    text = hosts.render_refresh_report(merged, results)
    assert "SERVER jnet1 (100.87.46.34)" in text
    assert "FAILED" in text and "PARTIAL" in text
    # With one server down, nothing may claim ONLY-on certainty.
    assert all(e["only_on"] is None for e in merged["subsystems"])


def test_refresh_report_translates_two_servers_to_the_agent():
    results = _results()
    text = hosts.render_refresh_report(hosts.merge_indexes(results), results)
    assert "2 servers checked, 2 regenerated OK" in text
    assert "ONLY on jnet1" in text and "mem20sitez" in text
    assert "mem20kilnz: binary on jnet1: engine/kiln | NO binary on sydney" in text


def test_fetch_remote_index_regenerates_then_parses():
    payload = json.dumps(_index(["mem20kilnz"]))
    seen = {}

    def runner(cmd, **kw):
        seen["cmd"] = cmd
        return subprocess.CompletedProcess(
            cmd, 0, stdout=payload + "\n---MEM20-BINARIES---\n"
            "/opt/mem20/mem20kilnz/engine/kiln\n", stderr="build chatter")

    index, binaries = hosts.fetch_remote_index(JNET1, runner=runner)
    assert index["subsystems"][0]["name"] == "mem20kilnz"
    assert binaries == {"mem20kilnz": ["engine/kiln"]}
    remote_cmd = seen["cmd"][-1]
    assert "mem20sitemapz build" in remote_cmd  # regenerate, not just read
    assert seen["cmd"][0] == "ssh" and "sydney@100.87.46.34" in seen["cmd"]


def test_fetch_remote_index_failure_is_loud():
    def runner(cmd, **kw):
        return subprocess.CompletedProcess(cmd, 255, stdout="", stderr="Permission denied")
    with pytest.raises(RuntimeError, match="jnet1.*Permission denied"):
        hosts.fetch_remote_index(JNET1, runner=runner)


def test_search_brief_and_show_say_which_server():
    merged = hosts.merge_indexes(_results())
    entry = next(e for e in merged["subsystems"] if e["name"] == "mem20sitez")
    assert "ONLY on jnet1" in search.brief(entry)
    both = next(e for e in merged["subsystems"] if e["name"] == "mem20kilnz")
    assert "on sydney+jnet1" in search.brief(both)


def test_markdown_report_has_servers_section_and_column():
    md = report.render_markdown(hosts.merge_indexes(_results()))
    assert "## Servers" in md and "100.87.46.34" in md
    assert "| Subsystem | Servers |" in md and "ONLY jnet1" in md


def _tree(root: Path, names):
    for n in names:
        pkg = root / n
        pkg.mkdir(parents=True)
        (pkg / "mod.py").write_text("x = 1\n", encoding="utf-8")
        (pkg / "README.md").write_text(f"# {n}\n\n{n} readme.\n", encoding="utf-8")


def test_refresh_end_to_end_local_plus_remote(tmp_path, monkeypatch, capsys):
    local_root = tmp_path / "sydney-tree"
    _tree(local_root, ["mem20kilnz", "mem20ops"])
    monkeypatch.setattr(hosts, "detect_local_host", lambda hs: hs[0])
    monkeypatch.setattr(
        hosts, "fetch_remote_index",
        lambda host, timeout=300: (_index(["mem20kilnz", "mem20sitez"]),
                                   {"mem20kilnz": ["engine/kiln"]}))
    pushed = {}
    def fake_push(host, files):
        pushed[host.name] = str(files[0])
        return "dest"
    monkeypatch.setattr(hosts, "push_merged", fake_push)
    index_dir = tmp_path / "idx"
    rc = cli.main(["refresh", "--root", str(local_root), "--index-dir", str(index_dir),
                   "--no-extra-roots"])
    assert rc == 0
    out = capsys.readouterr().out
    assert "2 servers checked, 2 regenerated OK" in out
    assert "ONLY on jnet1" in out
    merged = json.loads((index_dir / "sitemap.json").read_text())
    assert merged["servers_ok"] == 2
    assert pushed == {"jnet1": str(index_dir / "sitemap.json")}
    assert next(s for s in merged["servers"] if s["name"] == "jnet1")[
        "merged_index_pushed_to"] == "dest"


def test_refresh_partial_failure_exit_code_and_honesty(tmp_path, monkeypatch, capsys):
    local_root = tmp_path / "tree"
    _tree(local_root, ["mem20ops"])
    monkeypatch.setattr(hosts, "detect_local_host", lambda hs: hs[0])

    def boom(host, timeout=300):
        raise RuntimeError("jnet1 (100.87.46.34): Permission denied")
    monkeypatch.setattr(hosts, "fetch_remote_index", boom)
    rc = cli.main(["refresh", "--root", str(local_root),
                   "--index-dir", str(tmp_path / "idx"), "--no-extra-roots", "--no-push"])
    assert rc == 3
    out = capsys.readouterr().out
    assert "FAILED" in out and "PARTIAL" in out


def test_list_is_a_directory_without_searching(tmp_path, capsys):
    index_dir = tmp_path / "idx"
    index_dir.mkdir()
    (index_dir / "sitemap.json").write_text(
        json.dumps(hosts.merge_indexes(_results())), encoding="utf-8")
    assert cli.main(["list", "--index-dir", str(index_dir)]) == 0
    out = capsys.readouterr().out
    assert "ESTATE DIRECTORY - 3 subsystems" in out
    assert "server jnet1 (100.87.46.34): OK" in out
    assert "ONLY on jnet1" in out and "mem20sitez" in out
    # Machine view + filters.
    assert cli.main(["dir", "--index-dir", str(index_dir), "--json",
                     "--only-on", "jnet1"]) == 0
    payload = json.loads(capsys.readouterr().out)
    assert [e["name"] for e in payload["subsystems"]] == ["mem20sitez"]
    assert payload["subsystems"][0]["hosts"] == ["jnet1"]
    assert payload["servers_ok"] == 2


def test_list_warns_on_single_server_index(tmp_path, capsys):
    index_dir = tmp_path / "idx"
    index_dir.mkdir()
    (index_dir / "sitemap.json").write_text(json.dumps(_index(["mem20ops"])),
                                           encoding="utf-8")
    assert cli.main(["list", "--index-dir", str(index_dir)]) == 0
    out = capsys.readouterr().out
    assert "SINGLE-SERVER" in out and "sitemap refresh" in out


def test_probe_binaries_local_finds_engine_executables(tmp_path):
    engine = tmp_path / "mem20kilnz" / "engine"
    engine.mkdir(parents=True)
    kiln = engine / "kiln"
    kiln.write_text("#!/bin/sh\n", encoding="utf-8")
    kiln.chmod(0o755)
    (tmp_path / "mem20kilnz" / "mod.py").write_text("x = 1\n", encoding="utf-8")
    assert hosts.probe_binaries_local(tmp_path) == {"mem20kilnz": ["engine/kiln"]}


def test_remote_command_prefers_installed_sitemap_over_tree_source():
    # jnet1's tree sitemapz source is unreadable by the refresh login;
    # the installed copy in the login's home must win.
    cmd = hosts.remote_refresh_command(JNET1)
    assert cmd.index("~/.local/bin/sitemap") < cmd.index("mem20sitemapz/src")


def test_build_survives_unwritable_root_sitemap_md(tmp_path):
    # Root-owned tree (jnet1): SITEMAP.md at the root cannot be written.
    # The build must still succeed and land the markdown in the index dir.
    root = tmp_path / "tree"
    _tree(root, ["mem20ops"])
    (root / "SITEMAP.md").mkdir()  # write_text on a directory raises OSError
    index_dir = tmp_path / "idx"
    rc = cli.main(["build", "--root", str(root), "--index-dir", str(index_dir),
                   "--no-extra-roots"])
    assert rc == 0
    assert (index_dir / "sitemap.json").is_file()
    assert (index_dir / "SITEMAP.md").is_file()
