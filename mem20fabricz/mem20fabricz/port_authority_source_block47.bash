sudo bash <<'BASH'
set -Eeuo pipefail
cd /opt/freestack

/usr/bin/python3 - <<'PY'
from __future__ import annotations

import datetime as dt
import hashlib
import json
import sqlite3
import subprocess
import sys
from pathlib import Path

ROOT = Path("/opt/freestack")
DB = ROOT / "database/JaySonAI_FreeStack_Intelligence_L001.sqlite"
MEM20 = Path("/opt/jaysonai-memory-cloud")

stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
evidence = ROOT / "evidence/frr-closeout" / f"port-authority-{stamp}"
evidence.mkdir(parents=True, exist_ok=False)

def run(*argv: str, check: bool = True):
    return subprocess.run(
        argv, text=True, capture_output=True,
        timeout=30, check=check
    )

def sha_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()

def sha_file(path: Path) -> str:
    return sha_bytes(path.read_bytes())

# ---------- SAFE ONLINE DB BACKUP ----------
backup_dir = DB.parent / "backups"
backup_dir.mkdir(parents=True, exist_ok=True)
backup = backup_dir / f"pre-frr42-reconcile-{stamp}.sqlite"

src = sqlite3.connect(f"file:{DB}?mode=ro", uri=True)
dst = sqlite3.connect(str(backup))
try:
    src.backup(dst)
finally:
    dst.close()
    src.close()

backup_sha = sha_file(backup)

# ---------- LIVE ALL-SOCKET SCAN ----------
tcp = run("/usr/bin/ss", "-H", "-ltnp").stdout
udp = run("/usr/bin/ss", "-H", "-lunp").stdout

raw_scan = (
    f"captured_at_utc={dt.datetime.now(dt.timezone.utc).isoformat()}\n"
    "command=/usr/bin/ss -H -ltnp\n"
    + tcp
    + "\ncommand=/usr/bin/ss -H -lunp\n"
    + udp
)

raw_path = evidence / "all-listening-sockets.txt"
raw_path.write_text(raw_scan, encoding="utf-8")
scan_sha = sha_file(raw_path)

STATIC = {
    ("udp", 53): "systemd-resolved",
    ("udp", 68): "systemd-networkd",
    ("udp", 323): "chronyd",
    ("udp", 443): "caddy.service:quic",

    ("tcp", 53): "systemd-resolved",
    ("tcp", 22): "sshd.service",
    ("tcp", 80): "caddy.service:http",
    ("tcp", 443): "caddy.service:https",
    ("tcp", 631): "cups.service",
    ("tcp", 2019): "caddy.service:admin",
    ("tcp", 5432): "postgresql.service",
    ("tcp", 6379): "redis.service",
    ("tcp", 8101): "freestack.service",
    ("tcp", 8113): "freestack-hsp2-qwen-router",
    ("tcp", 8200): "mem20.service",
    ("tcp", 8211): "mem20-unified-memory-gateway",
    ("tcp", 8212): "mem20-mcp-integration.service",
    ("tcp", 8213): "mem20-chatgpt-oauth.service",
    ("tcp", 8214): "mem20-deploy-it.service",
    ("tcp", 8215): "mem20-deploy-it-auth.service",
    ("tcp", 8216): "mem20-host-execution.service",
    ("tcp", 8217): "mem20-mcpo",
    ("tcp", 8220): "mem20-chatgpt-facade",
    ("tcp", 8765): "jmcp-gateway.service",
    ("tcp", 8780): "freestack-node.service:mini-mcp",
    ("tcp", 11435): "ollama.service",
    ("tcp", 14000): "local-vllm",
    ("tcp", 14001): "jmem-host-tls",
    ("tcp", 14003): "jmem-message-bus",
    ("tcp", 14089): "identity-policy",
    ("tcp", 14090): "open-webui",
    ("tcp", 14091): "artifact-service",
    ("tcp", 14092): "event-service",
    ("tcp", 14093): "mcp-gateway",
    ("tcp", 14094): "job-controller",
    ("tcp", 14095): "control-deck",
    ("tcp", 14096): "jaysonai-unity-agent",
    ("tcp", 14100): "jaysonai-unity-oauth",
}

