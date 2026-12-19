"""mem20ccorpz domain: Creative Corps registry, duplicate lint, surface map.

Wave 0 scope: no members have been moved. The registry starts empty; the
duplicate lint enforces the one-copy rule; the surface map reports the real
toolbox/sitemap/gateway state of any name; the absorb checklist scores a
candidate against the done gate from the audit (section 6).
"""
from __future__ import annotations

import hashlib
import os
from pathlib import Path

from . import ecosystem

__all__ = [
    "repo_root", "members_root", "list_members", "member_record",
    "implementation_hash", "scan_duplicates", "lint_duplicates",
    "surface_map", "find_member_homes", "absorb_checklist",
    "corps_report", "probe", "estate_context",
]

_SKIP_DIRS = {
    ".git", ".venv", "venv", "node_modules", "__pycache__",
    "site-packages", "secrets", "backups", "data", "store", "build",
    "dist", "docs",
}


def repo_root() -> Path:
    return Path(__file__).resolve().parents[2]


def members_root(root: Path | None = None) -> Path:
    base = Path(root) if root is not None else repo_root()
    return base / "mem20ccorpz" / "mem20ccorpz" / "members"


def list_members(members_dir: Path | str | None = None) -> list[dict]:
    """Members currently homed in the Corps, discovered from members/ on disk."""
    mdir = Path(members_dir) if members_dir is not None else members_root()
    if not mdir.is_dir():
        return []
    out = []
    for p in sorted(mdir.iterdir()):
        if p.is_dir() and p.name.startswith("mem20") and p.name.endswith("z"):
            out.append({"name": p.name, "home": str(p), "kind": "member"})
    return out


def member_record(name: str, members_dir: Path | str | None = None) -> dict | None:
    for m in list_members(members_dir):
        if m["name"] == name:
            return m
    return None


def implementation_hash(package_path: Path | str) -> str:
    """SHA-256 of a package's .py files with its own name normalised out.

    The famz clone-detection method: the package name is replaced by a fixed
    placeholder in every file before hashing, so two copies of one
    implementation hash identically even under different names.
    """
    pkg = Path(package_path)
    name = pkg.name.encode("utf-8")
    h = hashlib.sha256()
    py_files = sorted(
        p for p in pkg.rglob("*.py") if "__pycache__" not in p.parts
    )
    for p in py_files:
        rel = p.relative_to(pkg).as_posix().encode("utf-8")
        h.update(rel + b"\0")
        h.update(p.read_bytes().replace(name, b"__PKG__"))
        h.update(b"\0")
    return h.hexdigest()


def _is_implementation_dir(path: Path) -> bool:
    """True when a mem20*z directory holds real implementation files.

    A directory whose only .py file is __init__.py is a structural shim
    (the outer project directory of a nested-layout host); every host has
    one and they are all alike by design, so they are not implementations
    and the lint must not flag them as duplicates of each other.
    """
    if not (path.name.startswith("mem20") and path.name.endswith("z")):
        return False
    # A real package has an __init__.py. The absorbed host directories
    # (<host>/absorbed/<member>/) hold a capability.py and the
    # nested member package but no __init__.py of their own; without this
    # check the same implementation is counted twice, once as the host
    # directory (whose rglob includes the nested files) and once as the
    # nested package, under two different hashes.
    if not (path / "__init__.py").is_file():
        return False
    return any(
        f.endswith(".py") and f != "__init__.py"
        for f in os.listdir(path)
        if os.path.isfile(os.path.join(path, f))
    )


def _iter_package_dirs(roots) -> list[Path]:
    """Every implementation package directory under the given roots."""
    out = []
    for root in roots:
        root = Path(root)
        if not root.is_dir():
            continue
        for dirpath, dirnames, filenames in os.walk(root):
            dirnames[:] = [
                d for d in dirnames
                if d not in _SKIP_DIRS and not d.startswith(".")
            ]
            d = Path(dirpath)
            if _is_implementation_dir(d):
                out.append(d)
    return out


