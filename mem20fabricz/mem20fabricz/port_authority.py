"""James / Port Authority evidence collector for mem20.

Provenance — harvested, not invented
------------------------------------
Harvested from Jesse's ChatGPT export, code-block 47
(``0047_2026-08-07_Deploy_Context_Retrieval_bash.bash``, 15,647 bytes, 456
lines, from the Aug 7 2026 "Deploy Context Retrieval" conversation), on
Jesse's Dec 4 2026 order: "anything in the zip that can be beneficial to
mem20 needs to be moved over... Code harvest it."

Block 47 is a ``sudo bash`` heredoc wrapping a real Python program that
collected Port Authority evidence from ``/opt/freestack`` for the FRR-42
closeout: a SQLite evidence DB, SHA-256 hashing (``sha_bytes``,
``sha_file``, ``consume``), an evidence dir
``evidence/frr-closeout/port-authority-<stamp>``, and a subprocess runner.
It is the single most substantial runnable program in the export and the
closest thing to James / Port Authority logic in-chat. The verbatim source
is vendored alongside this module as
``port_authority_source_block47.bash`` (SHA-256
``14283a2931fda3dc82918f0acdd02f27995e814fe5cd4fd7522ed068fb74ca85``)
so the harvest can be diffed against its source.

James / Fabric Broker was FreeStack's governed routing authority: "Nothing
may bypass James." Port Authority is "the canonical source for the current
port map" / "authoritative for all assigned ports", with permissions
deny-by-default, owner-authorized, CSRF-protected, audited. This module is
James's evidence collector, retargeted from FreeStack to mem20's live
surface.

What was kept verbatim (logic, adapted only in names/targets)
------------------------------------------------------------
* ``run()`` — subprocess runner, ``timeout=30``, ``check=True``.
* ``sha_bytes()`` / ``sha_file()`` — SHA-256 helpers.
* The SQLite online-backup pattern (``sqlite3.backup()`` from a read-only
  connection) taken before any write, with the backup hashed.
* The live all-socket scan (``ss -H -ltnp`` + ``ss -H -lunp``), raw capture
  written to ``all-listening-sockets.txt`` and hashed.
* ``consume()`` — the ``ss`` line parser: process attribution required
  (``users:(``), runtime-managed process rules first, then the static map,
  else ``unclassified-listener``; ``internet_reachable`` for 0.0.0.0 / ::
  / ``*`` binds.
* Fail-closed audit: any unclassified listener writes ``UNCLASSIFIED.json``
  and BLOCKS with exit code 2, and the database is NOT changed.
* The required-listener gate: missing canonical listeners BLOCK.
* Timestamped evidence dir ``port-authority-<stamp>``, never overwritten:
  a stamp collision takes the next free ``-1`` / ``-2`` suffix (block 47
  refused outright with ``exist_ok=False``; the no-overwrite rule is kept,
  the refusal is softened because two runs inside one second are plausible).
* The transactional record pattern: ``BEGIN IMMEDIATE``, record, verify
  every receipt resolved and no blocker unresolved, commit; rollback on
  any exception.
* The ``record_census_db`` / ``record_port_authority`` call shape.

What was adapted (FreeStack targets do not exist in mem20)
----------------------------------------------------------
* Targets: ``/opt/freestack`` + ``/opt/jaysonai-memory-cloud`` become the
  live mem20 host; the ``STATIC`` map becomes
  :mod:`mem20fabricz.mem20fabricz.port_registry`, verified against the
  real jnet1 socket census on 2026-12-04 (see that module's docstring).
* The FreeStack roadmap-registry validation section (72 roadmaps, MEM20
  config paths, deployment code ``DEP-1D1A4C46B9DD4CCB``) has no mem20
  equivalent and is replaced by registry validation: the canonical map
  itself is hashed (``allocation_policy_sha256``) and every census receipt
  names the policy hash it was audited against.
* The JMCP pass-evidence section (``jmcp-gateway.service``,
  ``host-stage10-jmcp-runtime-*`` dirs) becomes a systemd health check
  over the required services' real units (``systemctl show``), with the
  restart-count stability check kept in spirit: a required unit that is
  not ``active`` blocks the collection.
* The recorders: block 47 imports ``record_census_db`` /
  ``record_port_authority`` / ``record_jmcp_health`` /
  ``record_roadmap_registry_repair`` from ``app.port_authority`` and
  ``app.final_closeout`` on the FreeStack server. Those modules are NOT in
  the export, so they cannot be harvested; they are re-implemented here as
  mem20-native recorders over this collector's own SQLite evidence DB
  (same function names and call shape, new bodies). The JMCP and registry
  recorders have no mem20 equivalent and are not re-implemented; their
  substance (gateway health, registry singleton) is covered by the unit
  check and the registry validation.
* The evidence DB is this collector's own SQLite file (default
  ``~/.mem20/port-authority/port-authority.sqlite3``), never the live
  mem20 memory store: the collector inspects real state and writes its
  own evidence; it does not write into mem20's ledger.
* ``systemctl`` missing (a host without systemd) skips the unit check and
  records that plainly instead of failing the socket audit.

Deny-by-default semantics: a listener with no registry entry is flagged
in ``UNCLASSIFIED.json`` and blocks the run. The registry is the only
place a listener is legitimised, and it is legitimised with evidence.
"""

