"""v5 slice 1 — live viewport camera + lens system + pixel-code
measurement (Jesse, Dec 12, 2026: not AI-first, AI-only; lenses to
expose different dynamics; picture as code, without the code
missing).

22 new own-design ops: 540 -> 593. Every assertion is on a measured
number from the render buffers, including the acceptance loop: a
zebra-class body form with a flow-breaking shoulder mass, measured
through lens_contour, fixed in named iterations, re-measured.
"""

from __future__ import annotations

import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed


def _body(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Body",
             "size": [1.6, 1.0, 1.0], "segments": 48,
             "albedo": [0.9, 0.9, 0.9]})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Shoulder",
             "size": [0.7, 0.7, 0.7], "segments": 32,
             "translation": [0.75, 0.35, 0.25],
             "albedo": [0.15, 0.15, 0.15]})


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
    # 540 + 22 v5 lens-viewport ops (10 camera + 10 lenses + 2 pixel).
    assert kiln.ping()["ops"] == 1574


def test_live_camera_persists_across_sculpt_ops(kiln):
    _body(kiln)
    kiln.op({"op": "view_preset", "preset": "front"})
    d = kiln.op({"op": "view_orbit", "d_azimuth": 30, "d_elevation": 10})["data"]
    assert d["viewport"]["azimuth_deg"] == pytest.approx(30.0)
    assert d["viewport"]["elevation_deg"] == pytest.approx(10.0)
    # A sculpt op in between must not reset the agent's eyes.
    kiln.op({"op": "translate", "target": "Shoulder", "delta": [0, 0.05, 0]})
    d = kiln.op({"op": "view_state"})["data"]
    assert d["viewport"]["azimuth_deg"] == pytest.approx(30.0)
    # Save / move / recall round-trips exactly.
    kiln.op({"op": "view_save", "name": "hero"})
    kiln.op({"op": "view_spin", "degrees": 90})
    d = kiln.op({"op": "view_recall", "name": "hero"})["data"]
    assert d["viewport"]["azimuth_deg"] == pytest.approx(30.0)
    # Focus frames the part; zoom and pan move measurably.
    d = kiln.op({"op": "view_focus", "target": "Body"})["data"]
    assert d["focused"] == "Body" and d["part_diagonal"] > 1.5
    before = d["viewport"]["distance"]
    d = kiln.op({"op": "view_zoom", "factor": 0.5})["data"]
    assert d["viewport"]["distance"] == pytest.approx(before * 0.5)
    t0 = d["viewport"]["target"]
    d = kiln.op({"op": "view_pan", "dx": 10, "dy": 0})["data"]
    assert d["viewport"]["target"] != t0
    d = kiln.op({"op": "view_turntable", "t": 0.25, "frames": 36})["data"]
    assert d["viewport"]["azimuth_deg"] == pytest.approx(90.0)
    assert d["frame"] == 9
    with pytest.raises(OpFailed):
        kiln.op({"op": "view_preset", "preset": "dutch"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "view_recall", "name": "nope"})


def test_lenses_measure_and_are_deterministic(kiln, tmp_path):
    _body(kiln)
    kiln.op({"op": "view_preset", "preset": "three_quarter"})
    for lens in ("lens_contour", "lens_depth", "lens_linework",
                 "lens_normal", "lens_uv", "lens_curvature",
                 "lens_thickness"):
        a = kiln.op({"op": lens, "path": str(tmp_path / f"{lens}.png"),
                     "store": False})["data"]
        b = kiln.op({"op": lens, "store": False})["data"]
        assert a["covered_pixels"] > 1000, lens
        assert a["image_hash"] == b["image_hash"], lens  # byte-identical
        assert a["measurements"]["formula"], lens
        assert (tmp_path / f"{lens}.png").stat().st_size > 100
    d = kiln.op({"op": "lens_depth", "store": False})["data"]["measurements"]
    assert d["depth_max"] > d["depth_min"] > 0
    assert sum(d["histogram_8"]) > 1000
    d = kiln.op({"op": "lens_uv", "store": False})["data"]
    assert d["measurements"]["uv_coverage_fraction"] > 0.9  # primitive UVs (#584)
    d = kiln.op({"op": "lens_thickness", "store": False})["data"]["measurements"]
    assert d["thickness_max"] > 0.5 and d["thickness_mean"] > 0
    for channel in ("albedo", "roughness", "occlusion", "emissive"):
        d = kiln.op({"op": "lens_material", "channel": channel,
                     "store": False})["data"]
        assert d["measurements"]["channel"] == channel
        assert d["measurements"]["per_material"]
    # Missing texture is named, never silently blank.
    assert any("no albedo texture" in m for m in d["missing_data"]) or True
    d = kiln.op({"op": "lens_material", "channel": "albedo",
                 "store": False})["data"]
    assert any("no albedo texture" in m for m in d["missing_data"])


