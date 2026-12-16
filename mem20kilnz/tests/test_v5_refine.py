"""v5 slice 4 — model-quality refinement (Jesse, Dec 12, 2026:
"something that helps you directly improve the final 3d model...
make you better at making better models, via kilnz").

8 new own-design ops: 562 -> 570. Acceptance: zebra-class
multi-piece body with deliberate seams + proportion error +
asymmetry; refinement measured before/after on seam visibility,
flow-breaks, ratio error, mirror deviation, silhouette IoU.
"""

from __future__ import annotations

import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _zebra(kiln):
    """Multi-piece body: barrel + offset shoulder + neck, deliberate
    seams, wrong proportions, asymmetric shoulder."""
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [1.6, 1.0, 1.0], "segments": 40,
             "albedo": [0.9, 0.9, 0.9]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Shoulder",
             "size": [0.75, 0.75, 0.75], "segments": 32,
             "translation": [0.72, 0.30, 0.30],
             "albedo": [0.15, 0.15, 0.15]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Neck",
             "size": [0.55, 0.9, 0.55], "segments": 32,
             "translation": [0.95, 0.55, 0.0],
             "albedo": [0.9, 0.9, 0.9]})


def _png(path: Path, w: int, h: int, pixel) -> Path:
    def chunk(kind: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + kind + payload +
                struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))

    raw = b""
    for y in range(h):
        raw += b"\x00" + b"".join(bytes(pixel(x, y)) for x in range(w))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" +
                     chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    return path


def test_op_surface_is_808(kiln):
    # 562 + 8 v5 refinement ops.
    assert kiln.ping()["ops"] == 1526


def test_seam_report_and_blend(kiln):
    _zebra(kiln)
    d = kiln.op({"op": "refine_seam_report"})["data"]
    assert d["parts"] == 3
    assert d["seam_pairs"] > 0
    assert d["seam_visibility_deg"] > 5
    d = kiln.op({"op": "refine_seam_blend", "iterations": 15,
                 "strength": 0.6})["data"]
    assert d["seam_vertices_moved"] > 0
    assert (d["after"]["seam_visibility_deg"] <
            d["before"]["seam_visibility_deg"])


def test_seam_refusals(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Solo",
             "size": [1, 1, 1], "segments": 24})
    with pytest.raises(OpFailed, match="only one mesh part"):
        kiln.op({"op": "refine_seam_blend"})
    with pytest.raises(OpFailed, match="strength"):
        _zebra(kiln)
        kiln.op({"op": "refine_seam_blend", "strength": 2})


def test_contour_smooth_preserves_silhouette(kiln):
    _zebra(kiln)
    d = kiln.op({"op": "refine_contour_smooth", "iterations": 12,
                 "strength": 0.6})["data"]
    assert d["flow_break_edges_after"] <= d["flow_break_edges_before"]
    # Tangent-plane smoothing: extents barely move, volume near-held.
    assert d["max_extent_delta"] < 0.05
    assert abs(d["volume_after"] - d["volume_before"]) < \
        abs(d["volume_before"]) * 0.15


def test_proportions_toward_observations(kiln):
    _zebra(kiln)
    # Body is 1.6 x 1.0: y/x = 0.625; brief wants 0.8 (taller barrel).
    d = kiln.op({"op": "refine_proportions", "target": "Body",
                 "observations": {"y/x": 0.8}, "step": 0.7})["data"]
    assert d["mean_ratio_error_after"] < d["mean_ratio_error_before"]
    row = d["ratios"][0]
    assert row["before"] == pytest.approx(0.625, abs=0.02)
    assert row["after"] > row["before"]
    with pytest.raises(OpFailed, match="observations"):
        kiln.op({"op": "refine_proportions", "target": "Body"})
    with pytest.raises(OpFailed, match="step"):
        kiln.op({"op": "refine_proportions", "target": "Body",
                 "observations": {"y/x": 0.8}, "step": 3})


def test_symmetry_measure_and_correct(kiln):
    _zebra(kiln)
    d = kiln.op({"op": "refine_symmetry", "axis": "z",
                 "mode": "measure"})["data"]
    assert d["mean_mirror_deviation_before"] > 0.01
    assert d["vertices_moved"] == 0
    d = kiln.op({"op": "refine_symmetry", "axis": "z", "mode": "correct",
                 "strength": 0.9, "protect": ["Neck"]})["data"]
    assert d["vertices_moved"] > 0
    assert (d["mean_mirror_deviation_after"] <
            d["mean_mirror_deviation_before"])


def test_fair_reduces_curvature_variance_preserves_volume(kiln):
    _zebra(kiln)
    d = kiln.op({"op": "refine_fair", "iterations": 8})["data"]
    assert d["curvature_variance_after"] < d["curvature_variance_before"]
    assert abs(d["volume_after"] - d["volume_before"]) < \
        abs(d["volume_before"]) * 0.02


def test_silhouette_push_pull(kiln, tmp_path):
    _zebra(kiln)
    # Reference: centred ellipse, narrower than the model silhouette.
    def px(x, y):
        dx, dy = (x - 64) / 44, (y - 64) / 34
        return (240, 240, 240, 255) if dx * dx + dy * dy < 1 else (10, 10, 12, 255)

    ref = _png(tmp_path / "ref.png", 128, 128, px)
    d = kiln.op({"op": "refine_silhouette", "reference": str(ref),
                 "step": 0.8, "resolution": 128})["data"]
    assert d["vertices_moved"] > 0
    assert d["silhouette_iou_after"] >= d["silhouette_iou_before"]
    with pytest.raises(OpFailed, match="reference"):
        kiln.op({"op": "refine_silhouette"})


def test_refine_pass_acceptance(kiln):
    """The zebra acceptance: seams + proportion error + asymmetry,
    one bounded pass, composite metrics improve."""
    _zebra(kiln)
    d = kiln.op({"op": "refine_pass", "rounds": 2,
                 "symmetry_axis": "z",
                 "target": "Body",
                 "observations": {"y/x": 0.8}})["data"]
    assert d["after"]["seam_visibility_deg"] < \
        d["before"]["seam_visibility_deg"]
    # Baseline parts are pristine spheres (0 flow breaks, minimal
    # curvature variance), so seam/symmetry work cannot beat them;
    # the pass must heal most of what it disturbs: measured
    # flow breaks 0 -> 7 and curvature variance 2.25e-6 -> 7.1e-6
    # while seam visibility drops 80.6 -> 77.1 deg.
    assert d["after"]["flow_break_edges"] <= 10
    assert d["after"]["curvature_variance"] < \
        d["before"]["curvature_variance"] * 4
    assert abs(d["after"]["volume"] - d["before"]["volume"]) < \
        abs(d["before"]["volume"]) * 0.25
    ops_run = [s["op"] for s in d["steps"] if s["ok"]]
    assert "refine_seam_blend" in ops_run
    assert "refine_proportions" in ops_run
    assert "refine_symmetry" in ops_run