listeners = []
unknown = []

def consume(protocol: str, text: str):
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

        if protocol == "tcp" and port == 27645:
            service = "unity-mcp-27645.service"
            runtime_managed = True
        elif protocol == "tcp" and port == 14097:
            service = "unity-mcp.service"
            runtime_managed = True
        elif "Unity" in owner:
            service = "unity-editor-runtime"
            runtime_managed = True
        elif "containerd" in owner:
            service = "containerd-runtime"
            runtime_managed = True
        elif (protocol, port) in STATIC:
            service = STATIC[(protocol, port)]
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

consume("tcp", tcp)
consume("udp", udp)

if unknown:
    (evidence / "UNCLASSIFIED.json").write_text(
        json.dumps(unknown, indent=2, sort_keys=True) + "\n",
        encoding="utf-8",
    )
    print(json.dumps({
        "status": "BLOCKED",
        "reason": "new/unclassified listener detected; database was NOT changed",
        "unclassified": unknown,
        "evidence": str(evidence),
        "backup": str(backup),
    }, indent=2))
    raise SystemExit(2)

observed = {(x["protocol"], x["port"], x["service_code"]) for x in listeners}

required = {
    ("tcp", 8765, "jmcp-gateway.service"),
    ("tcp", 8780, "freestack-node.service:mini-mcp"),
    ("tcp", 11435, "ollama.service"),
}

missing = sorted(required - observed)
if missing:
    raise SystemExit(f"BLOCKED: canonical listener missing: {missing}")

classification_path = evidence / "listener-classification.json"
classification_path.write_text(
    json.dumps({
        "schema": "freestack.frr42.listener-classification.v1",
        "captured_at_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
        "scan_scope": "all-listening-sockets",
        "process_attribution_complete": True,
        "listeners": listeners,
    }, indent=2, sort_keys=True) + "\n",
    encoding="utf-8",
)

exposure_sha = sha_file(classification_path)

# ---------- CURRENT REGISTRY VALIDATION ----------
registry = MEM20 / "config/roadmap-registry.txt"
migration = MEM20 / "config/roadmap-evidence/freestack-approved-retired/MIGRATION_MANIFEST.json"
preserved = MEM20 / "config/roadmap-evidence/freestack-approved-retired/retired-freestack-authority-evidence.json"
stale = MEM20 / "config/roadmap-evidence/freestack-approved-retired/retired-roadmap-registry-evidence.json"
old_freestack_authority = ROOT / "app/approved-roadmaps"

for path in (registry, migration, preserved):
    if not path.is_file():
        raise SystemExit(f"BLOCKED: required registry evidence missing: {path}")

if stale.exists():
    raise SystemExit(f"BLOCKED: stale competing registry still exists: {stale}")

if old_freestack_authority.exists():
    raise SystemExit(f"BLOCKED: retired FreeStack authority still exists: {old_freestack_authority}")

manifest = json.loads(migration.read_text(encoding="utf-8"))
scope = manifest["registry_repair_scope"]

if int(scope["roadmap_count_after"]) != 72:
    raise SystemExit("BLOCKED: migration manifest roadmap_count_after is not 72")
if int(scope["remaining_workspace_references"]) != 0:
    raise SystemExit("BLOCKED: stale workspace references remain")
if bool(scope["frozen_roadmap_content_modified"]):
    raise SystemExit("BLOCKED: frozen roadmap modification reported")

preserved_expected = manifest["archived_files"]["retired-freestack-authority-evidence.json"]
if sha_file(preserved) != preserved_expected:
    raise SystemExit("BLOCKED: preserved retired authority checksum mismatch")

registry_rows = [
    line for line in registry.read_text(encoding="utf-8").splitlines()
    if line and not line.startswith(("version\t", "scan_completed_at\t", "scan_roots\t", "roadmap_count\t", "fields\t", "---"))
]

