"""Patricia / RCR — sole registry authority.

Patricia is the ONLY authority allowed to add, update, freeze, deregister,
or otherwise mutate roadmaps in mem20's roadmap registry (``roadmaps/``).
Every mutation goes through :class:`Registry`, requires a Judy attestation
bound to the exact candidate bytes, requires Gate A to pass, and is written
to the audit log. The attestation that authorized a mutation is consumed:
it can never authorize a second one.

Direct writes are refused by detection, not by hope: ``verify_integrity``
compares every file in ``roadmaps/`` against the manifest Patricia keeps.
A file that appeared or changed without a Patricia audit entry is reported
as unregistered or drifted — never silently accepted.

Certification records carry both the Judy attestation ID and the Patricia
certification ID, plus the gate results, checksums, and deployment info.
For deployed work, ``revalidate_deployed`` re-attests with Judy and
revalidates with Patricia against the exact deployed checksum; if either
fails, the stage reopens instead of staying falsely complete.
"""

from __future__ import annotations

import json
import shutil
import uuid
from datetime import datetime, timezone
from pathlib import Path

from mem20judyz import attest as judy
from mem20judyz.model import load_candidate, sha256_file

from .gates import gate_a, gate_b

GOVERNANCE_DIRNAME = ".governance"
OPERATOR_ROADMAP = "RCR-1.0"


class RegistryError(ValueError):
    """A registry mutation was refused (missing attestation, failed gate, ...)."""


def _now() -> str:
    return datetime.now(timezone.utc).isoformat()