def scan_duplicates(roots=None) -> dict:
    """Hash every implementation package under roots; group identical hashes."""
    roots = [Path(r) for r in (roots or [repo_root()])]
    by_hash: dict[str, list[str]] = {}
    checked = 0
    for pkg in _iter_package_dirs(roots):
        by_hash.setdefault(implementation_hash(pkg), []).append(str(pkg))
        checked += 1
    duplicates = [
        {"hash": h, "homes": sorted(homes)}
        for h, homes in sorted(by_hash.items())
        if len(homes) > 1
    ]
    return {"checked": checked, "duplicates": duplicates}


def lint_duplicates(roots=None) -> dict:
    """The one-copy rule, enforced: ok is False when any hash has two homes."""
    r = scan_duplicates(roots)
    return {"ok": not r["duplicates"], "checked": r["checked"],
            "duplicates": r["duplicates"]}


def surface_map(name: str, root: Path | None = None) -> dict:
    """Where a subsystem name appears across toolbox, sitemap, gateway, MCP."""
    base = Path(root) if root is not None else repo_root()

    def _count(path: Path) -> int:
        try:
            return path.read_text(encoding="utf-8", errors="ignore").count(name)
        except OSError:
            return 0

    def _contains(path: Path) -> bool:
        try:
            return name in path.read_text(encoding="utf-8", errors="ignore")
        except OSError:
            return False

    # AGS siblings (items 7/8) keep their pre-merge MCP tool module names
    # (ags-simz -> mcp/tools/mem20simz_tools.py); identity preserved, no shims.
    tool_stems = [name]
    if name.startswith("ags-"):
        tool_stems.append("mem20" + name[len("ags-"):])
    return {
        "name": name,
        "toolchest_mentions": _count(base / "toolchest" / "inventory.json"),
        "sitemap_mentions": _count(base / ".sitemap" / "sitemap.json"),
        "sitemap_md_mentions": _count(base / "SITEMAP.md"),
        "gateway_registered": _contains(base / "gateway" / "mem20_gateway.py"),
        "mcp_tools_present": any(
            (base / "mcp" / "tools" / f"{stem}_tools.py").is_file()
            for stem in tool_stems
        ),
        "mcp_admitted": any(
            stem in (base / "mcp" / "server.py").read_text(
                encoding="utf-8", errors="ignore")
            if (base / "mcp" / "server.py").is_file() else False
            for stem in tool_stems
        ),
    }


def find_member_homes(name: str, root: Path | None = None) -> list[str]:
    """Every directory in the tree named exactly `name` that holds .py files."""
    base = Path(root) if root is not None else repo_root()
    homes = []
    for dirpath, dirnames, filenames in os.walk(base):
        dirnames[:] = [
            d for d in dirnames
            if d not in _SKIP_DIRS and not d.startswith(".")
        ]
        d = Path(dirpath)
        # <host>/absorbed/<member>/ is the container (capability.py etc.);
        # the home is the inner <member>/<member>/ package. Counting both
        # would fake a second copy after the Dec 18 candy relocation.
        if d.parent.name == "absorbed" and (d / name / "__init__.py").is_file():
            continue
        if d.name == name and any(f.endswith(".py") for f in filenames):
            homes.append(str(d))
    return sorted(homes)


def _original_has_source(base: Path, member: str) -> bool:
    """True when the original top-level location still holds .py source."""
    original = base / member
    if not original.is_dir():
        return False
    return any(original.rglob("*.py"))


