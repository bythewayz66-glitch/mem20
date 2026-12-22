"""Two-server awareness: the mem20 estate lives on Sydney AND jnet1.

Sydney (100.108.196.36) is primary for mem20muse/WARDEN/Dreamz/dispatcher.
jnet1 (100.87.46.34) keeps sites/services/rest, and some runtimes exist only
there (the Kilnz engine binary is the motivating case: absent on Sydney,
built and live on jnet1). An index built on one server alone looks complete
and is not, so ``sitemap refresh`` checks both servers, regenerates each
server's own index, merges them with per-server annotation, and prints the
result in plain language an agent can act on: what is on both, what is only
on one, and where to look when something is missing here.

Refresh runs from whichever server can reach the other over SSH. Sydney can
reach jnet1 (``sydney@100.87.46.34``); the reverse login does not exist, so
after merging, refresh pushes the merged index back to the remote server's
home directory. That way agents on either server read a two-server index
without anyone granting new SSH access.
"""

from __future__ import annotations

import os
import shlex
import socket
import subprocess
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Callable

from .policy import is_skipped_dir

# Where a server keeps its own regenerated index when /opt/mem20 is not
# writable by the login doing the refresh (jnet1's tree is root-owned).
REMOTE_INDEX_DIR = "~/.local/share/mem20sitemapz/index"
REMOTE_MERGED_DIR = "~/.local/share/mem20sitemapz/merged"


@dataclass(frozen=True)
class HostSpec:
    """One server in the estate."""

    name: str
    address: str
    ssh: str  # user@address used when this server is the remote one
    root: str = "/opt/mem20"
    role: str = ""

    @property
    def label(self) -> str:
        return f"{self.name} ({self.address})"


# The estate as it actually is. Override with MEM20_SITEMAP_HOSTS or --host,
# format: name=user@address:/root,name2=user@address:/root
DEFAULT_HOSTS: tuple[HostSpec, ...] = (
    HostSpec(
        name="sydney",
        address="100.108.196.36",
        ssh="jayson@100.108.196.36",
        role="PRIMARY: mem20muse, WARDEN, Dreamz, dispatcher",
    ),
    HostSpec(
        name="jnet1",
        address="100.87.46.34",
        ssh="sydney@100.87.46.34",
        role="sites/services/rest; mem20muse family disabled by design, do not restart",
    ),
)


def parse_hosts(raw: str) -> list[HostSpec]:
    """Parse ``name=user@address:/root,...`` into host specs."""
    hosts: list[HostSpec] = []
    for chunk in raw.split(","):
        chunk = chunk.strip()
        if not chunk:
            continue
        name, sep, rest = chunk.partition("=")
        if not sep or not name.strip() or not rest.strip():
            raise ValueError(f"bad host spec {chunk!r}; want name=user@address:/root")
        ssh, colon, root = rest.rpartition(":")
        if not colon or not ssh or not root.startswith("/"):
            raise ValueError(f"bad host spec {chunk!r}; want name=user@address:/root")
        address = ssh.rpartition("@")[2]
        hosts.append(
            HostSpec(name=name.strip(), address=address, ssh=ssh.strip(), root=root.strip())
        )
    if not hosts:
        raise ValueError("no hosts parsed")
    return hosts


def resolve_hosts(cli_hosts: list[str] | None = None) -> list[HostSpec]:
    """CLI --host wins, then MEM20_SITEMAP_HOSTS, then the known estate."""
    if cli_hosts:
        return parse_hosts(",".join(cli_hosts))
    env = os.environ.get("MEM20_SITEMAP_HOSTS", "").strip()
    if env:
        return parse_hosts(env)
    return list(DEFAULT_HOSTS)


def local_addresses() -> set[str]:
    """IP addresses bound to this machine, best effort, no dependencies."""
    found: set[str] = set()
    try:
        out = subprocess.run(
            ["ip", "-o", "addr", "show"],
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        ).stdout
        for token in out.replace("/", " ").split():
            parts = token.split(".")
            if len(parts) == 4 and all(p.isdigit() for p in parts):
                found.add(token)
    except (OSError, subprocess.SubprocessError):
        pass
    try:
        found.add(socket.gethostbyname(socket.gethostname()))
    except OSError:
        pass
    return found


def detect_local_host(hosts: list[HostSpec]) -> HostSpec | None:
    """Which known server am I? By bound address, then by hostname."""
    addresses = local_addresses()
    for host in hosts:
        if host.address in addresses:
            return host
    hostname = socket.gethostname().lower()
    for host in hosts:
        if host.name.lower() == hostname:
            return host
    return None