class Registry:
    """The Patricia registry authority for one estate root."""

    def __init__(self, root: str | Path):
        self.root = Path(root)
        self.roadmaps_dir = self.root / "roadmaps"
        self.gov_dir = self.root / GOVERNANCE_DIRNAME / "patricia"
        self.manifest_path = self.gov_dir / "registry-manifest.json"
        self.audit_path = self.gov_dir / "registry-audit.jsonl"
        self.certs_dir = self.gov_dir / "certifications"
        self.deregistered_dir = self.gov_dir / "deregistered"
        self.gov_dir.mkdir(parents=True, exist_ok=True)
        self.certs_dir.mkdir(parents=True, exist_ok=True)
        self.deregistered_dir.mkdir(parents=True, exist_ok=True)

    # ------------------------------------------------------------ manifest
    def _load_manifest(self) -> dict:
        if not self.manifest_path.is_file():
            return {"roadmaps": {}, "consumed_attestations": []}
        try:
            data = json.loads(self.manifest_path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return {"roadmaps": {}, "consumed_attestations": []}
        data.setdefault("roadmaps", {})
        data.setdefault("consumed_attestations", [])
        return data

    def _save_manifest(self, manifest: dict) -> None:
        self.manifest_path.write_text(json.dumps(manifest, indent=2),
                                      encoding="utf-8")

    def _audit(self, action: str, roadmap: str, ok: bool, detail: str) -> None:
        entry = {"ts": _now(), "action": action, "roadmap": roadmap,
                 "actor": "patricia/rcr", "ok": ok, "detail": detail}
        with open(self.audit_path, "a", encoding="utf-8") as handle:
            handle.write(json.dumps(entry) + "\n")

    def _audit_entries(self) -> list[dict]:
        if not self.audit_path.is_file():
            return []
        entries = []
        for line in self.audit_path.read_text(encoding="utf-8").splitlines():
            try:
                entries.append(json.loads(line))
            except ValueError:
                continue
        return entries

    # ------------------------------------------------------------ checks
    def _require_attestation(self, manifest: dict, attestation_id: str,
                             candidate_path: Path) -> None:
        if attestation_id in manifest["consumed_attestations"]:
            raise RegistryError(
                f"attestation {attestation_id} was already consumed by an "
                f"earlier registry mutation and cannot authorize another")
        store = judy.attestation_store_dir(self.root)
        verdict = judy.verify_attestation(store, attestation_id, candidate_path)
        if not verdict.ok:
            raise RegistryError(f"Judy attestation rejected: {verdict.reason}")

    def _require_gate_a(self, candidate_path: Path) -> dict:
        result = gate_a(candidate_path, self.root)
        if not result.passed:
            failed = [c.name for c in result.checks if not c.passed]
            raise RegistryError(
                f"Gate A failed (coverage {result.coverage:.0%}): "
                + ", ".join(failed))
        return result.as_dict()

    def _sync_index_row(self, name: str) -> bool:
        """Add a row for ``name`` to the roadmaps README index if absent.

        Returns True when a row was added. Existing rows are never rewritten.
        """
        readme = self.roadmaps_dir / "README.md"
        if not readme.is_file():
            return False
        text = readme.read_text(encoding="utf-8")
        if f"| **{name}** |" in text:
            return False
        lines = text.splitlines()
        index_at = next((i for i, line in enumerate(lines)
                         if line.startswith("## Roadmap Index")), None)
        if index_at is None:
            return False
        sep_at = next((i for i in range(index_at, len(lines))
                       if lines[i].startswith("|---") or lines[i].startswith("| ---")), None)
        if sep_at is None:
            return False
        row = (f"| **{name}** | `{name}.json` | Patricia-governed | — | "
               f"Registered by Patricia/RCR |")
        lines.insert(sep_at + 1, row)
        readme.write_text("\n".join(lines) + "\n", encoding="utf-8")
        return True

    # ------------------------------------------------------------ mutations
    def register(self, candidate_path: str | Path, attestation_id: str,
                 builder: str = "unknown") -> dict:
        """Register a candidate into roadmaps/. Only Patricia writes here."""
        candidate = Path(candidate_path)
        data = load_candidate(candidate)
        name = data.get("name")
        if not isinstance(name, str) or not name.strip():
            raise RegistryError("candidate has no usable roadmap name")
        manifest = self._load_manifest()
        if name in manifest["roadmaps"] and \
                manifest["roadmaps"][name].get("status") != "deregistered":
            raise RegistryError(
                f"roadmap {name!r} is already registered; use update instead")
        self._require_attestation(manifest, attestation_id, candidate)
        gate_a_result = self._require_gate_a(candidate)
        target = self.roadmaps_dir / f"{name}.json"
        self.roadmaps_dir.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(candidate, target)
        digest = sha256_file(target)
        manifest["roadmaps"][name] = {
            "sha256": digest, "attestation_id": attestation_id,
            "status": "registered", "registered_at": _now(),
            "updated_at": _now(), "gate_a": gate_a_result,
            "builder": builder}
        manifest["consumed_attestations"].append(attestation_id)
        self._save_manifest(manifest)
        self._audit("register", name, True,
                    f"registered via attestation {attestation_id}; "
                    f"sha256 {digest[:12]}; Gate A 100%")
        self._sync_index_row(name)
        return {"ok": True, "roadmap": name, "sha256": digest,
                "attestation_id": attestation_id}

    def update(self, name: str, candidate_path: str | Path,
               attestation_id: str) -> dict:
        """Update a registered roadmap. Frozen roadmaps refuse updates."""
        candidate = Path(candidate_path)
        manifest = self._load_manifest()
        entry = manifest["roadmaps"].get(name)
        if entry is None or entry.get("status") == "deregistered":
            raise RegistryError(f"roadmap {name!r} is not registered; "
                                f"use register instead")
        if entry.get("status") == "frozen":
            raise RegistryError(f"roadmap {name!r} is frozen; unfreeze it first")
        data = load_candidate(candidate)
        if data.get("name") != name:
            raise RegistryError(
                f"candidate name {data.get('name')!r} does not match "
                f"registered roadmap {name!r}")
        self._require_attestation(manifest, attestation_id, candidate)
        gate_a_result = self._require_gate_a(candidate)
        target = self.roadmaps_dir / f"{name}.json"
        shutil.copyfile(candidate, target)
        digest = sha256_file(target)
        entry.update({"sha256": digest, "attestation_id": attestation_id,
                      "status": "registered", "updated_at": _now(),
                      "gate_a": gate_a_result})
        manifest["consumed_attestations"].append(attestation_id)
        self._save_manifest(manifest)
        self._audit("update", name, True,
                    f"updated via attestation {attestation_id}; "
                    f"sha256 {digest[:12]}; Gate A 100%")
        return {"ok": True, "roadmap": name, "sha256": digest,
                "attestation_id": attestation_id}

    def freeze(self, name: str) -> dict:
        """Freeze a registered roadmap: no updates until unfrozen."""
        manifest = self._load_manifest()
        entry = manifest["roadmaps"].get(name)
        if entry is None or entry.get("status") == "deregistered":
            raise RegistryError(f"roadmap {name!r} is not registered")
        if entry.get("status") == "frozen":
            return {"ok": True, "roadmap": name, "status": "frozen",
                    "note": "already frozen"}
        entry["status"] = "frozen"
        entry["updated_at"] = _now()
        self._save_manifest(manifest)
        self._audit("freeze", name, True, "roadmap frozen by Patricia/RCR")
        return {"ok": True, "roadmap": name, "status": "frozen"}

    def unfreeze(self, name: str) -> dict:
        """Unfreeze a frozen roadmap."""
        manifest = self._load_manifest()
        entry = manifest["roadmaps"].get(name)
        if entry is None or entry.get("status") == "deregistered":
            raise RegistryError(f"roadmap {name!r} is not registered")
        if entry.get("status") != "frozen":
            return {"ok": True, "roadmap": name, "status": entry.get("status"),
                    "note": "not frozen"}
        entry["status"] = "registered"
        entry["updated_at"] = _now()
        self._save_manifest(manifest)
        self._audit("unfreeze", name, True, "roadmap unfrozen by Patricia/RCR")
        return {"ok": True, "roadmap": name, "status": "registered"}

    def deregister(self, name: str, reason: str = "") -> dict:
        """Deregister a roadmap: archive the file, mark the manifest entry."""
        manifest = self._load_manifest()
        entry = manifest["roadmaps"].get(name)
        if entry is None or entry.get("status") == "deregistered":
            raise RegistryError(f"roadmap {name!r} is not registered")
        if entry.get("status") == "frozen":
            raise RegistryError(f"roadmap {name!r} is frozen; unfreeze it first")
        target = self.roadmaps_dir / f"{name}.json"
        stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%S")
        archived = self.deregistered_dir / f"{name}-{stamp}.json"
        if target.is_file():
            shutil.move(str(target), archived)
        entry["status"] = "deregistered"
        entry["updated_at"] = _now()
        entry["deregister_reason"] = reason
        self._save_manifest(manifest)
        self._audit("deregister", name, True,
                    f"deregistered by Patricia/RCR; archived to {archived.name}"
                    + (f"; reason: {reason}" if reason else ""))
        return {"ok": True, "roadmap": name, "status": "deregistered",
                "archived": str(archived)}

    # ------------------------------------------------------------ verify
    def verify_integrity(self) -> dict:
        """Compare roadmaps/ against the manifest Patricia keeps.

        Files that appeared or changed without a Patricia audit entry are
        reported as unregistered or drifted. Pre-Patricia roadmaps are
        reported as unregistered-legacy: real, but not Patricia-governed.
        """
        manifest = self._load_manifest()
        entries = manifest["roadmaps"]
        ok: list[str] = []
        unregistered: list[str] = []
        drifted: list[dict] = []
        missing: list[str] = []
        if self.roadmaps_dir.is_dir():
            for path in sorted(self.roadmaps_dir.glob("*.json")):
                name = path.stem
                entry = entries.get(name)
                if entry is None or entry.get("status") == "deregistered":
                    unregistered.append(name)
                    continue
                digest = sha256_file(path)
                if digest != entry.get("sha256"):
                    drifted.append({"roadmap": name,
                                    "registered_sha256": entry.get("sha256"),
                                    "current_sha256": digest})
                else:
                    ok.append(name)
        for name, entry in entries.items():
            if entry.get("status") in ("registered", "frozen", "reopened"):
                if not (self.roadmaps_dir / f"{name}.json").is_file():
                    missing.append(name)
        result = {"ok": not unregistered and not drifted and not missing,
                  "governed_ok": ok, "unregistered_legacy": unregistered,
                  "drifted": drifted, "missing": missing}
        return result

    # ------------------------------------------------------------ certify
    def certify(self, name: str, attestation_id: str,
                deployed_path: str | Path | None = None,
                deployed_sha256: str | None = None) -> dict:
        """Certify a registered roadmap: Gate A + Gate B + Judy attestation.

        Re-runs both gates itself against the registered file; caller-supplied
        gate results are never trusted. The certification record carries the
        Judy attestation ID and the Patricia certification ID.
        """
        manifest = self._load_manifest()
        entry = manifest["roadmaps"].get(name)
        if entry is None or entry.get("status") == "deregistered":
            raise RegistryError(f"roadmap {name!r} is not registered")
        target = self.roadmaps_dir / f"{name}.json"
        if not target.is_file():
            raise RegistryError(f"registered file for {name!r} is missing")
        if attestation_id in manifest["consumed_attestations"]:
            raise RegistryError(
                f"attestation {attestation_id} was already consumed and "
                f"cannot authorize a certification")
        store = judy.attestation_store_dir(self.root)
        verdict = judy.verify_attestation(store, attestation_id, target)
        if not verdict.ok:
            raise RegistryError(f"Judy attestation rejected: {verdict.reason}")
        gate_a_result = gate_a(target, self.root)
        if not gate_a_result.passed:
            raise RegistryError(
                f"Gate A failed for {name!r} (coverage "
                f"{gate_a_result.coverage:.0%}); cannot certify")
        gate_b_result = gate_b(target, self.root, deployed_path=deployed_path,
                               deployed_sha256=deployed_sha256)
        if not gate_b_result.passed:
            failed = [c.name for c in gate_b_result.checks if not c.passed]
            raise RegistryError(
                f"Gate B failed for {name!r} (coverage "
                f"{gate_b_result.coverage:.0%}): " + ", ".join(failed))
        cert_id = "PAT-" + uuid.uuid4().hex[:12].upper()
        record = {"id": cert_id, "roadmap": name,
                  "judy_attestation_id": attestation_id,
                  "sha256": sha256_file(target),
                  "gate_a": gate_a_result.as_dict(),
                  "gate_b": gate_b_result.as_dict(),
                  "deployed_path": str(deployed_path) if deployed_path else None,
                  "deployed_sha256": deployed_sha256,
                  "certified_at": _now(), "certifier": "patricia/rcr"}
        (self.certs_dir / f"{cert_id}.json").write_text(
            json.dumps(record, indent=2), encoding="utf-8")
        manifest["consumed_attestations"].append(attestation_id)
        entry["certification_id"] = cert_id
        entry["updated_at"] = _now()
        self._save_manifest(manifest)
        self._audit("certify", name, True,
                    f"certified {cert_id} via attestation {attestation_id}; "
                    f"Gate A 100%, Gate B 100%")
        return {"ok": True, "certification_id": cert_id, "record": record}

    def reopen(self, name: str, reason: str) -> dict:
        """Reopen a registered roadmap: demote completed phases to in_progress.

        The demoted file is itself Judy-attested and written through the
        registry update path, so the reopening carries a fresh attestation
        like any other mutation.
        """
        manifest = self._load_manifest()
        entry = manifest["roadmaps"].get(name)
        if entry is None or entry.get("status") == "deregistered":
            raise RegistryError(f"roadmap {name!r} is not registered")
        target = self.roadmaps_dir / f"{name}.json"
        data = load_candidate(target)
        demoted = 0
        for phase in data.get("phases") or []:
            hit = False
            if phase.get("status") == "completed":
                phase["status"] = "in_progress"
                hit = True
            # Legacy nested shape (a2a_setup.json): status lives inside the
            # name dict as well as at the top level.
            raw_name = phase.get("name")
            if isinstance(raw_name, dict) and raw_name.get("status") == "completed":
                raw_name["status"] = "in_progress"
                hit = True
            if hit:
                demoted += 1
        tmp = self.gov_dir / f".reopen-{name}.json"
        tmp.write_text(json.dumps(data, indent=2), encoding="utf-8")
        try:
            record = judy.attest_candidate(tmp, self.root)
            if record.verdict != "pass":
                raise RegistryError(
                    "reopened candidate failed Judy attestation: " +
                    "; ".join(c.detail for c in record.checks if not c.passed))
            self._require_attestation(manifest, record.id, tmp)
            gate_a_result = self._require_gate_a(tmp)
            shutil.copyfile(tmp, target)
            digest = sha256_file(target)
            entry.update({"sha256": digest, "attestation_id": record.id,
                          "status": "reopened", "updated_at": _now(),
                          "gate_a": gate_a_result})
            manifest["consumed_attestations"].append(record.id)
            self._save_manifest(manifest)
            self._audit("reopen", name, False,
                        f"reopened: {reason}; {demoted} phase(s) demoted to "
                        f"in_progress; fresh attestation {record.id}")
        finally:
            tmp.unlink(missing_ok=True)
        return {"ok": True, "roadmap": name, "status": "reopened",
                "demoted_phases": demoted, "reason": reason}

    def revalidate_deployed(self, name: str, deployed_path: str | Path,
                            deployed_sha256: str) -> dict:
        """Re-attest with Judy + revalidate with Patricia vs deployed checksum.

        On failure the stage reopens instead of staying falsely complete.
        """
        manifest = self._load_manifest()
        entry = manifest["roadmaps"].get(name)
        if entry is None or entry.get("status") == "deregistered":
            raise RegistryError(f"roadmap {name!r} is not registered")
        target = self.roadmaps_dir / f"{name}.json"
        record = judy.attest_candidate(target, self.root)
        judy_ok = record.verdict == "pass"
        gate_b_result = gate_b(target, self.root,
                               deployed_path=deployed_path,
                               deployed_sha256=deployed_sha256)
        if judy_ok and gate_b_result.passed:
            self._audit("revalidate-deployed", name, True,
                        f"deployed checksum matches {deployed_sha256[:12]}; "
                        f"fresh Judy attestation {record.id}")
            return {"ok": True, "roadmap": name, "reopened": False,
                    "judy_attestation_id": record.id,
                    "gate_b": gate_b_result.as_dict()}
        reason = (
            ("Judy re-attestation failed: " +
             "; ".join(c.detail for c in record.checks if not c.passed))
            if not judy_ok else "") + (
            ("Gate B revalidation failed (coverage "
             f"{gate_b_result.coverage:.0%}): " +
             ", ".join(c.name for c in gate_b_result.checks if not c.passed))
            if not gate_b_result.passed else "")
        try:
            reopened = self.reopen(name, reason.strip())
        except RegistryError as exc:
            self._audit("reopen", name, False,
                        f"reopen attempted but refused: {exc}")
            return {"ok": False, "roadmap": name, "reopened": False,
                    "reason": reason.strip(),
                    "reopen_error": str(exc),
                    "judy_attestation_id": record.id,
                    "gate_b": gate_b_result.as_dict()}
        return {"ok": False, "roadmap": name, "reopened": True,
                "reason": reason.strip(), "reopen": reopened,
                "judy_attestation_id": record.id,
                "gate_b": gate_b_result.as_dict()}

    # ------------------------------------------------------------ status
    def status(self) -> dict:
        """The live Patricia status: identity, roadmap, state, failures."""
        manifest = self._load_manifest()
        entries = self._audit_entries()
        failures = sum(1 for e in entries if not e.get("ok", True))
        reopened = sum(1 for n, e in manifest["roadmaps"].items()
                       if e.get("status") == "reopened")
        failures += reopened
        certs = list(self.certs_dir.glob("PAT-*.json")) \
            if self.certs_dir.is_dir() else []
        governed = [n for n, e in manifest["roadmaps"].items()
                    if e.get("status") in ("registered", "frozen", "reopened")]
        state = ("complete-governed-roadmap-operator" if failures == 0
                 else "governance-attention-needed")
        return {"ok": failures == 0,
                "identity": "Patricia",
                "roadmap": OPERATOR_ROADMAP,
                "state": state,
                "failures": failures,
                "governed_roadmaps": len(governed),
                "certifications": len(certs),
                "consumed_attestations": len(manifest["consumed_attestations"]),
                "roadmaps": governed}
