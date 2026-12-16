"""v7 slice 15 — FINAL audit-domain slice.

The audit's remaining NEW domains: sculpting, texture & vertex
painting, text & scripting, extensions & add-ons, spreadsheet.
Native instruments, not Blender's tools: cavity masks from
measured signed mean curvature, mask extract/filter, masked mesh
filtering, pivot solving, BVH audit verified against brute
force, declared paint layer + stencil/stroke solving, DSL script
audit/normalize with idempotence proved, capability manifest
audit/repair against the live surface, attribute-table query.
Gesture/clipboard/storefront/editor CRUD struck (TODO.md).
16 new own-design ops: 1457 -> 1457, AI-only 1169 -> 1185.
Domain run slices 5-15 total: +177 of the honest ~188.

Acceptance: planted unknown verb, defective manifest, stale
layer and unreachable stencil/stroke are named; solves measure
before/after; refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "sculpt_accel_audit", "paint_coverage_report", "script_audit",
    "script_normalize_solve", "capability_manifest_audit",
    "capability_manifest_repair", "attribute_table_query",
    "final_domain_audit", "sculpt_mask_cavity_declare",
    "sculpt_mask_extract", "sculpt_mask_filter_solve",
    "sculpt_filter_solve", "sculpt_pivot_solve",
    "paint_layer_declare", "paint_stencil_solve",
    "paint_stroke_solve",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cube(kiln, name="Cube", size=2.0):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": name,
             "size": [size, size, size]})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1482
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_sculpt_mask_extract_filter_pivot(kiln):
    _cube(kiln)
    # Cube corners are convex: convex mask saturates, cavity ~0.
    convex = op(kiln, {"op": "sculpt_mask_cavity_declare", "target": "Cube",
                       "mode": "convex", "layer": "sculpt_mask"})
    assert convex["mask"]["max"] == pytest.approx(1.0)
    assert convex["coverage_over_half"] == 1.0
    assert convex["curvature_max_abs"] > 0
    cavity = op(kiln, {"op": "sculpt_mask_cavity_declare", "target": "Cube",
                       "mode": "cavity", "layer": "cavity_mask"})
    assert cavity["mask"]["max"] < 0.01

    extracted = op(kiln, {"op": "sculpt_mask_extract", "target": "Cube",
                          "threshold": 0.5, "new_name": "Extracted"})
    assert extracted["faces_kept"] == 6
    assert extracted["vertices_kept"] == 8
    assert abs(extracted["signed_volume"]) == pytest.approx(8.0)
    with pytest.raises(OpFailed):
        kiln.op({"op": "sculpt_mask_extract", "target": "Cube",
                 "layer": "cavity_mask", "threshold": 0.5,
                 "new_name": "Nothing"})

    filtered = op(kiln, {"op": "sculpt_mask_filter_solve", "target": "Cube",
                         "mode": "invert"})
    assert filtered["after"]["mean"] == pytest.approx(
        1.0 - filtered["before"]["mean"])
    back = op(kiln, {"op": "sculpt_mask_filter_solve", "target": "Cube",
                     "mode": "invert"})
    assert back["after"]["mean"] == pytest.approx(filtered["before"]["mean"])

    pivot = op(kiln, {"op": "sculpt_pivot_solve", "target": "Cube",
                      "pivot": "mask", "angle_deg": 90, "axis": [0, 1, 0]})
    assert pivot["max_displacement"] > 0.5
    assert all(-1.0 <= v <= 1.0 for v in pivot["pivot"])


def test_sculpt_filter_and_accel_audit(kiln):
    _cube(kiln)
    op(kiln, {"op": "sculpt_mask_cavity_declare", "target": "Cube",
              "mode": "convex"})
    r = op(kiln, {"op": "sculpt_filter_solve", "target": "Cube",
                  "mode": "laplacian", "iterations": 2, "strength": 0.5,
                  "mask_layer": "sculpt_mask"})
    assert r["vertices_moved"] == 8
    assert abs(r["volume_after"]) < abs(r["volume_before"])
    assert r["max_displacement"] > 0

    _cube(kiln)
    audit = op(kiln, {"op": "sculpt_accel_audit", "target": "Cube",
                      "grid": 8})
    assert audit["triangles"] == 12
    assert audit["rays"] == 64
    assert audit["hits"] > 0
    assert audit["mismatches"] == 0
    assert audit["verified"] is True
    declared = op(kiln, {"op": "sculpt_accel_audit", "target": "Cube",
                         "rays": [[[0, 0, -5], [0, 0, 1]],
                                  [[10, 10, -5], [0, 0, 1]]]})
    assert declared["hits"] == 1
    assert declared["mismatches"] == 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "sculpt_accel_audit", "target": "Cube",
                 "rays": [[[0, 0, -5], [0, 0, 0]]]})


def test_paint_layer_stencil_stroke_coverage(kiln):
    _cube(kiln)
    declared = op(kiln, {"op": "paint_layer_declare", "target": "Cube",
                         "source": "constant", "low": [0, 0, 0],
                         "high": [0, 0, 0]})
    assert declared["vertices"] == 8
    cov = op(kiln, {"op": "paint_coverage_report", "target": "Cube"})
    assert cov["unpainted_fraction"] == 1.0

    stencil = op(kiln, {"op": "paint_stencil_solve", "target": "Cube",
                        "center": [1, 1, 1], "normal": [0, 0, 1],
                        "radius": 0.6, "color": [1, 0, 0]})
    assert stencil["vertices_touched"] == 2  # planar projection, both z corners
    cov = op(kiln, {"op": "paint_coverage_report", "target": "Cube"})
    assert cov["painted_fraction"] == pytest.approx(0.25)
    assert cov["r"]["max"] > 0

    stroke = op(kiln, {"op": "paint_stroke_solve", "target": "Cube",
                       "points": [[-1, 1, -1], [1, 1, -1]],
                       "radius": 0.3, "color": [0, 1, 0]})
    assert stroke["stroke_length"] == pytest.approx(2.0)
    assert stroke["vertices_touched"] >= 2

    with pytest.raises(OpFailed):
        kiln.op({"op": "paint_stencil_solve", "target": "Cube",
                 "center": [50, 50, 50], "radius": 0.1})
    with pytest.raises(OpFailed):
        kiln.op({"op": "paint_layer_declare", "target": "Cube",
                 "source": "bogus"})


def test_script_audit_and_normalize(kiln):
    kiln.reset()
    text = "# build\ncreate cube\n\tbogus_verb now  \n  sculpt_mask_extract\n"
    audit = op(kiln, {"op": "script_audit", "text": text})
    assert audit["commands"] == 3
    assert audit["comments"] == 1
    assert audit["unknown_verb_count"] == 1
    assert audit["unknown_verbs"][0] == {"line": 3, "verb": "bogus_verb"}
    assert audit["healthy"] is False
    assert audit["trailing_whitespace_lines"] == 1
    assert audit["tab_indented_lines"] == 1

    norm = op(kiln, {"op": "script_normalize_solve", "text": text,
                     "spaces": 2})
    assert norm["idempotent"] is True
    assert "\t" not in norm["normalized"]
    assert norm["normalized"].endswith("\n")
    assert "bogus_verb now\n" in norm["normalized"]
    again = op(kiln, {"op": "script_normalize_solve",
                      "text": norm["normalized"], "spaces": 2})
    assert again["lines_changed"] == 0
    with pytest.raises(OpFailed):
        kiln.op({"op": "script_audit"})


def test_capability_manifest_audit_repair(kiln):
    kiln.reset()
    manifest = {"name": "demo", "version": "v1.2.3",
                "ops": ["sculpt_mask_extract", "sculpt_mask_extract",
                        "no_such_op", "paint_coverage_report"],
                "permissions": ["read", "teleport"]}
    audit = op(kiln, {"op": "capability_manifest_audit",
                      "manifest": manifest})
    assert audit["healthy"] is False
    assert audit["unknown_ops"] == ["no_such_op"]
    assert audit["duplicate_ops"] == ["sculpt_mask_extract"]
    assert audit["unknown_permissions"] == ["teleport"]
    assert "write_ops_without_write_permission" in audit["issues"]

    repaired = op(kiln, {"op": "capability_manifest_repair",
                         "manifest": manifest})
    assert repaired["healthy_after"] is True
    assert repaired["dropped_unknown_ops"] == ["no_such_op"]
    assert repaired["added_write_permission"] is True
    assert repaired["repaired_manifest"]["version"] == "1.2.3"
    assert repaired["repaired_manifest"]["ops"] == [
        "paint_coverage_report", "sculpt_mask_extract"]

    zero = op(kiln, {"op": "capability_manifest_audit",
                     "manifest": {"name": "x", "version": "0.0.0",
                                  "ops": [], "permissions": ["read"]}})
    assert "version_zero_obsolete" in zero["issues"]


def test_attribute_table_query_and_final_audit(kiln):
    _cube(kiln)
    op(kiln, {"op": "sculpt_mask_cavity_declare", "target": "Cube",
              "mode": "convex"})
    q = op(kiln, {"op": "attribute_table_query", "target": "Cube",
                  "columns": ["sculpt_mask", "y"],
                  "filter": {"column": "y", "op": ">", "value": 0},
                  "sort": {"column": "y", "desc": True},
                  "limit": 2})
    assert q["rows_total"] == 8
    assert q["rows_matched"] == 4
    assert q["rows_returned"] == 2
    assert q["rows"][0]["y"] == pytest.approx(1.0)
    with pytest.raises(OpFailed):
        kiln.op({"op": "attribute_table_query", "target": "Cube",
                 "columns": ["nope"]})

    audit = op(kiln, {"op": "final_domain_audit"})
    assert audit["healthy"] is True
    assert audit["scalar_layers"] >= 1
    assert audit["surface_ops"] == 1482