# --------------------------------------------------------------------------
# Executable runtime probe
#
# A subsystem directory existing on both servers does not mean its runtime
# does: mem20kilnz/ is on Sydney, its engine/kiln binary is not. Record
# executable files near the top of each subsystem so the merged index can
# say "source here, binary only on jnet1" instead of implying it runs here.
# --------------------------------------------------------------------------

BINARY_MAX_DEPTH = 4
BINARY_LIMIT = 20


def _is_binary_candidate(rel_parts: tuple[str, ...]) -> bool:
    return len(rel_parts) >= 2 and any(p in ("engine", "bin") for p in rel_parts[:-1])


def probe_binaries_local(root: Path) -> dict[str, list[str]]:
    """Executable engine/bin files per subsystem under a local root."""
    found: dict[str, list[str]] = {}
    if not root.is_dir():
        return found
    for dirpath, dirnames, filenames in os.walk(root, topdown=True):
        current = Path(dirpath)
        rel = current.relative_to(root)
        depth = 0 if rel == Path(".") else len(rel.parts)
        dirnames[:] = sorted(d for d in dirnames if not is_skipped_dir(d))
        if depth >= BINARY_MAX_DEPTH:
            dirnames[:] = []
        if not rel.parts:
            continue
        for name in filenames:
            parts = (*rel.parts, name)
            if not _is_binary_candidate(parts):
                continue
            path = current / name
            try:
                if path.is_file() and os.access(path, os.X_OK):
                    found.setdefault(rel.parts[0], []).append("/".join(parts[1:]))
            except OSError:
                continue
    return {k: sorted(v)[:BINARY_LIMIT] for k, v in sorted(found.items())}


def parse_binaries(text: str, root: str) -> dict[str, list[str]]:
    """Parse `find` output (one absolute path per line) into the same shape."""
    found: dict[str, list[str]] = {}
    prefix = root.rstrip("/") + "/"
    for line in text.splitlines():
        line = line.strip()
        if not line.startswith(prefix):
            continue
        parts = tuple(line[len(prefix):].split("/"))
        if _is_binary_candidate(parts):
            found.setdefault(parts[0], []).append("/".join(parts[1:]))
    return {k: sorted(set(v))[:BINARY_LIMIT] for k, v in sorted(found.items())}


def remote_refresh_command(host: HostSpec) -> str:
    """Shell run on the remote server: regenerate its index, print it as JSON.

    Build chatter goes to stderr so stdout is pure JSON. The index is written
    under the login's home because the tree itself may be root-owned. An
    installed `sitemap` in the login's home is preferred: on jnet1 the
    tree's own sitemapz source is not readable by the refresh login
    (policy.py is root-owned 664), so preferring the tree made every
    refresh fail there. The tree source is the fallback, then PATH.
    The executable probe rides along after a marker line.
    """
    root = shlex.quote(host.root)
    index_dir = REMOTE_INDEX_DIR
    return (
        f"mkdir -p {index_dir} && "
        f"if [ -x ~/.local/bin/sitemap ]; then "
        f"~/.local/bin/sitemap build --root {root} --index-dir {index_dir} >&2; "
        f"elif [ -d {root}/mem20sitemapz/src ]; then "
        f"PYTHONPATH={root}/mem20sitemapz/src python3 -m mem20sitemapz build "
        f"--root {root} --index-dir {index_dir} >&2; "
        f"else sitemap build --root {root} --index-dir {index_dir} >&2; fi && "
        f"cat {index_dir}/sitemap.json && "
        f"echo '---MEM20-BINARIES---' && "
        f"find {root} -maxdepth {BINARY_MAX_DEPTH + 1} -type f -perm -111 "
        f"\\( -path '*/engine/*' -o -path '*/bin/*' \\) 2>/dev/null | head -n 500"
    )


Runner = Callable[..., "subprocess.CompletedProcess[str]"]


def fetch_remote_index(
    host: HostSpec, timeout: float = 300, runner: Runner = subprocess.run
) -> tuple[dict[str, Any], dict[str, list[str]]]:
    """SSH to a server, regenerate its index there, return (index, binaries)."""
    import json

    proc = runner(
        [
            "ssh",
            "-o", "BatchMode=yes",
            "-o", f"ConnectTimeout={min(30, int(timeout))}",
            "-o", "StrictHostKeyChecking=accept-new",
            host.ssh,
            remote_refresh_command(host),
        ],
        capture_output=True,
        text=True,
        timeout=timeout,
        check=False,
    )
    if proc.returncode != 0:
        tail = (proc.stderr or proc.stdout or "").strip().splitlines()
        reason = tail[-1] if tail else f"ssh exited {proc.returncode}"
        raise RuntimeError(f"{host.label}: {reason}")
    json_text, marker, binaries_text = proc.stdout.partition("---MEM20-BINARIES---")
    if not marker:
        raise RuntimeError(f"{host.label}: reply had no binaries marker; index not trusted")
    index = json.loads(json_text)
    return index, parse_binaries(binaries_text, host.root)


