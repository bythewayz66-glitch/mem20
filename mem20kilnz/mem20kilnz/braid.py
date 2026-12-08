"""Submit Kilnz lineage commits to the mem20 braid (Family C, C17).

The engine's ``prov_braid_commit`` op builds the commit record — the
manifest plus its kiln-local FNV-1a hash, chained to the previous
commit — and keeps the chain in ``Scene::provenance``. This module is
the half the engine cannot do: the signed submission through
``braid_bridge.commit_fact("kilnz-lineage", ...)``, which mints the
real braid CID (BLAKE3 ``br`` + Ed25519) and returns it.

When the braid extension is not built (``braid_python`` is a Rust
source directory, not a compiled extension, in this checkout), this
module says so plainly and submits nothing — it never invents a CID.
"""
from __future__ import annotations

import json
import sys
from pathlib import Path
from typing import Any, Dict, Optional


def _repo_root() -> Path:
    # mem20kilnz/mem20kilnz/braid.py -> repo root is three levels up.
    return Path(__file__).resolve().parent.parent.parent


def _load_bridge():
    """Import the repo-root braid_bridge, or return None if it cannot load."""
    root = str(_repo_root())
    if root not in sys.path:
        sys.path.insert(0, root)
    try:
        import braid_bridge  # type: ignore

        return braid_bridge
    except ImportError:
        return None


def braid_available() -> bool:
    """True only when the braid extension is actually built and usable."""
    bridge = _load_bridge()
    if bridge is None:
        return False
    try:
        return bool(bridge.available())
    except Exception:
        return False


def submit_lineage_commit(payload: Dict[str, Any]) -> Dict[str, Any]:
    """Submit a ``prov_braid_commit`` payload to the braid.

    ``payload`` is the ``braid_payload`` from the op's result data:
    ``{"feature": "kilnz-lineage", "content": <manifest>,
    "content_hash": "fnv1a:...", "parent": "<hash>" | ""}``.

    Returns ``{"submitted": True, "cid": ..., "depth": ...}`` on success,
    or ``{"submitted": False, "reason": ...}`` when nothing was
    submitted — the braid extension not built, the bridge not
    importable, or the submission itself failing. No CID is ever
    fabricated: a False result carries no ``cid`` key at all.
    """
    if not isinstance(payload, dict) or payload.get("feature") != "kilnz-lineage":
        return {
            "submitted": False,
            "reason": "payload is not a kilnz-lineage commit (feature must be 'kilnz-lineage')",
        }
    content = payload.get("content")
    if not isinstance(content, dict):
        return {"submitted": False, "reason": "payload has no manifest content to submit"}
    bridge = _load_bridge()
    if bridge is None:
        return {
            "submitted": False,
            "reason": "braid_bridge is not importable from the repo root",
        }
    try:
        if not bridge.available():
            return {
                "submitted": False,
                "reason": "braid extension is not built (braid_python has no "
                "PyBraidEngine); the commit record stays in the scene's "
                "provenance chain, unsubmitted",
            }
    except Exception as exc:  # pragma: no cover - bridge misbehaving
        return {"submitted": False, "reason": "braid availability check failed: %s" % exc}
    metadata = {
        "content_hash": payload.get("content_hash"),
        "parent": payload.get("parent", ""),
    }
    try:
        node = bridge.commit_fact("kilnz-lineage", json.dumps(content, sort_keys=True),
                                  metadata=metadata)
    except Exception as exc:
        return {"submitted": False, "reason": "braid submission failed: %s" % exc}
    if not isinstance(node, dict) or "cid" not in node:
        return {"submitted": False, "reason": "braid returned no CID for the submission"}
    return {"submitted": True, "cid": node["cid"], "depth": node.get("depth")}


def lineage_commit_from_kiln(kiln, message: Optional[str] = None) -> Dict[str, Any]:
    """Run ``prov_braid_commit`` on a live Kiln client and submit the result.

    ``kiln`` is a ``mem20kilnz.rpc.Kiln``. The op's own result is
    returned under ``op``; the submission outcome under ``submit``.
    """
    params = {"op": "prov_braid_commit"}
    if message is not None:
        params["message"] = message
    result = kiln.op(params)
    data = result.get("data") or {}
    payload = data.get("braid_payload") or {}
    return {"op": result, "submit": submit_lineage_commit(payload)}