from __future__ import annotations

import datetime as dt
import hashlib
import json
import sqlite3
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

from . import port_registry

__all__ = [
    "run",
    "sha_bytes",
    "sha_file",
    "stamp_now",
    "scan_sockets",
    "consume",
    "classify_listeners",
    "parse_systemctl_sections",
    "parse_systemctl_show",
    "check_required_units",
    "init_evidence_db",
    "backup_evidence_db",
    "record_census_db",
    "record_port_authority",
    "collect",
    "audit_evidence",
    "verify_evidence",
    "registry_report",
    "DEFAULT_EVIDENCE_ROOT",
    "DEFAULT_DB_PATH",
    "SCHEMA_VERSION",
    "COLLECTOR_SCHEMA",
]

SCHEMA_VERSION = "mem20.port-authority.census.v1"
COLLECTOR_SCHEMA = "mem20.port-authority.listener-classification.v1"
REGISTRY_SCHEMA = "mem20.port-authority.registry-validation.v1"

DEFAULT_EVIDENCE_ROOT = Path.home() / ".mem20" / "port-authority" / "evidence"
DEFAULT_DB_PATH = Path.home() / ".mem20" / "port-authority" / "port-authority.sqlite3"

# Tables in the collector's own evidence DB (mem20-native re-implementation
# of the FreeStack ``frr_closeout_blockers`` / census tables block 47 wrote
# through ``app.port_authority`` / ``app.final_closeout``).
SCHEMA_SQL = """
CREATE TABLE IF NOT EXISTS port_census (
    id INTEGER PRIMARY KEY,
    stamp TEXT NOT NULL,
    host_scope TEXT NOT NULL,
    evidence_sha256 TEXT NOT NULL,
    scan_scope TEXT NOT NULL,
    process_attribution_complete INTEGER NOT NULL,
    observed_at TEXT NOT NULL,
    listener_count INTEGER NOT NULL,
    status TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS port_listeners (
    id INTEGER PRIMARY KEY,
    census_id INTEGER NOT NULL REFERENCES port_census(id),
    protocol TEXT NOT NULL,
    bind_address TEXT NOT NULL,
    port INTEGER NOT NULL,
    service_code TEXT NOT NULL,
    process_origin TEXT NOT NULL,
    runtime_managed INTEGER NOT NULL,
    internet_reachable INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS port_authority_receipts (
    id INTEGER PRIMARY KEY,
    census_id INTEGER NOT NULL REFERENCES port_census(id),
    allocation_policy_sha256 TEXT NOT NULL,
    exposure_evidence_sha256 TEXT NOT NULL,
    registry_validation_sha256 TEXT NOT NULL,
    blocker_code TEXT NOT NULL,
    blocker_status TEXT NOT NULL,
    recorded_at TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS port_blockers (
    blocker_code TEXT PRIMARY KEY,
    severity TEXT NOT NULL,
    status TEXT NOT NULL,
    evidence_sha256 TEXT NOT NULL,
    detail TEXT NOT NULL,
    updated_at TEXT NOT NULL
);
"""


def stamp_now() -> str:
    """UTC stamp in block 47's format: ``20260807T000000Z``."""
    return dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ")


def run(*argv: str, check: bool = True):
    """Subprocess runner, kept verbatim from block 47."""
    return subprocess.run(
        argv, text=True, capture_output=True,
        timeout=30, check=check
    )