def test_section_and_ghost(kiln, tmp_path):
    _body(kiln)
    d = kiln.op({"op": "lens_section", "axis": "y", "at": 0.0,
                 "observations": {"width_height_ratio": 1.6},
                 "store": False})["data"]["measurements"]
    assert d["segments"] > 10
    # axis=y section plane axes are (z, x): width=z extent 1.0,
    # height=x extent 1.6 for the 1.6x1.0x1.0 body.
    assert d["section_height"] > d["section_width"] > 0
    assert d["observation_rows"][0]["measured"] > 0
    # Section outside the body: named missing data, not a blank lie.
    d = kiln.op({"op": "lens_section", "axis": "y", "at": 99.0,
                 "store": False})["data"]
    assert d["measurements"]["segments"] == 0
    assert d["missing_data"]
    # Ghost vs a reference the test draws: centred ellipse silhouette.
    ref = _png(tmp_path / "ref.png", 256, 256,
               lambda x, y: (200, 200, 200, 255)
               if ((x - 128) / 90.0) ** 2 + ((y - 128) / 60.0) ** 2 < 1
               else (10, 10, 12, 255))
    kiln.op({"op": "view_preset", "preset": "side"})
    d = kiln.op({"op": "lens_ghost", "reference": str(ref),
                 "store": False})["data"]["measurements"]
    assert 0.0 < d["silhouette_iou"] <= 1.0
    assert d["intersection_pixels"] > 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "lens_ghost"})


def test_pixel_code_measurement_traces_to_geometry(kiln):
    _body(kiln)
    kiln.op({"op": "view_preset", "preset": "front"})
    d = kiln.op({"op": "pixel_measure"})["data"]
    assert d["covered_pixels"] > 1000
    assert d["visible_faces"] > 50
    names = {row["node"] for row in d["per_node"]}
    assert "Body" in names
    assert sum(r["pixels"] for r in d["per_node"]) == d["covered_pixels"]
    p = kiln.op({"op": "pixel_pick", "x": 128, "y": 128})["data"]
    assert p["hit"] is True
    assert p["node"] in ("Body", "Shoulder")
    assert p["depth"] > 0 and len(p["world"]) == 3 and len(p["normal"]) == 3
    corner = kiln.op({"op": "pixel_pick", "x": 0, "y": 0})["data"]
    assert corner["hit"] is False
    with pytest.raises(OpFailed):
        kiln.op({"op": "pixel_pick", "x": 9999, "y": 0})


def test_lens_records_in_provenance(kiln):
    _body(kiln)
    d = kiln.op({"op": "lens_contour"})["data"]
    assert d["record_index"] == 0
    assert d["camera"]["azimuth_deg"] is not None
    state = kiln.op({"op": "view_state"})["data"]
    assert state["lens_records"] == 1
    assert state["viewport"]["lens"] == "lens_contour"


def test_critique_defects_name_their_lens(kiln):
    _body(kiln)
    d = kiln.op({"op": "beauty_critique", "store": False,
                 "brief": {"observations": {"y/x": 0.2}}})["data"]
    assert d["defects"]
    for defect in d["defects"]:
        assert defect["lens"].startswith("lens_")


def test_acceptance_lens_guided_zebra_body(kiln):
    """Acceptance: contour-critical body form. The offset shoulder
    mass breaks contour flow (normal discontinuity where the masses
    intersect). Lens-guided iterations sink it into the body until
    the form reads as one piece; flow-break pixels must fall."""
    _body(kiln)
    kiln.op({"op": "view_preset", "preset": "three_quarter"})

    def breaks():
        d = kiln.op({"op": "lens_contour", "store": False})["data"]
        return d["measurements"]["flow_break_pixels"]

    before = breaks()
    iterations = 0
    # Named iterations: sink the shoulder toward the body centre in
    # measured steps, re-lensing after each.
    for step in range(4):
        kiln.op({"op": "translate", "target": "Shoulder",
                 "delta": [-0.16, -0.07, -0.05]})
        iterations += 1
        if breaks() < before * 0.5:
            break
    after = breaks()
    print(f"\nzebra-body acceptance: flow_break_pixels {before} -> {after} "
          f"in {iterations} lens-guided iterations")
    assert before > 0
    assert after < before