def push_merged(
    host: HostSpec, files: list[Path], timeout: float = 120, runner: Runner = subprocess.run
) -> str:
    """Copy the merged index to a remote server's home; return where it landed."""
    mkdir = runner(
        ["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=30",
         "-o", "StrictHostKeyChecking=accept-new", host.ssh,
         f"mkdir -p {REMOTE_MERGED_DIR}"],
        capture_output=True, text=True, timeout=timeout, check=False,
    )
    if mkdir.returncode != 0:
        tail = (mkdir.stderr or "").strip().splitlines()
        raise RuntimeError(tail[-1] if tail else f"ssh exited {mkdir.returncode}")
    scp = runner(
        ["scp", "-o", "BatchMode=yes", "-o", "ConnectTimeout=30",
         "-o", "StrictHostKeyChecking=accept-new",
         *[str(f) for f in files], f"{host.ssh}:{REMOTE_MERGED_DIR}/"],
        capture_output=True, text=True, timeout=timeout, check=False,
    )
    if scp.returncode != 0:
        tail = (scp.stderr or "").strip().splitlines()
        raise RuntimeError(tail[-1] if tail else f"scp exited {scp.returncode}")
    return f"{host.ssh}:{REMOTE_MERGED_DIR}/"


# --------------------------------------------------------------------------
# Merge
# --------------------------------------------------------------------------


@dataclass
class HostResult:
    host: HostSpec
    ok: bool
    index: dict[str, Any] | None = None
    binaries: dict[str, list[str]] = field(default_factory=dict)
    error: str = ""
    pushed_to: str = ""
    push_error: str = ""


def merge_indexes(results: list[HostResult]) -> dict[str, Any]:
    """Merge per-server indexes into one, annotated so an agent cannot
    mistake "exists somewhere" for "exists here"."""
    ok_results = [r for r in results if r.ok and r.index is not None]
    merged_entries: dict[tuple[str, str], dict[str, Any]] = {}
    for result in ok_results:
        assert result.index is not None
        for entry in result.index.get("subsystems", []):
            key = (str(entry.get("name")), str(entry.get("dir")))
            binaries = result.binaries.get(str(entry.get("dir")), [])
            if key not in merged_entries:
                merged = dict(entry)
                merged["hosts"] = []
                merged["host_details"] = {}
                merged_entries[key] = merged
            merged = merged_entries[key]
            merged["hosts"].append(result.host.name)
            merged["host_details"][result.host.name] = {
                "address": result.host.address,
                "file_count": entry.get("file_count", 0),
                "code_lines": entry.get("code_lines", 0),
                "binaries": binaries,
            }
            # Keep the richest description of the subsystem.
            if entry.get("code_lines", 0) > merged.get("code_lines", 0):
                for field_name in ("description", "readme_summary", "readme_text",
                                   "keywords", "entry_points", "version"):
                    if entry.get(field_name):
                        merged[field_name] = entry[field_name]
                merged["code_lines"] = entry["code_lines"]
                merged["file_count"] = entry.get("file_count", merged.get("file_count", 0))
                merged["line_count"] = entry.get("line_count", merged.get("line_count", 0))

    host_names = [r.host.name for r in ok_results]
    subsystems = sorted(merged_entries.values(), key=lambda e: e["name"])
    for entry in subsystems:
        entry["hosts"] = sorted(entry["hosts"], key=host_names.index)
        entry["only_on"] = entry["hosts"][0] if len(entry["hosts"]) == 1 and len(host_names) > 1 else None
        entry["on_all_hosts"] = len(entry["hosts"]) == len(host_names) and len(host_names) > 1

    servers = []
    for result in results:
        server: dict[str, Any] = {
            "name": result.host.name,
            "address": result.host.address,
            "ssh": result.host.ssh,
            "root": result.host.root,
            "role": result.host.role,
            "status": "ok" if result.ok else "FAILED",
        }
        if result.ok and result.index is not None:
            server["generated_at"] = result.index.get("generated_at")
            server["roots"] = result.index.get("roots", [result.host.root])
            server["totals"] = result.index.get("totals", {})
        else:
            server["error"] = result.error
        if result.pushed_to:
            server["merged_index_pushed_to"] = result.pushed_to
        if result.push_error:
            server["push_error"] = result.push_error
        servers.append(server)

    return {
        "schema": ok_results[0].index.get("schema") if ok_results and ok_results[0].index else None,
        "generated_at": max(
            (r.index.get("generated_at", "") for r in ok_results if r.index), default=""
        ),
        "root": ok_results[0].host.root if ok_results else None,
        "roots": sorted({root for r in ok_results if r.index for root in r.index.get("roots", [])}),
        "servers": servers,
        "server_count": len(results),
        "servers_ok": len(ok_results),
        "totals": {
            "subsystems": len(subsystems),
            "on_all_hosts": sum(1 for e in subsystems if e["on_all_hosts"]),
            "only_on": {
                name: sum(1 for e in subsystems if e["only_on"] == name)
                for name in host_names
            },
        },
        "subsystems": subsystems,
    }