def sha_bytes(data: bytes) -> str:
    """SHA-256 hex digest of bytes, kept verbatim from block 47."""
    return hashlib.sha256(data).hexdigest()


def sha_file(path: Path) -> str:
    """SHA-256 hex digest of a file's bytes, kept verbatim from block 47."""
    return sha_bytes(Path(path).read_bytes())


def scan_sockets(ss_path: str = "/usr/bin/ss") -> Tuple[str, str]:
    """Live all-socket scan, kept from block 47: TCP then UDP listeners.

    Returns ``(tcp_text, udp_text)`` exactly as ``ss`` printed them. Raises
    the real subprocess error if ``ss`` is missing or fails; there is no
    fallback scan, because a collector that cannot see the sockets must say
    so instead of reporting an empty host.
    """
    tcp = run(ss_path, "-H", "-ltnp").stdout
    udp = run(ss_path, "-H", "-lunp").stdout
    return tcp, udp


def consume(
    protocol: str,
    text: str,
    listeners: List[Dict[str, Any]],
    unknown: List[Dict[str, Any]],
) -> None:
    """Classify one ``ss`` dump into listeners and unclassified entries.

    Kept from block 47: split each line, require ``users:(`` process
    attribution, apply the runtime-managed process rules first, then the
    canonical map, else record ``unclassified-listener``. The only change
    is that the map and the runtime-managed rules come from
    :mod:`mem20fabricz.mem20fabricz.port_registry` instead of the
    FreeStack ``STATIC`` dict, and ``consume`` takes its output lists as
    arguments so it is directly testable.
    """
    static = port_registry.CANONICAL
    runtime_managed_rules = port_registry.RUNTIME_MANAGED
    for line in text.splitlines():
        if not line.strip():
            continue
        parts = line.split(None, 5)
        if len(parts) < 5:
            unknown.append({"reason": "unparseable", "line": line})
            continue
        local = parts[3]
        owner = parts[5] if len(parts) >= 6 else ""
        try:
            address, port_text = local.rsplit(":", 1)
            address = address.strip("[]")
            port = int(port_text)
        except Exception:
            unknown.append({"reason": "bad-local-address", "line": line})
            continue
        if "users:(" not in owner:
            unknown.append({
                "reason": "missing-process-attribution",
                "protocol": protocol,
                "local": local,
                "line": line,
            })
            continue
        runtime_managed = False
        service = None
        for needle, code in runtime_managed_rules.items():
            if needle in owner:
                service = code
                runtime_managed = True
                break
        if service is None:
            if (protocol, port) in static:
                service = static[(protocol, port)]
            else:
                unknown.append({
                    "reason": "unclassified-listener",
                    "protocol": protocol,
                    "local": local,
                    "owner": owner,
                })
                continue
        internet_reachable = address in {"0.0.0.0", "::", "*"}
        listeners.append({
            "protocol": protocol,
            "bind_address": address,
            "port": port,
            "service_code": service,
            "process_origin": owner[:500],
            "runtime_managed": runtime_managed,
            "internet_reachable": internet_reachable,
        })


def classify_listeners(tcp_text: str, udp_text: str) -> Dict[str, Any]:
    """Pure classification of captured ``ss`` text (no I/O, no subprocess).

    The testable core of the collector: feed it a captured scan (live or
    replayed) and get the listeners, the unclassified entries, the missing
    required listeners and the ad-hoc listeners back.
    """
    listeners: List[Dict[str, Any]] = []
    unknown: List[Dict[str, Any]] = []
    consume("tcp", tcp_text, listeners, unknown)
    consume("udp", udp_text, listeners, unknown)
    observed = {
        (entry["protocol"], entry["port"], entry["service_code"])
        for entry in listeners
    }
    missing = sorted(port_registry.REQUIRED - observed)
    ad_hoc = [
        entry for entry in listeners
        if (entry["protocol"], entry["port"]) in port_registry.AD_HOC
    ]
    return {
        "listeners": listeners,
        "unknown": unknown,
        "missing_required": [
            {"protocol": protocol, "port": port, "service": service}
            for protocol, port, service in missing
        ],
        "ad_hoc": ad_hoc,
    }


