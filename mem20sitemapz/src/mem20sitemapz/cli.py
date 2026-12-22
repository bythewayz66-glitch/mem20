"""Command line entry point: /sitemap and friends."""

from __future__ import annotations

import argparse
import json
import os
import sys
import time
from pathlib import Path

from . import hosts as hosts_mod
from . import report, search as search_mod, snapshot as snapshot_mod, watch as watch_mod
from . import index as index_mod
from .index import scan, scan_extra
from .policy import SCHEMA

DEFAULT_ROOT = Path("/opt/mem20")
DEFAULT_INDEX_DIR = Path("/opt/mem20/.sitemap")
DEFAULT_DB = Path("/root/.local/share/opencode/opencode.db")
# Roots outside the monorepo that belong in the index anyway. /sb is a real tool
# that deliberately does not live under /opt/mem20, and an index that cannot
# find it is worse than useless - it looks complete.
DEFAULT_EXTRA_ROOTS = [Path("/sb")]


def _index_paths(index_dir: Path) -> tuple[Path, Path, Path]:
    return (
        index_dir / "sitemap.json",
        index_dir / "SITEMAP.md",
        index_dir / "snapshot.json",
    )


def _load_index(index_dir: Path, quiet: bool = False) -> dict:
    json_path, md_path, _ = _index_paths(index_dir)
    if not json_path.is_file():
        if not quiet:
            print(f"no index at {json_path}; run: sitemap build", file=sys.stderr)
        raise SystemExit(2)
    return json.loads(json_path.read_text(encoding="utf-8"))


def _autodetect_targets() -> list[int]:
    from . import procinfo

    table = procinfo.process_table()
    mine = procinfo.ancestor_matching(os.getpid(), watch_mod.AGENT_COMM_NAMES)
    chain = set(procinfo.ppid_chain(os.getpid()))
    found = []
    for pid, info in sorted(table.items()):
        if info.comm not in watch_mod.AGENT_COMM_NAMES:
            continue
        if pid in chain:
            continue
        if not info.tty_path():
            continue
        try:
            cmdline = (Path("/proc") / str(pid) / "cmdline").read_bytes().decode(
                "utf-8", "replace"
            )
        except OSError:
            continue
        if "serve" in cmdline.split("\0"):
            continue
        found.append(pid)
    return found


def _build_index(root: Path, depth: int, extra_roots: list[Path], verbose: bool = False) -> tuple[dict, list[str]]:
    """Scan one server's tree (plus its outside roots) into an index dict."""
    index = scan(root, max_depth=depth)
    added: list[str] = []
    for extra in extra_roots:
        entries = scan_extra(extra, max_depth=depth)
        if not entries:
            if verbose:
                print(f"extra root {extra} produced no entry; skipped", file=sys.stderr)
            continue
        index["subsystems"].extend(entries)
        added.append(str(extra))
        if verbose:
            for entry in entries:
                print(
                    f"extra root {extra} -> {entry['name']} "
                    f"({entry['file_count']} files, {entry['code_lines']} code lines)",
                    file=sys.stderr,
                )
    if added:
        index["roots"] = [str(root), *added]
        # Totals must describe everything the index actually contains, or the
        # report would claim a smaller estate than the one it is describing.
        _retotal(index)
    return index, added


def cmd_build(args: argparse.Namespace) -> int:
    root = Path(args.root)
    if not root.is_dir():
        print(f"root not found: {root}", file=sys.stderr)
        return 2
    index, added = _build_index(root, args.depth, _extra_roots(args), args.verbose)

    index_dir = Path(args.index_dir)
    index_dir.mkdir(parents=True, exist_ok=True)
    json_path, md_path, _ = _index_paths(index_dir)
    json_path.write_text(json.dumps(index, indent=2, sort_keys=True), encoding="utf-8")
    # The tree may be root-owned (jnet1's /opt/mem20 is, and the refresh
    # login cannot write its SITEMAP.md). The index JSON is the product;
    # the markdown falls back to the index dir instead of crashing the
    # build after the JSON already landed.
    root_md = root / "SITEMAP.md"
    try:
        root_md.write_text(report.render_markdown(index), encoding="utf-8")
    except OSError:
        md_path.write_text(report.render_markdown(index), encoding="utf-8")
        root_md = md_path
    print(report.render_terminal(index))
    if added:
        print(f"extra roots {' '.join(added)}")
    print(f"wrote {json_path}")
    print(f"wrote {root_md}")
    return 0