def _names(entries: list[dict[str, Any]], limit: int = 40) -> str:
    names = [e["name"] for e in entries]
    if len(names) > limit:
        return ", ".join(names[:limit]) + f", ... (+{len(names) - limit} more)"
    return ", ".join(names) or "-"


def render_refresh_report(merged: dict[str, Any], results: list[HostResult]) -> str:
    """Plain-language two-server report. This is the translation layer:
    an agent reading only this output must know there are two servers,
    which is which, and where to look for what is missing here."""
    lines: list[str] = []
    total = merged["server_count"]
    ok = merged["servers_ok"]
    lines.append(f"SITEMAP REFRESH - {total} servers checked, {ok} regenerated OK")
    lines.append("The mem20 estate lives on TWO servers. Neither index alone is complete.")
    lines.append("")
    for result in results:
        host = result.host
        lines.append(f"SERVER {host.name} ({host.address}) - {host.role or 'mem20 host'}")
        if result.ok and result.index is not None:
            totals = result.index.get("totals", {})
            roots = ", ".join(result.index.get("roots", [host.root]))
            lines.append(
                f"  status      OK, index regenerated at {result.index.get('generated_at')}"
            )
            lines.append(f"  roots       {roots}")
            lines.append(
                f"  subsystems  {totals.get('subsystems', 0)} "
                f"({totals.get('files', 0)} files, {totals.get('code_lines', 0):,} code lines)"
            )
            extra = [r for r in result.index.get("roots", []) if r != host.root]
            lines.append(
                f"  outside     {', '.join(extra) if extra else 'no outside roots found on this server'}"
            )
        else:
            lines.append(f"  status      FAILED - {result.error}")
            lines.append("  WARNING     this server is NOT in the merged index below.")
        if result.pushed_to:
            lines.append(f"  merged copy pushed to {result.pushed_to}")
        if result.push_error:
            lines.append(f"  merged copy push FAILED - {result.push_error}")
        lines.append("")

    subsystems = merged["subsystems"]
    lines.append("MERGED INDEX (both servers, annotated per subsystem)")
    lines.append(f"  distinct subsystems  {len(subsystems)}")
    if ok > 1:
        lines.append(f"  on BOTH servers      {merged['totals']['on_all_hosts']}")
        for result in results:
            if not result.ok:
                continue
            only = [e for e in subsystems if e["only_on"] == result.host.name]
            lines.append(f"  ONLY on {result.host.name:<12} {len(only)}: {_names(only)}")
    # Binaries that exist on one server but not another: the Kilnz case.
    binary_gaps: list[str] = []
    ok_names = [r.host.name for r in results if r.ok]
    if len(ok_names) > 1:
        for entry in subsystems:
            present = {
                name: entry["host_details"].get(name, {}).get("binaries", [])
                for name in entry["hosts"]
            }
            with_binaries = {n: b for n, b in present.items() if b}
            without = [n for n, b in present.items() if not b]
            if with_binaries and without:
                where = "; ".join(
                    f"{n}: {', '.join(b[:4])}" for n, b in sorted(with_binaries.items())
                )
                binary_gaps.append(
                    f"    {entry['name']}: binary on {where} | NO binary on {', '.join(without)}"
                )
    if binary_gaps:
        lines.append("  runtime binaries present on one server, missing on another:")
        lines.extend(binary_gaps[:30])
        if len(binary_gaps) > 30:
            lines.append(f"    ... (+{len(binary_gaps) - 30} more in sitemap.json host_details)")
    lines.append("")
    lines.append("WHAT THIS MEANS FOR AN AGENT")
    if ok == total and total > 1:
        lines.append(
            "- Missing a runtime/tool on this server? Check the ONLY-on lists above "
            "before rebuilding it - it may already be built on the other server."
        )
        lines.append(
            "- `sitemap search <terms>` and `sitemap show <name>` now say which "
            "server(s) each subsystem is on. `only_on` in sitemap.json is the "
            "machine-readable form."
        )
    elif ok:
        lines.append(
            "- PARTIAL index: at least one server FAILED above, so absence here "
            "does NOT prove absence in the estate. Fix that server's access and "
            "run `sitemap refresh` again."
        )
    else:
        lines.append("- No server regenerated. The merged index is empty; do not trust it.")
    return "\n".join(lines)