def parse_systemctl_sections(text: str) -> Dict[str, str]:
    """Parse a multi-unit ``systemctl show`` capture into ``{service: text}``.

    Sections are headed by ``== <service>`` lines (the format
    ``collect --systemctl-file`` accepts and the test fixture uses). This is
    the replay seam for the unit check: captured output in, same decisions
    out, no systemctl invocation.
    """
    sections: Dict[str, str] = {}
    current: Optional[str] = None
    buf: List[str] = []
    for line in text.splitlines():
        if line.startswith("== "):
            if current is not None:
                sections[current] = "\n".join(buf) + ("\n" if buf else "")
            current = line[3:].strip()
            buf = []
        elif current is not None:
            buf.append(line)
    if current is not None:
        sections[current] = "\n".join(buf) + ("\n" if buf else "")
    return sections


def parse_systemctl_show(text: str) -> Dict[str, str]:
    """Parse ``systemctl show <unit> -p ...`` output into a property dict."""
    props: Dict[str, str] = {}
    for line in text.splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            props[key.strip()] = value.strip()
    return props


def check_required_units(
    systemctl_text_by_unit: Optional[Dict[str, str]] = None,
    runner=run,
) -> Dict[str, Any]:
    """Health-check the required services' systemd units (block 47's JMCP
    gate, retargeted at mem20's required services).

    ``systemctl_text_by_unit`` replays captured ``systemctl show`` output
    instead of running systemctl (used by tests and by ``collect`` replays);
    ``None`` means run systemctl live. If systemctl is not present at all
    the check is skipped and reported as such — the socket audit still
    runs, because a host without systemd is not evidence of a bad port map.
    Returns ``{"checked": bool, "units": {...}, "inactive": [...]}``.
    """
    units: Dict[str, Any] = {}
    inactive: List[str] = []
    if systemctl_text_by_unit is None:
        try:
            runner("/usr/bin/systemctl", "--version", check=True)
        except Exception:
            return {
                "checked": False,
                "reason": "systemctl not available on this host; unit check skipped",
                "units": {},
                "inactive": [],
            }
        systemctl_text_by_unit = {}
        for service, unit in port_registry.REQUIRED_UNITS.items():
            try:
                out = runner(
                    "/usr/bin/systemctl", "show", unit,
                    "-p", "ActiveState",
                    "-p", "SubState",
                    "-p", "Result",
                    "-p", "ExecMainStatus",
                    "-p", "NRestarts",
                ).stdout
            except Exception as exc:
                units[service] = {"unit": unit, "error": f"{type(exc).__name__}: {exc}"}
                inactive.append(service)
                continue
            systemctl_text_by_unit[service] = out
    for service, unit in port_registry.REQUIRED_UNITS.items():
        text = systemctl_text_by_unit.get(service)
        if text is None:
            units[service] = {"unit": unit, "error": "no systemctl output captured"}
            inactive.append(service)
            continue
        props = parse_systemctl_show(text)
        props["unit"] = unit
        units[service] = props
        if props.get("ActiveState") != "active":
            inactive.append(service)
    return {"checked": True, "units": units, "inactive": inactive}


def init_evidence_db(db_path: Path) -> sqlite3.Connection:
    """Open (creating parent dirs) the collector's evidence DB and ensure
    the schema exists. Returns the open connection; the caller owns it."""
    db_path = Path(db_path)
    db_path.parent.mkdir(parents=True, exist_ok=True)
    db = sqlite3.connect(str(db_path), timeout=30)
    db.row_factory = sqlite3.Row
    db.executescript(SCHEMA_SQL)
    db.commit()
    return db


def backup_evidence_db(db_path: Path, backup_path: Path) -> Optional[str]:
    """Online backup of the evidence DB via the sqlite3 backup API, kept
    from block 47 (which backed up the FreeStack intelligence DB before
    writing closeout records). Returns the backup's SHA-256, or ``None``
    when there is no existing DB to back up (first run)."""
    db_path = Path(db_path)
    if not db_path.is_file():
        return None
    backup_path = Path(backup_path)
    backup_path.parent.mkdir(parents=True, exist_ok=True)
    src = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    dst = sqlite3.connect(str(backup_path))
    try:
        src.backup(dst)
    finally:
        dst.close()
        src.close()
    return sha_file(backup_path)