def absorb_checklist(member: str, root: Path | None = None) -> dict:
    """Score one candidate against the audit section 6 checklist, from the tree."""
    base = Path(root) if root is not None else repo_root()
    homes = find_member_homes(member, base)
    home = Path(homes[0]) if homes else None

    def _has(rel: str) -> bool:
        return bool(home) and (home / rel).is_file()

    def _has_any(*rels: str) -> bool:
        return any(_has(r) for r in rels)

    sm = surface_map(member, base)
    # The gateway lists HOSTS only (SUBSYSTEMS), never per-member entries.
    # A member's gateway coverage is therefore its host's registration:
    # Corps members are reached through mem20ccorpz, absorbed members
    # through their absorbed host. Wave 0 scored this False for every member
    # (and the checklist could never reach ok=True); Wave 1 decides the
    # host entry is the coverage, so derive the host from the home path.
    def _host_of(home_path, member_name):
        parts = home_path.parts
        if len(parts) >= 2 and parts[-2] == "members":
            return "mem20ccorpz"
        # <host>/absorbed/<member>/<member> (relocated out of candy/
        # Dec 18, 2026; candy/ deleted)
        if len(parts) >= 4 and parts[-3] == "absorbed":
            return parts[-4]
        return member_name

    host = _host_of(home, member) if home is not None else member
    gateway_entry = surface_map(host, base)["gateway_registered"]
    items = {
        "code_present": bool(home),
        "cli_present": _has_any("__main__.py", "cli.py"),
        "readme_present": _has("README.md") or (
            home is not None and (home.parent / "README.md").is_file()
        ),
        "domain_present": _has("domain.py"),
        "mcp_tools": sm["mcp_tools_present"],
        "mcp_admitted": sm["mcp_admitted"],
        "toolchest_entry": sm["toolchest_mentions"] > 0,
        "sitemap_entry": sm["sitemap_mentions"] > 0,
        "gateway_entry": gateway_entry,
        # Removed means no implementation source remains at the original
        # location. A leftover directory holding only stale bytecode
        # (__pycache__/*.pyc, no .py, no __init__.py) is not an
        # implementation: it is not importable, find_member_homes does not
        # count it as a home, and the duplicate lint (which hashes .py
        # files) does not see it. Checking mere dir existence contradicts
        # single_copy for exactly that case — the live /opt/mem20 tree has
        # such a husk for mem20dynamicnarrativeenginez while the checkout
        # has none. Stale bytecode is still debris worth cleaning, but it
        # is not a second copy.
        "original_removed": not _original_has_source(base, member),
        "single_copy": len(homes) == 1,
    }
    return {"member": member, "homes": homes, "items": items,
            "ok": all(items.values())}


def corps_report():
    peers = {
        "studio_host": ecosystem.studio_host(),
        "sim_host": ecosystem.sim_host(),
        "pipe_host": ecosystem.pipe_host(),
        "lab_host": ecosystem.lab_host(),
        "engine_host": ecosystem.engine_host(),
        "dream_host": ecosystem.dream_host(),
    }
    return {"ok": all(v.get("ok") for v in peers.values()), "peers": peers}


def probe():
    return ecosystem.probe()


def estate_context(store_path: str | None = None):
    """Probe real mem20 estate modules plus 6 peer judgements (core API preserved)."""
    from pathlib import Path
    import mem20path
    from memory_engine import EngineConfig, MemoryEngine
    from mem20mixedinitiativefocusenginez.domain import focus_score
    from mem20sitemapz.policy import is_skipped_dir
    from mem20webhooksupernetworkz.domain import DeliveryLedger
    from toolchest.catalog import load_inventory
    root = Path(__file__).resolve().parents[2]
    inventory_path = root / "toolchest" / "inventory.json"
    if not inventory_path.exists():
        inventory_path = root / "toolchest" / "src" / "toolchest" / "inventory.json"
    inventory = load_inventory(inventory_path)
    ledger = DeliveryLedger(max_entries=4)
    ledger.add("mem20ccorpz-work")
    ctx = {
        "path_scripts": len(mem20path.discover_scripts()),
        "inventory_keys": len(inventory) if isinstance(inventory, dict) else 0,
        "work_recorded": "mem20ccorpz-work" in ledger,
        "focus_score": float(focus_score({"priority": 1, "distractions": 0})),
        "sitemap_skips_cache": is_skipped_dir("__pycache__"),
    }
    if store_path is not None:
        config = EngineConfig(store_path=Path(store_path).expanduser().resolve())
        MemoryEngine(config)
        ctx["engine_status_checked"] = True
    else:
        ctx["engine_status_checked"] = False
    r = corps_report()
    ctx["peer_count"] = len(r.get("peers", {}))
    ctx["peers_ok"] = r.get("ok")
    ctx["checks"] = r.get("peers", {})
    return ctx