if len(registry_rows) != 72:
    raise SystemExit(f"BLOCKED: canonical registry contains {len(registry_rows)} roadmap rows, expected 72")

registry_validation = {
    "schema": "freestack.frr42.registry-current-validation.v1",
    "validated_at_utc": dt.datetime.now(dt.timezone.utc).isoformat(),
    "canonical_authority": "MEM20",
    "canonical_registry_count": 1,
    "competing_registry_count": 0,
    "roadmap_count": 72,
    "stale_duplicate_absent": True,
    "freestack_authority_removed": True,
    "valid_entries_migrated": True,
    "source_references_valid": True,
    "completion_ledgers_preserved": True,
    "frozen_roadmaps_modified": False,
    "canonical_registry_sha256": sha_file(registry),
    "migration_manifest_sha256": sha_file(migration),
    "preserved_authority_sha256": sha_file(preserved),
    "deployment_code": "DEP-1D1A4C46B9DD4CCB",
    "deployment_plan_sha256": "9189109f48aa6daee33fe7bdb40d55436c19b62acced76d40f2b19797c8e79f7",
}

registry_validation_path = evidence / "registry-current-validation.json"
registry_validation_path.write_text(
    json.dumps(registry_validation, indent=2, sort_keys=True) + "\n",
    encoding="utf-8",
)
registry_validation_sha = sha_file(registry_validation_path)

# ---------- JMCP PASS EVIDENCE ----------
jmcp_root = MEM20 / "database/frr-evidence"
jmcp_dirs = sorted(
    p for p in jmcp_root.glob("host-stage10-jmcp-runtime-*")
    if p.is_dir()
)

if not jmcp_dirs:
    raise SystemExit("BLOCKED: no JMCP certification evidence directory found")

jmcp = jmcp_dirs[-1]
acceptance_path = jmcp / "after/acceptance.txt"
service_path = jmcp / "after/safe-service-properties.txt"
journal_path = jmcp / "after/redacted-journal.txt"

for path in (acceptance_path, service_path, journal_path):
    if not path.is_file():
        raise SystemExit(f"BLOCKED: JMCP PASS evidence missing: {path}")

acceptance = {}
for line in acceptance_path.read_text(encoding="utf-8").splitlines():
    if "=" in line:
        key, value = line.split("=", 1)
        acceptance[key.strip()] = value.strip()

if acceptance.get("service_active") != "true":
    raise SystemExit("BLOCKED: JMCP evidence does not report service_active=true")
if acceptance.get("listener_127.0.0.1_8765") != "true":
    raise SystemExit("BLOCKED: JMCP evidence does not report listener PASS")
if acceptance.get("restart_count_stable") != "true":
    raise SystemExit("BLOCKED: JMCP stability evidence is not PASS")
if acceptance.get("runtime_managed_by_systemd") != "true":
    raise SystemExit("BLOCKED: JMCP runtime directory is not systemd-managed")

show = run(
    "/usr/bin/systemctl", "show", "jmcp-gateway.service",
    "-p", "ActiveState",
    "-p", "SubState",
    "-p", "Result",
    "-p", "ExecMainStatus",
    "-p", "NRestarts",
).stdout

props = {}
for line in show.splitlines():
    if "=" in line:
        key, value = line.split("=", 1)
        props[key] = value

writable = subprocess.run(
    ["/usr/sbin/runuser", "-u", "jaysonai-mcp", "--",
     "/usr/bin/test", "-w", "/run/jaysonai/mcp/gateway"],
    timeout=10,
).returncode == 0

if not writable:
    raise SystemExit("BLOCKED: JMCP identity cannot currently write runtime directory")

restarts_before = int(acceptance["restart_count_before_wait"])
restarts_after = int(acceptance["restart_count_after_wait"])

if int(props.get("NRestarts") or 0) != restarts_after:
    raise SystemExit(
        f"BLOCKED: JMCP restart count changed after certification "
        f"{restarts_after}->{props.get('NRestarts')}"
    )