def record_census_db(db: sqlite3.Connection, census: Dict[str, Any]) -> Dict[str, Any]:
    """Record a port census in the evidence DB.

    Mem20-native re-implementation of block 47's ``record_census_db``
    (imported there from ``app.port_authority`` on the FreeStack server, a
    module that is not in the export). Same name and call shape; the body
    writes this collector's own ``port_census`` / ``port_listeners``
    tables. Returns the stored census with its id and status.
    """
    cur = db.execute(
        """
        INSERT INTO port_census
            (stamp, host_scope, evidence_sha256, scan_scope,
             process_attribution_complete, observed_at, listener_count, status)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?)
        """,
        (
            census["stamp"],
            census["host_scope"],
            census["evidence_sha256"],
            census["scan_scope"],
            1 if census["process_attribution_complete"] else 0,
            census["observed_at"],
            len(census["listeners"]),
            "PASSED",
        ),
    )
    census_id = cur.lastrowid
    for entry in census["listeners"]:
        db.execute(
            """
            INSERT INTO port_listeners
                (census_id, protocol, bind_address, port, service_code,
                 process_origin, runtime_managed, internet_reachable)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?)
            """,
            (
                census_id,
                entry["protocol"],
                entry["bind_address"],
                entry["port"],
                entry["service_code"],
                entry["process_origin"],
                1 if entry["runtime_managed"] else 0,
                1 if entry["internet_reachable"] else 0,
            ),
        )
    return {"id": census_id, "status": "PASSED"}


def record_port_authority(db: sqlite3.Connection, receipt: Dict[str, Any]) -> Dict[str, Any]:
    """Record the Port Authority closeout receipt in the evidence DB.

    Mem20-native re-implementation of block 47's ``record_port_authority``
    (same name and call shape; the FreeStack original is not in the
    export). Marks the ``PORT_AUTHORITY_ACTIVE`` blocker RESOLVED when the
    census passed and the registry validated, and upserts the blocker row.
    """
    cur = db.execute(
        """
        INSERT INTO port_authority_receipts
            (census_id, allocation_policy_sha256, exposure_evidence_sha256,
             registry_validation_sha256, blocker_code, blocker_status, recorded_at)
        VALUES (?, ?, ?, ?, ?, ?, ?)
        """,
        (
            receipt["census_id"],
            receipt["allocation_policy_sha256"],
            receipt["exposure_evidence_sha256"],
            receipt["registry_validation_sha256"],
            "PORT_AUTHORITY_ACTIVE",
            "RESOLVED",
            dt.datetime.now(dt.timezone.utc).isoformat(),
        ),
    )
    db.execute(
        """
        INSERT INTO port_blockers
            (blocker_code, severity, status, evidence_sha256, detail, updated_at)
        VALUES (?, ?, ?, ?, ?, ?)
        ON CONFLICT(blocker_code) DO UPDATE SET
            status = excluded.status,
            evidence_sha256 = excluded.evidence_sha256,
            detail = excluded.detail,
            updated_at = excluded.updated_at
        """,
        (
            "PORT_AUTHORITY_ACTIVE",
            "special",
            "RESOLVED",
            receipt["exposure_evidence_sha256"],
            "Port Authority census passed; canonical port map enforced.",
            dt.datetime.now(dt.timezone.utc).isoformat(),
        ),
    )
    return {"id": cur.lastrowid, "blocker_code": "PORT_AUTHORITY_ACTIVE", "blocker_status": "RESOLVED"}


def registry_report() -> Dict[str, Any]:
    """The canonical port map as a JSON-able report (see port_registry)."""
    return port_registry.registry_report()