def _retotal(index: dict) -> None:
    """Recompute index totals from the subsystems actually present.

    Needed once outside roots are merged in: the totals ``scan`` produced
    described the monorepo alone, and leaving them alone would make the report
    claim a smaller estate than the index holds.
    """
    subsystems = index.get("subsystems", [])
    totals = index.setdefault("totals", {})
    totals["subsystems"] = len(subsystems)
    totals["files"] = sum(entry.get("file_count", 0) for entry in subsystems)
    totals["lines"] = sum(entry.get("line_count", 0) for entry in subsystems)
    totals["code_lines"] = sum(entry.get("code_lines", 0) for entry in subsystems)
    totals["languages"] = index_mod._merge_languages(
        [entry.get("languages", {}) for entry in subsystems]
    )
    totals["categories"] = index_mod._count_by(subsystems, "category")


def _extra_roots(args: argparse.Namespace) -> list[Path]:
    """Resolve which outside roots to index.

    ``--extra-root`` may be given more than once and replaces the defaults, so a
    caller can point the build at a scratch project instead. ``--no-extra-roots``
    drops them entirely for a pure monorepo scan.
    """
    if getattr(args, "no_extra_roots", False):
        return []
    raw = getattr(args, "extra_root", None)
    if raw:
        return [Path(item) for item in raw]
    return list(DEFAULT_EXTRA_ROOTS)


def cmd_search(args: argparse.Namespace) -> int:
    index = _load_index(Path(args.index_dir))
    hits = search_mod.search(index, args.query, limit=args.limit)
    if not hits:
        print(f"no match for {args.query!r}")
        return 1
    if args.json:
        print(json.dumps([{"score": h["score"], **{k: v for k, v in h["entry"].items()}} for h in hits], indent=2, sort_keys=True))
        return 0
    print(f"{len(hits)} match(es) for {args.query!r}\n")
    for hit in hits:
        entry = hit["entry"]
        print(f"[{hit['score']:>6}] {search_mod.brief(entry)}")
    return 0