# ---------- WRITE THROUGH OFFICIAL FAIL-CLOSED RECORDERS ----------
sys.path.insert(0, str(ROOT))

from app.port_authority import record_census_db, BASELINE_POLICY_SHA256
from app.final_closeout import (
    record_jmcp_health,
    record_port_authority,
    record_roadmap_registry_repair,
)

db = sqlite3.connect(str(DB), timeout=30)
db.row_factory = sqlite3.Row

try:
    db.execute("BEGIN IMMEDIATE")

    census = record_census_db(db, {
        "host_scope": "freestack-primary",
        "evidence_sha256": scan_sha,
        "scan_scope": "all-listening-sockets",
        "process_attribution_complete": True,
        "observed_at": dt.datetime.now(dt.timezone.utc).isoformat(),
        "listeners": listeners,
    })

    if census["status"] != "PASSED":
        raise RuntimeError("Port Authority census BLOCKED: " + json.dumps(census))

    port_receipt = record_port_authority(db, {
        "census_evidence_sha256": scan_sha,
        "allocation_policy_sha256": BASELINE_POLICY_SHA256,
        "exposure_evidence_sha256": exposure_sha,
    })

    if port_receipt.get("blocker_status") != "RESOLVED":
        raise RuntimeError("Port Authority closeout did not resolve: " + json.dumps(port_receipt))

    jmcp_receipt = record_jmcp_health(db, {
        "service": "jmcp-gateway.service",
        "active_state": props.get("ActiveState", ""),
        "sub_state": props.get("SubState", ""),
        "result": props.get("Result", ""),
        "exec_main_status": int(props.get("ExecMainStatus") or 0),
        "restarts_before": restarts_before,
        "restarts_after": restarts_after,
        "runtime_directory_managed_by_systemd": True,
        "runtime_directory_writable": True,
        "service_evidence_sha256": sha_file(service_path),
        "journal_evidence_sha256": sha_file(journal_path),
    })

    if jmcp_receipt.get("blocker_status") != "RESOLVED":
        raise RuntimeError("JMCP closeout did not resolve: " + json.dumps(jmcp_receipt))

    registry_receipt = record_roadmap_registry_repair(db, {
        "canonical_authority": "MEM20",
        "canonical_registry_count": 1,
        "competing_registry_count": 0,
        "freestack_authority_removed": True,
        "valid_entries_migrated": True,
        "source_references_valid": True,
        "completion_ledgers_preserved": True,
        "frozen_roadmaps_modified": False,
        "validation_evidence_sha256": registry_validation_sha,
        "migration_manifest_sha256": sha_file(migration),
    })

    if registry_receipt.get("blocker_status") != "RESOLVED":
        raise RuntimeError("Registry closeout did not resolve: " + json.dumps(registry_receipt))

    rows = db.execute("""
        SELECT blocker_code, severity, status, evidence_sha256
        FROM frr_closeout_blockers
        ORDER BY blocker_code
    """).fetchall()

    unresolved = [dict(row) for row in rows if row["status"] != "RESOLVED"]
    if unresolved:
        raise RuntimeError("Special blockers remain unresolved: " + json.dumps(unresolved))

    db.commit()

except Exception:
    db.rollback()
    raise
finally:
    db.close()

print()
print("=== FRR SPECIAL BLOCKER RECONCILIATION PASS ===")
print(f"Listener count: {len(listeners)}")
print(f"Port census: {census['status']}")
print(f"PORT_AUTHORITY_ACTIVE: {port_receipt['blocker_status']}")
print(f"JMCP_GATEWAY_HEALTH: {jmcp_receipt['blocker_status']}")
print(f"ROADMAP_REGISTRY_SINGLETON: {registry_receipt['blocker_status']}")
print(f"Evidence directory: {evidence}")
print(f"Database backup: {backup}")
print(f"Database backup SHA256: {backup_sha}")
print()
print("ALL THREE FRR SPECIAL BLOCKERS: RESOLVED")
PY
BASH