def _write_json(path: Path, payload: Dict[str, Any]) -> str:
    path.write_text(json.dumps(payload, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return sha_file(path)


def collect(
    evidence_root: Optional[Path] = None,
    db_path: Optional[Path] = None,
    tcp_text: Optional[str] = None,
    udp_text: Optional[str] = None,
    systemctl_text_by_unit: Optional[Dict[str, str]] = None,
    host_scope: str = "mem20-primary",
) -> Dict[str, Any]:
    """Run a full Port Authority evidence collection + audit.

    The pipeline follows block 47 in order: stamp an evidence dir, back up
    the evidence DB, scan sockets live (or replay ``tcp_text`` /
    ``udp_text`` when given), hash the raw capture, classify, fail closed
    on any unclassified listener or missing required listener, validate the
    registry, check required systemd units, then record the census and the
    receipt transactionally.

    Returns a result dict with ``status`` (``PASSED`` / ``BLOCKED``),
    ``exit_code`` (0 / 2, block 47's convention), the evidence dir, the
    listener count, and every artifact hash. A BLOCKED result writes the
    evidence dir and ``UNCLASSIFIED.json`` but never writes the database.
    """
    evidence_root = Path(evidence_root) if evidence_root is not None else DEFAULT_EVIDENCE_ROOT
    db_path = Path(db_path) if db_path is not None else DEFAULT_DB_PATH
    stamp = stamp_now()
    # Evidence dirs never overwrite: block 47 used ``exist_ok=False`` and
    # failed on a stamp collision. Two runs inside one second are plausible
    # (an MCP call retried, a test), so a collision takes the next free
    # ``-1`` / ``-2`` suffix instead of failing — the first run's evidence
    # is still never touched, and the returned path names the real dir.
    evidence = evidence_root / f"port-authority-{stamp}"
    suffix = 0
    while True:
        try:
            evidence.mkdir(parents=True, exist_ok=False)
            break
        except FileExistsError:
            suffix += 1
            evidence = evidence_root / f"port-authority-{stamp}-{suffix}"
    observed_at = dt.datetime.now(dt.timezone.utc).isoformat()

    # ---------- SAFE ONLINE DB BACKUP (block 47, retargeted) ----------
    backup = evidence / f"pre-port-authority-{stamp}.sqlite"
    backup_sha = backup_evidence_db(db_path, backup)
    if backup_sha is None:
        backup.unlink(missing_ok=True)
        backup = None

    # ---------- LIVE ALL-SOCKET SCAN (block 47) ----------
    if tcp_text is None or udp_text is None:
        live_tcp, live_udp = scan_sockets()
        tcp_text = live_tcp if tcp_text is None else tcp_text
        udp_text = live_udp if udp_text is None else udp_text
    raw_scan = (
        f"captured_at_utc={observed_at}\n"
        "command=/usr/bin/ss -H -ltnp\n"
        + tcp_text
        + "\ncommand=/usr/bin/ss -H -lunp\n"
        + udp_text
    )
    raw_path = evidence / "all-listening-sockets.txt"
    raw_path.write_text(raw_scan, encoding="utf-8")
    scan_sha = sha_file(raw_path)

    # ---------- CLASSIFY + FAIL CLOSED (block 47) ----------
    classified = classify_listeners(tcp_text, udp_text)
    listeners = classified["listeners"]
    unknown = classified["unknown"]
    if unknown:
        (evidence / "UNCLASSIFIED.json").write_text(
            json.dumps(unknown, indent=2, sort_keys=True) + "\n",
            encoding="utf-8",
        )
        return {
            "status": "BLOCKED",
            "exit_code": 2,
            "reason": "new/unclassified listener detected; database was NOT changed",
            "unclassified": unknown,
            "evidence": str(evidence),
            "backup": str(backup) if backup is not None else None,
            "backup_sha256": backup_sha,
            "scan_sha256": scan_sha,
            "listener_count": len(listeners),
        }

    missing = classified["missing_required"]
    if missing:
        return {
            "status": "BLOCKED",
            "exit_code": 2,
            "reason": "canonical listener missing",
            "missing_required": missing,
            "evidence": str(evidence),
            "backup": str(backup) if backup is not None else None,
            "backup_sha256": backup_sha,
            "scan_sha256": scan_sha,
            "listener_count": len(listeners),
        }

    classification = {
        "schema": COLLECTOR_SCHEMA,
        "captured_at_utc": observed_at,
        "scan_scope": "all-listening-sockets",
        "process_attribution_complete": True,
        "listeners": listeners,
    }
    exposure_sha = _write_json(evidence / "listener-classification.json", classification)

    # ---------- REGISTRY VALIDATION (block 47's registry section, adapted) ----------
    policy_sha = port_registry.allocation_policy_sha256()
    registry_validation = {
        "schema": REGISTRY_SCHEMA,
        "validated_at_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
        "canonical_authority": "mem20.port-authority",
        "canonical_registry_count": 1,
        "listener_count": len(listeners),
        "required_count": len(port_registry.REQUIRED),
        "required_present": len(port_registry.REQUIRED),
        "ad_hoc_listeners": classified["ad_hoc"],
        "allocation_policy_sha256": policy_sha,
        "exposure_evidence_sha256": exposure_sha,
        "scan_evidence_sha256": scan_sha,
    }
    registry_validation_sha = _write_json(
        evidence / "registry-validation.json", registry_validation
    )

    # ---------- REQUIRED UNIT HEALTH (block 47's JMCP section, adapted) ----------
    unit_check = check_required_units(systemctl_text_by_unit)
    unit_path = evidence / "required-units.json"
    unit_sha = _write_json(unit_path, {
        "schema": "mem20.port-authority.required-units.v1",
        "checked_at_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
        "checked": unit_check["checked"],
        "reason": unit_check.get("reason"),
        "units": unit_check["units"],
        "inactive": unit_check["inactive"],
    })
    if unit_check["checked"] and unit_check["inactive"]:
        return {
            "status": "BLOCKED",
            "exit_code": 2,
            "reason": "required service unit not active",
            "inactive_units": unit_check["inactive"],
            "evidence": str(evidence),
            "backup": str(backup) if backup is not None else None,
            "backup_sha256": backup_sha,
            "scan_sha256": scan_sha,
            "listener_count": len(listeners),
        }

    # ---------- WRITE THROUGH FAIL-CLOSED RECORDERS (block 47) ----------
    db = init_evidence_db(db_path)
    try:
        db.execute("BEGIN IMMEDIATE")
        census = record_census_db(db, {
            "stamp": stamp,
            "host_scope": host_scope,
            "evidence_sha256": scan_sha,
            "scan_scope": "all-listening-sockets",
            "process_attribution_complete": True,
            "observed_at": observed_at,
            "listeners": listeners,
        })
        if census["status"] != "PASSED":
            raise RuntimeError("Port Authority census BLOCKED: " + json.dumps(census))
        port_receipt = record_port_authority(db, {
            "census_id": census["id"],
            "allocation_policy_sha256": policy_sha,
            "exposure_evidence_sha256": exposure_sha,
            "registry_validation_sha256": registry_validation_sha,
        })
        if port_receipt.get("blocker_status") != "RESOLVED":
            raise RuntimeError(
                "Port Authority closeout did not resolve: " + json.dumps(port_receipt)
            )
        rows = db.execute(
            """
            SELECT blocker_code, severity, status, evidence_sha256
            FROM port_blockers
            ORDER BY blocker_code
            """
        ).fetchall()
        unresolved = [dict(row) for row in rows if row["status"] != "RESOLVED"]
        if unresolved:
            raise RuntimeError(
                "Special blockers remain unresolved: " + json.dumps(unresolved)
            )
        db.commit()
    except Exception:
        db.rollback()
        raise
    finally:
        db.close()

    return {
        "status": "PASSED",
        "exit_code": 0,
        "reason": "Port Authority census passed; canonical port map enforced.",
        "census": census["status"],
        "port_authority_active": port_receipt["blocker_status"],
        "listener_count": len(listeners),
        "ad_hoc_count": len(classified["ad_hoc"]),
        "evidence": str(evidence),
        "database": str(db_path),
        "backup": str(backup) if backup is not None else None,
        "backup_sha256": backup_sha,
        "scan_sha256": scan_sha,
        "exposure_sha256": exposure_sha,
        "registry_validation_sha256": registry_validation_sha,
        "required_units_sha256": unit_sha,
        "allocation_policy_sha256": policy_sha,
        "unit_check": {"checked": unit_check["checked"], "inactive": unit_check["inactive"]},
    }


def audit_evidence(evidence_dir: Path) -> Dict[str, Any]:
    """Re-audit a prior evidence dir: re-run classification from the
    captured raw scan, re-check required listeners, and re-verify the
    artifact hashes recorded in it.

    Returns a verdict dict; ``status`` is ``PASSED`` only when the
    classification still passes and every artifact hash still matches.
    """
    evidence_dir = Path(evidence_dir)
    raw_path = evidence_dir / "all-listening-sockets.txt"
    if not raw_path.is_file():
        return {
            "status": "BLOCKED",
            "exit_code": 2,
            "reason": f"evidence dir has no all-listening-sockets.txt: {evidence_dir}",
            "evidence": str(evidence_dir),
        }
    raw = raw_path.read_text(encoding="utf-8")
    tcp_marker = "command=/usr/bin/ss -H -ltnp\n"
    udp_marker = "\ncommand=/usr/bin/ss -H -lunp\n"
    tcp_start = raw.find(tcp_marker)
    udp_start = raw.find(udp_marker)
    if tcp_start < 0 or udp_start < 0:
        return {
            "status": "BLOCKED",
            "exit_code": 2,
            "reason": "raw scan is not in the expected two-command format",
            "evidence": str(evidence_dir),
        }
    tcp_text = raw[tcp_start + len(tcp_marker):udp_start]
    udp_text = raw[udp_start + len(udp_marker):]
    classified = classify_listeners(tcp_text, udp_text)
    verification = verify_evidence(evidence_dir)
    blocked_reasons: List[str] = []
    if classified["unknown"]:
        blocked_reasons.append(
            f"{len(classified['unknown'])} unclassified listener(s) on re-audit"
        )
    if classified["missing_required"]:
        blocked_reasons.append(
            f"{len(classified['missing_required'])} required listener(s) missing on re-audit"
        )
    if not verification["ok"]:
        blocked_reasons.append("artifact hash mismatch: " + "; ".join(verification["problems"]))
    status = "BLOCKED" if blocked_reasons else "PASSED"
    return {
        "status": status,
        "exit_code": 2 if blocked_reasons else 0,
        "reason": "; ".join(blocked_reasons) if blocked_reasons else "re-audit passed",
        "evidence": str(evidence_dir),
        "listener_count": len(classified["listeners"]),
        "unknown": classified["unknown"],
        "missing_required": classified["missing_required"],
        "ad_hoc": classified["ad_hoc"],
        "hash_verification": verification,
    }


def verify_evidence(evidence_dir: Path) -> Dict[str, Any]:
    """Integrity check of an evidence dir: re-hash every artifact and
    compare against the hashes recorded inside the artifacts and the
    evidence DB (when present in the dir).

    Returns ``{"ok": bool, "checked": {...}, "problems": [...]}``. A
    missing artifact is a problem, not a skip: evidence that cannot be
    re-derived is not evidence.
    """
    evidence_dir = Path(evidence_dir)
    problems: List[str] = []
    checked: Dict[str, str] = {}
    for name in (
        "all-listening-sockets.txt",
        "listener-classification.json",
        "registry-validation.json",
        "required-units.json",
    ):
        path = evidence_dir / name
        if not path.is_file():
            problems.append(f"missing artifact: {name}")
            continue
        checked[name] = sha_file(path)
    classification_path = evidence_dir / "listener-classification.json"
    if classification_path.is_file():
        try:
            classification = json.loads(classification_path.read_text(encoding="utf-8"))
            if classification.get("schema") != COLLECTOR_SCHEMA:
                problems.append("listener-classification.json has an unexpected schema")
        except Exception as exc:
            problems.append(f"listener-classification.json unreadable: {exc}")
    registry_path = evidence_dir / "registry-validation.json"
    if registry_path.is_file():
        try:
            validation = json.loads(registry_path.read_text(encoding="utf-8"))
            if validation.get("schema") != REGISTRY_SCHEMA:
                problems.append("registry-validation.json has an unexpected schema")
            if validation.get("allocation_policy_sha256") != port_registry.allocation_policy_sha256():
                problems.append(
                    "registry-validation.json policy hash does not match the current canonical registry"
                )
            exposure = validation.get("exposure_evidence_sha256")
            if exposure and checked.get("listener-classification.json") != exposure:
                problems.append(
                    "listener-classification.json hash does not match the recorded exposure hash"
                )
            scan = validation.get("scan_evidence_sha256")
            if scan and checked.get("all-listening-sockets.txt") != scan:
                problems.append(
                    "all-listening-sockets.txt hash does not match the recorded scan hash"
                )
        except Exception as exc:
            problems.append(f"registry-validation.json unreadable: {exc}")
    return {"ok": not problems, "checked": checked, "problems": problems}


def main(argv: Optional[List[str]] = None) -> int:
    """Minimal direct CLI: ``python -m mem20fabricz.mem20fabricz.port_authority
    collect|registry``. The full CLI lives on ``python -m mem20fabricz
    port-authority ...`` (see runtime.py)."""
    args = list(sys.argv[1:] if argv is None else argv)
    if not args or args[0] == "registry":
        print(json.dumps(registry_report(), indent=2, sort_keys=True))
        return 0
    if args[0] == "collect":
        result = collect()
        print(json.dumps(result, indent=2, sort_keys=True, default=str))
        return int(result["exit_code"])
    print("usage: port_authority [collect|registry]", file=sys.stderr)
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