def cmd_show(args: argparse.Namespace) -> int:
    index = _load_index(Path(args.index_dir))
    entry = search_mod.find(index, args.name)
    if entry is None:
        print(f"no subsystem matching {args.name!r}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps(entry, indent=2, sort_keys=True))
        return 0
    print(f"name         {entry['name']}")
    print(f"dir          {entry['dir']}")
    if entry.get("hosts"):
        tag = search_mod.server_tag(entry)
        print(f"servers      {tag} ({', '.join(entry['hosts'])})")
        for host_name, detail in sorted((entry.get("host_details") or {}).items()):
            binaries = ", ".join(detail.get("binaries") or []) or "no engine/bin binary"
            print(
                f"  on {host_name:<10} {detail.get('address')} files={detail.get('file_count')} "
                f"code_lines={detail.get('code_lines')} binaries: {binaries}"
            )
    elif index.get("servers"):
        print("servers      (not annotated; rerun: sitemap refresh)")
    else:
        print("servers      single-server index; run `sitemap refresh` for both servers")
    if entry.get("external"):
        # A reader who sees an outside path and is not told it is outside will
        # assume it sits under the monorepo and go looking in the wrong place.
        print(f"location     OUTSIDE the monorepo (indexed as an extra root: {entry['external_root']})")
    print(f"category     {entry['category']}")
    print(f"packaged     {entry['packaged']}")
    print(f"version      {entry.get('version')}")
    print(f"license      {entry.get('license')}")
    print(f"description  {entry.get('description') or '-'}")
    print(f"readme       {entry.get('readme_summary') or '-'}")
    print(f"files        {entry['file_count']}  lines {entry['line_count']}  tests {entry['test_files']}")
    print(f"languages    " + ", ".join(f"{k}:{v}" for k, v in entry.get("languages", {}).items()))
    print(f"keywords     {', '.join(entry.get('keywords') or []) or '-'}")
    print(f"entry_points " + (", ".join(f"{k}={v}" for k, v in sorted(entry.get("entry_points", {}).items())) or "-"))
    print(f"deps         {', '.join(entry.get('dependencies') or []) or '-'}")
    print(f"subdirs      {', '.join(entry.get('subdirs') or []) or '-'}")
    print(f"docs         {', '.join(entry.get('docs') or []) or '-'}")
    print(f"modules      {', '.join(entry.get('modules') or []) or '-'}")
    return 0



def _writable_index_dir(preferred: Path) -> Path:
    """Preferred index dir, falling back to the login's home if unwritable."""
    try:
        preferred.mkdir(parents=True, exist_ok=True)
        probe = preferred / ".write-probe"
        probe.write_text("ok", encoding="utf-8")
        probe.unlink()
        return preferred
    except OSError:
        fallback = Path.home() / ".local" / "share" / "mem20sitemapz" / "merged"
        fallback.mkdir(parents=True, exist_ok=True)
        return fallback


def cmd_refresh(args: argparse.Namespace) -> int:
    """Regenerate EVERY server's index and merge them, annotated per server.

    The estate lives on two servers; an index from one alone looks complete
    and is not. A server that cannot be reached is reported FAILED in the
    output and in sitemap.json, never silently omitted.
    """
    try:
        hosts = hosts_mod.resolve_hosts(args.host)
    except ValueError as exc:
        print(str(exc), file=sys.stderr)
        return 2
    local = None if args.no_local else hosts_mod.detect_local_host(hosts)
    results: list[hosts_mod.HostResult] = []
    for host in hosts:
        if local is not None and host.name == local.name:
            root = Path(args.root) if args.root else Path(host.root)
            if not root.is_dir():
                results.append(hosts_mod.HostResult(host, False, error=f"root not found: {root}"))
                continue
            try:
                index, _added = _build_index(root, args.depth, _extra_roots(args), args.verbose)
                binaries = hosts_mod.probe_binaries_local(root)
                results.append(hosts_mod.HostResult(host, True, index=index, binaries=binaries))
            except Exception as exc:  # report, never hide a failed server
                results.append(hosts_mod.HostResult(host, False, error=f"local build failed: {exc}"))
        else:
            try:
                index, binaries = hosts_mod.fetch_remote_index(host, timeout=args.timeout)
                results.append(hosts_mod.HostResult(host, True, index=index, binaries=binaries))
            except Exception as exc:
                results.append(hosts_mod.HostResult(host, False, error=str(exc)))

    merged = hosts_mod.merge_indexes(results)
    index_dir = _writable_index_dir(Path(args.index_dir))
    json_path, md_path, _ = _index_paths(index_dir)
    json_path.write_text(json.dumps(merged, indent=2, sort_keys=True), encoding="utf-8")
    md_path.write_text(report.render_markdown(merged), encoding="utf-8")
    # Keep the root SITEMAP.md current too when the local root is writable.
    if local is not None:
        root_md = Path(local.root) / "SITEMAP.md"
        try:
            root_md.write_text(report.render_markdown(merged), encoding="utf-8")
        except OSError:
            pass

    if not args.no_push:
        for result in results:
            if local is not None and result.host.name == local.name:
                continue
            if not result.ok:
                continue
            try:
                result.pushed_to = hosts_mod.push_merged(result.host, [json_path, md_path])
            except Exception as exc:
                result.push_error = str(exc)
        # Re-merge so push outcomes are recorded in the JSON an agent reads.
        merged = hosts_mod.merge_indexes(results)
        json_path.write_text(json.dumps(merged, indent=2, sort_keys=True), encoding="utf-8")

    if args.json:
        print(json.dumps(merged, indent=2, sort_keys=True))
    else:
        print(hosts_mod.render_refresh_report(merged, results))
        print(f"\nwrote {json_path}")
        print(f"wrote {md_path}")
    if merged["servers_ok"] == merged["server_count"]:
        return 0
    return 3 if merged["servers_ok"] else 2


def cmd_list(args: argparse.Namespace) -> int:
    """Directory of the whole estate, no search term needed.

    Every subsystem in the index, grouped, each saying which server(s) it
    is on. With a merged (refresh) index this is the whole live estate in
    machine view; with a single-server build it says so, honestly.
    """
    index = _load_index(Path(args.index_dir))
    entries = sorted(
        index.get("subsystems", []),
        key=lambda e: ("external" if e.get("external") else e.get("category", "other"), e["name"]),
    )
    if args.host:
        entries = [e for e in entries if args.host in (e.get("hosts") or [])]
    if args.only_on:
        entries = [e for e in entries if e.get("only_on") == args.only_on]
    if args.json:
        print(json.dumps({
            "generated_at": index.get("generated_at"),
            "servers": index.get("servers"),
            "server_count": index.get("server_count"),
            "servers_ok": index.get("servers_ok"),
            "totals": index.get("totals"),
            "subsystems": [{
                "name": e["name"], "dir": e["dir"], "category": e.get("category"),
                "hosts": e.get("hosts"), "only_on": e.get("only_on"),
                "on_all_hosts": e.get("on_all_hosts"),
                "host_details": e.get("host_details"),
                "external": bool(e.get("external")),
                "file_count": e.get("file_count"), "code_lines": e.get("code_lines"),
                "description": e.get("description") or e.get("readme_summary") or "",
                "entry_points": e.get("entry_points") or {},
            } for e in entries],
        }, indent=2, sort_keys=True))
        return 0
    servers = index.get("servers") or []
    if servers:
        print(f"ESTATE DIRECTORY - {len(entries)} subsystems, "
              f"{index.get('servers_ok')}/{index.get('server_count')} servers regenerated "
              f"at {index.get('generated_at')}")
        for server in servers:
            totals = server.get("totals") or {}
            state = (f"OK, {totals.get('subsystems', '?')} subsystems"
                     if server.get("status") == "ok"
                     else f"FAILED - {server.get('error')}")
            print(f"  server {server['name']} ({server['address']}): {state} - {server.get('role') or ''}")
        print("  Entries marked ONLY on a server do not exist on the other one.")
    else:
        print(f"ESTATE DIRECTORY - {len(entries)} subsystems from a SINGLE-SERVER index "
              f"({index.get('root')}, {index.get('generated_at')})")
        print("  WARNING: the estate lives on two servers. Run `sitemap refresh` "
              "so this directory covers both, annotated per server.")
    current = None
    for entry in entries:
        group = "external" if entry.get("external") else entry.get("category", "other")
        if group != current:
            current = group
            print(f"\n[{group}]")
        tag = search_mod.server_tag(entry)
        summary = entry.get("description") or entry.get("readme_summary") or ""
        print(f"  {entry['name']:<32} {tag:<24} {summary[:90]}")
    return 0


def cmd_snapshot(args: argparse.Namespace) -> int:
    root = Path(args.root)
    out = Path(args.out)
    result = snapshot_mod.create_snapshot(
        root,
        out,
        extra_skip_dirs=tuple(args.skip_dir or ()),
        extra_skip_suffixes=tuple(args.skip_suffix or ()),
        dry_run=args.dry_run,
        on_progress=lambda r: print(f"  ... {r.files} files, {r.raw_bytes/1e6:.1f} MB raw", file=sys.stderr),
    )
    if args.json:
        print(result.to_json())
    else:
        print(f"out          {result.out}")
        print(f"files        {result.files}")
        print(f"skipped      {result.skipped} (secrets: {result.skipped_secrets})")
        print(f"raw bytes    {result.raw_bytes}")
        print(f"zip bytes    {result.zip_bytes}")
        print(f"seconds      {result.seconds}")
    if not args.dry_run:
        check = snapshot_mod.verify_zip(out)
        if not args.json:
            print(f"verify       {check}")
        if not check["ok"]:
            print("VERIFY FAILED", file=sys.stderr)
            return 1
    return 0


def cmd_verify(args: argparse.Namespace) -> int:
    out = Path(args.out)
    check = snapshot_mod.verify_zip(out)
    print(json.dumps(check, indent=2, sort_keys=True))
    return 0 if check.get("ok") else 1


def cmd_watch(args: argparse.Namespace) -> int:
    db = Path(args.db)
    self_pid = None
    self_sessions = list(args.self_session or [])
    if not self_sessions:
        from . import procinfo

        self_pid = procinfo.ancestor_matching(os.getpid(), watch_mod.AGENT_COMM_NAMES)
        inferred, self_pid = watch_mod.infer_self_sessions(
            db, self_pid, args.directory or str(Path.cwd())
        )
        self_sessions.extend(inferred)
        print(f"watch: self agent pid={self_pid} self sessions={self_sessions}", file=sys.stderr)

    targets = [int(p) for p in (args.targets or "").replace(",", " ").split()] if args.targets else []
    excluded = {int(p) for p in (args.exclude_pid or [])}
    if not targets and args.autodetect:
        targets = _autodetect_targets()
    targets = [p for p in targets if p not in excluded]
    if not targets:
        print("no target pids; pass --targets or --autodetect", file=sys.stderr)
        return 2

    state_path = Path(args.state)
    state_path.parent.mkdir(parents=True, exist_ok=True)

    def emit(state) -> None:
        state_path.write_text(state.to_json(), encoding="utf-8")
        print(f"[{time.strftime('%H:%M:%S')}] {watch_mod.format_status(state)}", flush=True)

    monitor = watch_mod.Monitor(
        targets,
        self_sessions=self_sessions,
        self_agent_pid=self_pid,
        window=args.window,
        streak_required=args.streak,
        max_wait=args.max_wait,
        db=db,
        sleeper=time.sleep,
    )
    print(
        f"watch: targets={targets} window={args.window}s streak={args.streak} "
        f"max_wait={int(args.max_wait)}s out={args.out}",
        file=sys.stderr,
    )
    quiescent = monitor.run(on_tick=emit)
    state_path.write_text(monitor.state.to_json(), encoding="utf-8")
    print(f"watch: finished reason={monitor.state.reason} quiescent={quiescent}")

    if not quiescent:
        print(f"watch: giving up ({monitor.state.reason})", file=sys.stderr)
        return 3
    if args.no_snapshot:
        return 0

    result = snapshot_mod.create_snapshot(
        Path(args.root),
        Path(args.out),
        extra_skip_suffixes=tuple(args.skip_suffix or ()),
        on_progress=lambda r: print(f"  ... {r.files} files", file=sys.stderr),
    )
    state_path.with_name("snapshot.json").write_text(result.to_json(), encoding="utf-8")
    check = snapshot_mod.verify_zip(Path(args.out))
    print(json.dumps({**result.__dict__, "verify": check}, indent=2, sort_keys=True, default=str))
    return 0 if check.get("ok") else 1


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="sitemap",
        description="Machine-readable sitemap of the mem20 monorepo, plus quiescence poller and source snapshotter.",
    )
    parser.add_argument("--version", action="version", version=f"{SCHEMA} mem20sitemapz")
    sub = parser.add_subparsers(dest="command")

    p_build = sub.add_parser("build", help="scan the tree and write the index")
    p_build.add_argument("--root", default=str(DEFAULT_ROOT))
    p_build.add_argument("--index-dir", default=str(DEFAULT_INDEX_DIR))
    p_build.add_argument("--depth", type=int, default=14)
    p_build.add_argument(
        "--extra-root", action="append", default=None,
        metavar="DIR",
        help=(
            "also index a root outside the monorepo as a single subsystem. "
            f"Repeatable; replaces the default ({', '.join(str(p) for p in DEFAULT_EXTRA_ROOTS)})"
        ),
    )
    p_build.add_argument(
        "--no-extra-roots", dest="no_extra_roots", action="store_true",
        help="index the monorepo only, ignoring every outside root",
    )
    p_build.add_argument(
        "-v", "--verbose", action="store_true",
        help="report each outside root and what it contributed",
    )
    p_build.set_defaults(func=cmd_build)

    p_search = sub.add_parser("search", help="search the index")
    p_search.add_argument("query")
    p_search.add_argument("--index-dir", default=str(DEFAULT_INDEX_DIR))
    p_search.add_argument("--limit", type=int, default=15)
    p_search.add_argument("--json", action="store_true")
    p_search.set_defaults(func=cmd_search)

    p_show = sub.add_parser("show", help="show one subsystem in full")
    p_show.add_argument("name")
    p_show.add_argument("--index-dir", default=str(DEFAULT_INDEX_DIR))
    p_show.add_argument("--json", action="store_true")
    p_show.set_defaults(func=cmd_show)

    p_refresh = sub.add_parser(
        "refresh", aliases=["regenerate"],
        help="regenerate BOTH servers' indexes (sydney + jnet1) and merge, annotated per server",
    )
    p_refresh.add_argument("--host", action="append", default=None, metavar="name=user@addr:/root",
                           help="override the known estate; repeatable")
    p_refresh.add_argument("--root", default="", help="local root override (default: local server's root)")
    p_refresh.add_argument("--index-dir", default=str(DEFAULT_INDEX_DIR))
    p_refresh.add_argument("--depth", type=int, default=14)
    p_refresh.add_argument("--extra-root", action="append", default=None, metavar="DIR")
    p_refresh.add_argument("--no-extra-roots", dest="no_extra_roots", action="store_true")
    p_refresh.add_argument("--no-local", action="store_true",
                           help="treat every server as remote (SSH), even this one")
    p_refresh.add_argument("--no-push", action="store_true",
                           help="do not copy the merged index back to remote servers")
    p_refresh.add_argument("--timeout", type=float, default=300)
    p_refresh.add_argument("--json", action="store_true", help="print merged index as JSON")
    p_refresh.add_argument("-v", "--verbose", action="store_true")
    p_refresh.set_defaults(func=cmd_refresh)

    p_list = sub.add_parser(
        "list", aliases=["dir", "directory"],
        help="directory of the whole estate (no search term), annotated per server",
    )
    p_list.add_argument("--index-dir", default=str(DEFAULT_INDEX_DIR))
    p_list.add_argument("--host", default="", help="only subsystems present on this server")
    p_list.add_argument("--only-on", default="", help="only subsystems that exist ONLY on this server")
    p_list.add_argument("--json", action="store_true")
    p_list.set_defaults(func=cmd_list)

    p_snap = sub.add_parser("snapshot", help="write a source-only zip of the tree")
    p_snap.add_argument("--root", default=str(DEFAULT_ROOT))
    p_snap.add_argument("--out", default=str(snapshot_mod.DEFAULT_OUT))
    p_snap.add_argument("--skip-dir", action="append")
    p_snap.add_argument("--skip-suffix", action="append")
    p_snap.add_argument("--dry-run", action="store_true")
    p_snap.add_argument("--json", action="store_true")
    p_snap.set_defaults(func=cmd_snapshot)

    p_verify = sub.add_parser("verify", help="verify a zip and scan it for secret paths")
    p_verify.add_argument("--out", default=str(snapshot_mod.DEFAULT_OUT))
    p_verify.set_defaults(func=cmd_verify)

    p_watch = sub.add_parser("watch", help="wait until every target agent stops working, then snapshot")
    p_watch.add_argument("--targets", default="", help="comma or space separated pids")
    p_watch.add_argument("--exclude-pid", action="append", type=int, default=[])
    p_watch.add_argument("--autodetect", action="store_true", help="find other opencode processes")
    p_watch.add_argument("--root", default=str(DEFAULT_ROOT))
    p_watch.add_argument("--out", default=str(snapshot_mod.DEFAULT_OUT))
    p_watch.add_argument("--db", default=str(DEFAULT_DB))
    p_watch.add_argument("--window", type=float, default=watch_mod.DEFAULT_WINDOW)
    p_watch.add_argument("--streak", type=int, default=watch_mod.DEFAULT_STREAK)
    p_watch.add_argument("--max-wait", type=float, default=watch_mod.DEFAULT_MAX_WAIT)
    p_watch.add_argument("--self-session", action="append")
    p_watch.add_argument("--directory", default="")
    p_watch.add_argument("--state", default="/opt/mem20/.sitemap/watch-state.json")
    p_watch.add_argument("--skip-suffix", action="append")
    p_watch.add_argument("--no-snapshot", action="store_true", help="report quiescence, write nothing")
    p_watch.set_defaults(func=cmd_watch)

    return parser


TOP_LEVEL_FLAGS = {"-h", "--help", "--version"}


def main(argv: list[str] | None = None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    parser = build_parser()
    if not argv:
        argv = ["build"]
    elif argv[0].startswith("-") and argv[0] not in TOP_LEVEL_FLAGS:
        argv = ["build", *argv]
    args = parser.parse_args(argv)
    if not getattr(args, "func", None):
        parser.print_help()
        return 2
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
