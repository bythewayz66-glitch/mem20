"""Shared roadmap model for the Judy + Patricia governance chain.

A roadmap candidate is a JSON document with ``name``, ``description``,
``created`` and a ``phases`` list. Each phase carries ``name``, ``status``
(``planned`` / ``in_progress`` / ``completed`` / ``blocked``), ``provenance``
(``ai`` / ``human``), ``human_gate`` (bool), ``dependencies`` (phase names or
repo-relative file paths), ``evidence`` (``{"files": [...]}``) and, for
completed phases, ``implemented_files`` and ``tests``.

Existing mem20 roadmaps also use a legacy nested shape (``a2a_setup.json``):
a phase whose ``name`` is itself ``{"name": ..., "status": ...}``. The
normalizer flattens that shape and reports what it changed; it never invents
semantic content (a missing status becomes ``None`` here and is a finding,
not a silent default).
"""

from __future__ import annotations

import hashlib
import json
from pathlib import Path
from typing import Any

VALID_STATUSES = ("planned", "in_progress", "completed", "blocked")
VALID_PROVENANCE = ("ai", "human")


def sha256_bytes(data: bytes) -> str:
    """SHA-256 hex digest of bytes."""
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: str | Path) -> str:
    """SHA-256 hex digest of a file's bytes."""
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(65536), b""):
            digest.update(chunk)
    return digest.hexdigest()


def load_candidate(path: str | Path) -> dict:
    """Load a roadmap candidate JSON file. Raises ValueError on bad input."""
    path = Path(path)
    try:
        raw = path.read_bytes()
    except OSError as exc:
        raise ValueError(f"cannot read candidate {path}: {exc}") from exc
    try:
        data = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        raise ValueError(f"candidate {path} is not valid JSON: {exc}") from exc
    if not isinstance(data, dict):
        raise ValueError(f"candidate {path} must be a JSON object, got "
                         f"{type(data).__name__}")
    return data


def normalize_phase(raw: Any, index: int) -> tuple[dict, list[str]]:
    """Normalize one raw phase entry. Returns (phase, notes).

    Notes describe structural transforms applied (e.g. flattening the legacy
    nested ``name`` shape). A note means the raw form was not canonical.
    """
    notes: list[str] = []
    if isinstance(raw, str):
        return {"name": raw, "status": "planned", "provenance": None,
                "human_gate": False, "dependencies": [], "evidence": None,
                "implemented_files": [], "tests": [],
                "human_approval": None}, [f"phase {index}: string phase "
                                          f"expanded to object"]
    if not isinstance(raw, dict):
        raise ValueError(f"phase {index} must be an object or string, got "
                         f"{type(raw).__name__}")
    phase: dict = {"name": None, "status": None, "provenance": None,
                   "human_gate": False, "dependencies": [], "evidence": None,
                   "implemented_files": [], "tests": [],
                   "human_approval": None}
    name = raw.get("name")
    if isinstance(name, dict):
        notes.append(f"phase {index}: nested name object flattened")
        phase["name"] = name.get("name")
        if phase.get("status") is None and name.get("status") is not None:
            phase["status"] = name.get("status")
    else:
        phase["name"] = name
    for key in ("status", "provenance", "human_gate", "dependencies",
                "evidence", "implemented_files", "tests", "human_approval"):
        if raw.get(key) is not None:
            phase[key] = raw[key]
    if not isinstance(phase["dependencies"], list):
        phase["dependencies"] = [phase["dependencies"]]
    if not isinstance(phase["implemented_files"], list):
        phase["implemented_files"] = [phase["implemented_files"]]
    if not isinstance(phase["tests"], list):
        phase["tests"] = [phase["tests"]]
    phase["human_gate"] = bool(phase["human_gate"])
    return phase, notes


def normalize_candidate(data: dict) -> tuple[dict, list[str]]:
    """Normalize a candidate dict. Returns (normalized, notes)."""
    notes: list[str] = []
    out: dict = {"name": data.get("name"),
                 "description": data.get("description"),
                 "created": data.get("created"),
                 "phases": []}
    for key, value in data.items():
        if key not in out:
            out[key] = value
    phases = data.get("phases")
    if isinstance(phases, list):
        for index, raw in enumerate(phases):
            phase, phase_notes = normalize_phase(raw, index)
            out["phases"].append(phase)
            notes.extend(phase_notes)
    return out, notes


def phase_name(phase: dict) -> str | None:
    """The phase's name as a string, or None when it has none."""
    name = phase.get("name")
    return name if isinstance(name, str) and name else None


def find_estate_root(start: str | Path | None = None) -> Path:
    """Walk up from ``start`` (default cwd) to the estate root.

    The estate root is the directory containing ``roadmaps/``; without one,
    the start directory itself is the root.
    """
    current = Path(start or Path.cwd()).resolve()
    for candidate in (current, *current.parents):
        if (candidate / "roadmaps").is_dir():
            return candidate
    return current
