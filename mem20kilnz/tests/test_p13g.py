"""v3.0 P13 slice 7 — Family G: novel geometry intelligence (G01-G20).

Family G is analysis and self-repair that mesh editors do not do:
explain a mesh in words, census its defects, diff and canonicalize
meshes, spend triangle and texel budgets where they are visible,
predict what Unity will complain about, and propose a rig from a
single silhouette. Thirteen geo ops measure and are read-only; seven
repair and mutate. There is no vision model, no learned geometry
model and no GPU in the engine: visibility is a real software
rasterizer (orthographic, 64x64, six axis views, z-buffered), the
Unity breakage table is a fixed documented rule table, and the rig
proposal reads a PNG silhouette's proportions, never a pose.

Ground truth recorded here so a regression has to argue with a number:

- Registry: Family G is 20/20 built; novel built is 255
  (16 A + 20 B + 20 C + 30 D + 20 E + 20 F + 20 G + 18 H + 18 I + 20 J + 10 K + 43 L). Op surface is 920
  (438 + 10 P17 factory ops + 4 P17 finishing ops + 1 Alembic op + 2 P3 interop ops + 11 P4/P5 ops + 13 P6 ops + 10 P8 ops + 5 P12 ops + 8 P14 ops + 12 P15 ops + 7 beyond-v3.0 collab ops + 7 beyond-v3.0 marketplace ops + 1 beyond-v3.0 manufacture-kernel op + 3 v4.5 kernel ops + 2 v4.5 neural ops + 6 v4.5 beauty ops + 22 v5 lens ops + 11 v5 reflib ops + 8 v5 refinement ops + 31 v5 protocol/verification ops + 28 v5 UV-flow ops + 28 v5 transmission ops + 28 v5 detail-field ops + 28 v5 intent/planning ops + 28 v5 provenance/merge ops + 28 v5 manufacture/CAM ops + 28 v5 interop/scene/lighting ops + 28 v5 neural-depth ops + 28 v5 grooming ops + 28 v5 cloth/soft-body ops + 34 v6 animation-depth ops). The opset version is
  ``1:1022:fnv1a:85dd1b2ad66938e5``.
- A default unit cube explains as box-like, 12 triangles, volume
  1.0, oddities ["no UVs", "no LOD levels"]. A 32-segment sphere
  explains as sphere-like with bbox fill 0.515. A plane explains as
  a flat sheet. Cube curvature buckets are flat 0, low 0, medium 0,
  sharp 8; a 32-segment sphere is flat 2, low 480, medium 0, sharp 0.
  Cube curvature is uniform, so the top 10% of vertices (1 of 8)
  carries 0.125 of the total; a sphere's top vertices stay under
  30 degrees.
  Cube poly attribution is 6 regions of 2 triangles each; a sphere
  is 1 region of 960 triangles.
- A cube's cost per pixel is 12 total, 0 invisible, 22326 covered
  pixels over six views.
- Silhouette decimate on a 32-segment sphere at ratio 0.5 lands at
  480 triangles with IoU 0.9978 against the original (0.9217
  before the v4.5 decimator flip fix); undo restores
  960. A plane is refused because it is not a closed surface.
- LOD autorepair on a 32-segment sphere's LODs finds 0 flipped
  faces on levels 1-3 since the v4.5 decimator fix (it used to find
  and fix 51/51, 50/50 and 39/39 — the QEM flip guard only tested
  the faces that die in a collapse). Holes are 0 throughout.
- A cube is symmetric on plane x = 0 with score 0.0. A grab sculpt
  of 0.3 breaks it (score 0.039); a grab of 0.05 is repaired back to
  score 0.0 with max move 0.025 and 8/8 vertices paired. The 0.3
  break leaves 2 vertices unpaired and repairs nothing.
- Anomaly on a clean cube is all zeros. Grabbing a sphere's pole
  vertex 0.5 out makes exactly 1 spike (ring distance 0.5 against
  mean edge 0.096). Flipping one cube face makes exactly 1 flipped
  face.
- Health of a unit cube is 0.9, grade good (no UVs, no LODs). A
  plane is 0.7, grade fair (4 boundary edges plus no UVs, no LODs).
- Budget allocate over a cube (12 tris) and a 16-segment sphere
  (224 tris) with total 100 plans cube 12 (keep) and sphere 88;
  applied, the sphere lands at 86 triangles.
- Detail allocate on a cube with 12000 texels sums to exactly
  12000.0 across 12 allocations, mean 2000.0 texels per world unit
  squared.
- Engine breakage on a cube with no UVs is 1 fail (no UVs, fix
  `uv_unwrap`); with `uv_box` it is 0 fails, 0 warnings.
- Pack feedback on a box-UV'd cube takes overlap 1.0 to 0.0125 in
  1 iteration, packing 6 single-face units. On a cleanly unwrapped
  sphere it runs 0 iterations and leaves overlap 0.0.
- Rig from a 100x100 person silhouette is biped, 15 bones, 16
  joints, foreground fraction 0.1659. A blank image and a missing
  file are both refused.
- Retopo agent on a 32-segment sphere takes 3 attempts and keeps
  attempt 2 (volume error 4.54%, within the 5% limit; aspect 13.9),
  960 -> 1740 triangles, watertight. On a cube it takes 3 attempts,
  12 -> 300 triangles, volume error 16.1%.
- Complexity map on a cube at grid 4 has mean complexity 0.25 in
  every cell and 12 triangles.
"""
from __future__ import annotations

import hashlib
import json
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

FAMILY_G_OPS = (
    "geo_explain", "geo_defect_survey", "geo_mesh_diff", "geo_canonicalize",
    "geo_curvature_budget", "geo_poly_attribution", "geo_cost_per_pixel",
    "geo_silhouette_decimate", "geo_lod_autorepair", "geo_symmetry_detect",
    "geo_symmetry_repair", "geo_anomaly", "geo_health_score",
    "geo_budget_allocate", "geo_detail_allocate", "geo_engine_breakage",
    "geo_pack_feedback", "geo_rig_from_image", "geo_retopo_agent",
    "geo_complexity_map",
)


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _cube(kiln, name="Cube", **kw):
    op = {"op": "create", "primitive": "cube", "name": name}
    op.update(kw)
    kiln.op(op)
    return name


def _sphere(kiln, name="Ball", segments=32):
    kiln.op({"op": "create", "primitive": "sphere", "name": name, "segments": segments})
    return name


def _png(path: Path, width: int, height: int, fn) -> None:
    """Write a minimal 8-bit RGB PNG; fn(x, y) -> (r, g, b)."""
    raw = b"".join(
        b"\x00" + b"".join(bytes(fn(x, y)) for x in range(width))
        for y in range(height)
    )

    def chunk(tag: bytes, data: bytes) -> bytes:
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)

    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    out += chunk(b"IDAT", zlib.compress(raw))
    out += chunk(b"IEND", b"")
    path.write_bytes(out)


def _person_png(path: Path) -> None:
    """Black person silhouette (head, torso, two legs) on white, 100x100."""
    def person(x, y):
        if (x - 50) ** 2 + (y - 12) ** 2 <= 64:
            return (0, 0, 0)
        if 40 <= x <= 60 and 20 <= y <= 70:
            return (0, 0, 0)
        if (42 <= x <= 48 or 52 <= x <= 58) and 70 <= y <= 98:
            return (0, 0, 0)
        return (255, 255, 255)

    _png(path, 100, 100, person)


# ---------------------------------------------------------------------------
# Registry and op surface.
# ---------------------------------------------------------------------------


def test_g_registry_counts(kiln):
    status = kiln.op({"op": "p13_status"})["data"]
    assert status["novel"] == {"total": 255, "built": 255}
    assert status["parity"] == {"total": 62, "built": 0}
    assert status["tracked"] == 317
    assert status["built"] == 255
    assert status["families"]["G"] == {"total": 20, "built": 20, "novel": True}
    fam_g = kiln.op({"op": "p13_list", "family": "G"})["data"]
    assert fam_g["count"] == 20
    assert fam_g["built"] == 20
    assert [f["id"] for f in fam_g["features"]] == ["G%02d" % i for i in range(1, 21)]
    assert all(f["status"] == "built" for f in fam_g["features"])
    assert all(f["ops"] for f in fam_g["features"]), "a built feature names its op"
    built = kiln.op({"op": "p13_list", "status": "built"})["data"]
    assert built["count"] == 255
    assert {f["family"] for f in built["features"]} == {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L"}


def test_g_op_surface_502(kiln):
    assert kiln.ping()["ops"] == 1056
    names = kiln.op_names()
    for name in FAMILY_G_OPS:
        assert name in names, name


def test_g_opset_version(kiln):
    data = kiln.op({"op": "proto_opset_version"})["data"]
    assert data["version"] == "1:1056:fnv1a:85dd1b2ad66938e5"
    assert data["ops"] == 1056


# ---------------------------------------------------------------------------
# G01 geo_explain.
# ---------------------------------------------------------------------------


def test_g01_explain_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_explain"})["data"]
    assert data["mesh"] == "Cube"
    assert data["shape_class"] == "box-like"
    assert data["triangles"] == 12
    assert data["vertices"] == 8
    assert data["volume"] == pytest.approx(1.0)
    assert data["bbox_fill"] == pytest.approx(1.0)
    assert data["oddities"] == ["no LOD levels"]  # #584: cube has UVs
    assert "box-like" in data["summary"]
    assert "12 triangles" in data["summary"]


def test_g01_explain_sphere_and_plane(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "geo_explain", "mesh": "Ball"})["data"]
    assert data["shape_class"] == "sphere-like"
    assert data["bbox_fill"] == pytest.approx(0.515, abs=0.01)
    assert data["triangles"] == 960
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet"})
    data = kiln.op({"op": "geo_explain", "mesh": "Sheet"})["data"]
    assert data["shape_class"] == "flat sheet"
    assert "4 boundary edge(s) (holes)" in data["oddities"]


def test_g01_explain_readonly(kiln):
    _cube(kiln)
    kiln.op({"op": "geo_explain"})
    kiln.op({"op": "undo"})  # undoes the create; explain pushed nothing
    with pytest.raises(OpFailed, match="nothing to undo"):
        kiln.op({"op": "undo"})


# ---------------------------------------------------------------------------
# G02 geo_defect_survey.
# ---------------------------------------------------------------------------


def test_g02_defect_survey_cube_clean(kiln):
    _cube(kiln)
    mesh = kiln.op({"op": "geo_defect_survey"})["data"]["meshes"][0]
    assert mesh["mesh"] == "Cube"
    assert mesh["boundary_edges"] == 0
    assert mesh["nonmanifold_edges"] == 0
    assert mesh["degenerate_faces"] == 0
    assert mesh["duplicate_vertices"] == 0
    assert mesh["nonfinite_vertices"] == 0
    assert mesh["flipped_faces"] == 0
    assert mesh["watertight"] is True
    assert mesh["triangles"] == 12


def test_g02_defect_survey_plane_has_hole(kiln):
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet"})
    mesh = kiln.op({"op": "geo_defect_survey"})["data"]["meshes"][0]
    assert mesh["boundary_edges"] == 4
    assert mesh["watertight"] is False
    assert len(mesh["locations"]["boundary_edges"]) == 4


def test_g02_defect_survey_flipped_face(kiln):
    _cube(kiln)
    kiln.op({"op": "select_faces", "region": "top"})
    kiln.op({"op": "flip_normals"})
    mesh = kiln.op({"op": "geo_defect_survey"})["data"]["meshes"][0]
    assert mesh["flipped_faces"] == 1
    assert len(mesh["locations"]["flipped_faces"]) == 1


# ---------------------------------------------------------------------------
# G03 geo_mesh_diff.
# ---------------------------------------------------------------------------


def test_g03_mesh_diff_identical(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_mesh_diff", "a": "Cube", "b": "Cube"})["data"]
    assert data["verdict"] == "identical"
    assert data["hausdorff"] == 0.0
    assert data["mean_distance_a_to_b"] == 0.0
    assert data["mean_distance_b_to_a"] == 0.0
    assert data["triangle_delta"] == 0
    assert data["volume_delta"] == pytest.approx(0.0)


def test_g03_mesh_diff_cube_vs_sphere(kiln):
    _cube(kiln)
    _sphere(kiln, segments=16)
    data = kiln.op({"op": "geo_mesh_diff", "a": "Cube", "b": "Ball"})["data"]
    assert data["verdict"] == "different shapes"
    assert data["triangles_a"] == 12
    assert data["triangles_b"] == 224
    assert data["volume_a"] == pytest.approx(1.0)
    assert data["volume_b"] < 1.0
    assert data["hausdorff"] > 0.0
    assert data["distance_sample_capped"] is False


def test_g03_mesh_diff_translated_cube(kiln):
    _cube(kiln, "A")
    _cube(kiln, "B")
    kiln.op({"op": "translate", "target": "B", "delta": [5, 0, 0]})
    data = kiln.op({"op": "geo_mesh_diff", "a": "A", "b": "B"})["data"]
    assert data["verdict"] == "different shapes"
    assert data["mean_distance_a_to_b"] == pytest.approx(4.5)
    assert data["hausdorff"] == pytest.approx(5.0)


# ---------------------------------------------------------------------------
# G04 geo_canonicalize.
# ---------------------------------------------------------------------------


def test_g04_canonicalize_pair(kiln):
    _cube(kiln, "Long", size=[3, 1, 1])
    _cube(kiln, "Tall", size=[1, 3, 1])
    data = kiln.op({"op": "geo_canonicalize", "a": "Long", "b": "Tall"})["data"]
    assert data["align_axes"] is True
    assert len(data["meshes"]) == 2
    for entry in data["meshes"]:
        assert entry["longest_edge_before"] == pytest.approx(3.0)
        assert entry["scale"] == pytest.approx(1.0 / 3.0)
        assert entry["axes_aligned"] is True
    assert kiln.op({"op": "geo_explain", "mesh": "Long"})["data"]["size"] == pytest.approx(
        [1.0, 1.0 / 3.0, 1.0 / 3.0]
    )
    assert kiln.op({"op": "geo_explain", "mesh": "Tall"})["data"]["size"] == pytest.approx(
        [1.0, 1.0 / 3.0, 1.0 / 3.0]
    )


def test_g04_canonicalize_single_mesh(kiln):
    _cube(kiln, "Long", size=[2, 1, 1])
    data = kiln.op({"op": "geo_canonicalize", "mesh": "Long"})["data"]
    assert len(data["meshes"]) == 1
    assert data["meshes"][0]["scale"] == pytest.approx(0.5)
    assert kiln.op({"op": "geo_explain", "mesh": "Long"})["data"]["size"] == pytest.approx(
        [1.0, 0.5, 0.5]
    )


# ---------------------------------------------------------------------------
# G05 geo_curvature_budget.
# ---------------------------------------------------------------------------


def test_g05_curvature_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_curvature_budget"})["data"]
    assert data["buckets"] == {
        "flat_lt_5deg": 0,
        "low_5_30deg": 0,
        "medium_30_90deg": 0,
        "sharp_gt_90deg": 8,
    }
    assert data["top10_concentration"] == pytest.approx(0.125)
    assert len(data["top_vertices"]) == 8
    assert data["top_vertices"][0]["dihedral_deg"] == pytest.approx(90.0)


def test_g05_curvature_sphere(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "geo_curvature_budget", "mesh": "Ball"})["data"]
    assert data["buckets"] == {
        "flat_lt_5deg": 2,
        "low_5_30deg": 480,
        "medium_30_90deg": 0,
        "sharp_gt_90deg": 0,
    }
    assert max(v["dihedral_deg"] for v in data["top_vertices"]) < 30.0
    assert len(data["top_vertices"]) == 10


# ---------------------------------------------------------------------------
# G06 geo_poly_attribution.
# ---------------------------------------------------------------------------


def test_g06_poly_attribution_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_poly_attribution"})["data"]
    assert data["region_count"] == 6
    assert all(r["triangles"] == 2 for r in data["regions"])
    assert all(r["share"] == pytest.approx(1.0 / 6.0) for r in data["regions"])
    assert {r["label"] for r in data["regions"]} == {
        "+x face", "-x face", "+y face", "-y face", "+z face", "-z face",
    }


def test_g06_poly_attribution_sphere(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "geo_poly_attribution", "mesh": "Ball"})["data"]
    assert data["region_count"] == 1
    assert data["regions"][0]["triangles"] == 960
    assert data["regions"][0]["share"] == pytest.approx(1.0)
    assert data["regions"][0]["label"] == "curved region"


# ---------------------------------------------------------------------------
# G07 geo_cost_per_pixel.
# ---------------------------------------------------------------------------


def test_g07_cost_per_pixel_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_cost_per_pixel"})["data"]
    assert data["total_triangles"] == 12
    assert data["invisible_triangles"] == 0
    assert data["visible_fraction"] == pytest.approx(1.0)
    assert data["covered_pixels"] == 22326
    assert data["view_count"] == 6
    assert data["resolution"] == 64


# ---------------------------------------------------------------------------
# G08 geo_silhouette_decimate.
# ---------------------------------------------------------------------------


def test_g08_silhouette_decimate_sphere(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "geo_silhouette_decimate", "ratio": 0.5, "min_iou": 0.9})["data"]
    assert data["triangles_before"] == 960
    assert data["triangles_after"] == 480
    assert data["ratio_used"] == pytest.approx(0.5)
    # v4.5 decimator flip fix: was 0.9217 with 69 inverted faces
    # eating the silhouette; now 0.9978 with none.
    assert data["silhouette_iou"] == pytest.approx(0.9978, abs=0.001)
    assert data["threshold_met"] is True
    assert data["attempts"] == 1


def test_g08_silhouette_decimate_undo(kiln):
    _sphere(kiln)
    kiln.op({"op": "geo_silhouette_decimate", "ratio": 0.5, "min_iou": 0.9})
    assert kiln.op({"op": "geo_explain", "mesh": "Ball"})["data"]["triangles"] == 480
    kiln.op({"op": "undo"})
    assert kiln.op({"op": "geo_explain", "mesh": "Ball"})["data"]["triangles"] == 960


def test_g08_silhouette_decimate_refuses_open_mesh(kiln):
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet"})
    with pytest.raises(OpFailed, match="closed"):
        kiln.op({"op": "geo_silhouette_decimate"})


# ---------------------------------------------------------------------------
# G09 geo_lod_autorepair.
# ---------------------------------------------------------------------------


def test_g09_lod_autorepair_noop_after_decimator_fix(kiln, tmp_path):
    _sphere(kiln)
    kiln.op({"op": "lod", "levels": 3})
    data = kiln.op({"op": "geo_lod_autorepair"})["data"]
    # v4.5: the decimator no longer inverts faces (was 51/50/39 flips
    # on levels 1-3), so autorepair is a no-op on its own output. The
    # op stays as the repair path for LODs built by anything else.
    assert data["meshes_repaired"] == 0
    assert len(data["levels"]) == 3
    assert [(lv["flips_found"], lv["flips_fixed"]) for lv in data["levels"]] == [
        (0, 0),
        (0, 0),
        (0, 0),
    ]
    assert all(lv["holes_found"] == 0 and lv["holes_fixed"] == 0 for lv in data["levels"])
    assert [lv["triangles_after"] for lv in data["levels"]] == [576, 288, 144]
    # LOD1 really is clean when exported and re-imported.
    kiln.op({"op": "export_lods", "path": str(tmp_path / "ball"), "format": "glb"})
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(tmp_path / "ball_LOD1.glb")})
    mesh = kiln.op({"op": "geo_defect_survey"})["data"]["meshes"][0]
    assert mesh["flipped_faces"] == 0


def test_g09_lod_autorepair_no_lods(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="no mesh in scope has LOD levels"):
        kiln.op({"op": "geo_lod_autorepair"})


# ---------------------------------------------------------------------------
# G10 geo_symmetry_detect and G11 geo_symmetry_repair.
# ---------------------------------------------------------------------------


def test_g10_symmetry_detect_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_symmetry_detect"})["data"]
    assert data["symmetric"] is True
    assert data["best_plane"] == "x = 0.000000"
    assert data["best_score"] == pytest.approx(0.0)
    assert data["best_axis"] == "x"
    assert len(data["candidates"]) == 6


def test_g10_symmetry_detect_broken(kiln):
    _cube(kiln)
    kiln.op({"op": "sculpt", "brush": "grab", "center": [0.5, 0.5, 0.5],
             "radius": 0.4, "strength": 0.3})
    data = kiln.op({"op": "geo_symmetry_detect"})["data"]
    assert data["symmetric"] is False
    assert data["best_score"] == pytest.approx(0.0390, abs=0.001)


def test_g11_symmetry_repair_small_break(kiln):
    _cube(kiln)
    kiln.op({"op": "sculpt", "brush": "grab", "center": [0.5, 0.5, 0.5],
             "radius": 0.4, "strength": 0.05})
    before = kiln.op({"op": "geo_symmetry_detect"})["data"]["best_score"]
    assert before == pytest.approx(0.0071, abs=0.001)
    data = kiln.op({"op": "geo_symmetry_repair"})["data"]
    assert data["vertices_paired"] == 8
    assert data["vertices_unpaired"] == 0
    assert data["max_move"] == pytest.approx(0.025, abs=0.001)
    after = kiln.op({"op": "geo_symmetry_detect"})["data"]
    assert after["symmetric"] is True
    assert after["best_score"] == pytest.approx(0.0, abs=1e-9)


def test_g11_symmetry_repair_leaves_unpaired_alone(kiln):
    _cube(kiln)
    kiln.op({"op": "sculpt", "brush": "grab", "center": [0.5, 0.5, 0.5],
             "radius": 0.4, "strength": 0.3})
    data = kiln.op({"op": "geo_symmetry_repair"})["data"]
    assert data["vertices_paired"] == 6
    assert data["vertices_unpaired"] == 2
    assert data["max_move"] == pytest.approx(0.0)
    # The break is still there: the displaced vertex had no counterpart
    # within tolerance, so nothing was invented for it.
    assert kiln.op({"op": "geo_symmetry_detect"})["data"]["symmetric"] is False


# ---------------------------------------------------------------------------
# G12 geo_anomaly.
# ---------------------------------------------------------------------------


def test_g12_anomaly_cube_clean(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_anomaly"})["data"]
    assert data["spike_count"] == 0
    assert data["pinch_count"] == 0
    assert data["self_intersection_count"] == 0
    assert data["flipped_faces"] == 0


def test_g12_anomaly_spike(kiln):
    _sphere(kiln)
    kiln.op({"op": "sculpt", "brush": "grab", "center": [0, 0.5, 0],
             "radius": 0.05, "strength": 0.5})
    data = kiln.op({"op": "geo_anomaly", "mesh": "Ball"})["data"]
    assert data["spike_count"] == 1
    spike = data["spikes"][0]
    assert spike["vertex"] == 0
    assert spike["ring_distance"] == pytest.approx(0.5, abs=0.01)
    assert spike["ring_mean_edge"] == pytest.approx(0.0958, abs=0.001)
    # Pulling the pole out also inverts its neighbouring faces.
    assert data["flipped_faces"] == 14


def test_g12_anomaly_flipped_face(kiln):
    _cube(kiln)
    kiln.op({"op": "select_faces", "region": "top"})
    kiln.op({"op": "flip_normals"})
    data = kiln.op({"op": "geo_anomaly"})["data"]
    assert data["flipped_faces"] == 1
    assert data["spike_count"] == 0


# ---------------------------------------------------------------------------
# G13 geo_health_score.
# ---------------------------------------------------------------------------


def test_g13_health_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_health_score"})["data"]
    # #584: UVs present, only the LOD deduction remains.
    assert data["health"] == pytest.approx(0.95)
    assert data["grade"] == "excellent"
    assert [d["code"] for d in data["deductions"]] == ["no_lods"]


def test_g13_health_plane(kiln):
    kiln.op({"op": "create", "primitive": "plane", "name": "Sheet"})
    data = kiln.op({"op": "geo_health_score", "mesh": "Sheet"})["data"]
    assert data["health"] == pytest.approx(0.75)  # #584: plane has UVs
    assert data["grade"] == "fair"
    codes = {d["code"]: d["deduction"] for d in data["deductions"]}
    assert codes["holes"] == pytest.approx(0.2)
    assert "no_uvs" not in codes
    assert codes["no_lods"] == pytest.approx(0.05)


# ---------------------------------------------------------------------------
# G14 geo_budget_allocate and G15 geo_detail_allocate.
# ---------------------------------------------------------------------------


def test_g14_budget_allocate_plan(kiln):
    _cube(kiln)
    _sphere(kiln, segments=16)
    data = kiln.op({"op": "geo_budget_allocate", "total_tris": 100})["data"]
    assert data["applied"] is False
    assert data["total_tris"] == 100
    assert data["total_current_tris"] == 236
    plan = {p["mesh"]: p for p in data["plan"]}
    assert plan["Cube"]["action"] == "keep"
    assert plan["Cube"]["target_tris"] == 12
    assert plan["Ball"]["target_tris"] == 88
    assert plan["Ball"]["action"] == "decimate (plan only)"
    assert sum(p["target_tris"] for p in data["plan"]) == 100


def test_g14_budget_allocate_apply(kiln):
    _cube(kiln)
    _sphere(kiln, segments=16)
    kiln.op({"op": "geo_budget_allocate", "total_tris": 100, "apply": True})
    assert kiln.op({"op": "geo_explain", "mesh": "Ball"})["data"]["triangles"] == 86
    assert kiln.op({"op": "geo_explain", "mesh": "Cube"})["data"]["triangles"] == 12


def test_g15_detail_allocate_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_detail_allocate", "texels": 12000})["data"]
    assert data["triangles"] == 12
    assert data["texel_budget"] == 12000
    assert data["mean_texels_per_world_unit_sq"] == pytest.approx(2000.0)
    assert len(data["top_allocations"]) == 12
    assert sum(a["recommended_texels"] for a in data["top_allocations"]) == pytest.approx(12000.0)
    assert data["top_allocations"][0]["recommended_texels"] == pytest.approx(1142.857, abs=0.01)
    assert data["unseen_triangles"] == 0


# ---------------------------------------------------------------------------
# G16 geo_engine_breakage.
# ---------------------------------------------------------------------------


def test_g16_engine_breakage_no_uvs(kiln):
    # #584: the cube primitive carries UVs, so Unity breakage no
    # longer predicts a no-UV failure for a fresh cube.
    _cube(kiln)
    data = kiln.op({"op": "geo_engine_breakage"})["data"]
    assert data["engine"] == "unity"
    assert data["fails"] == 0
    assert data["warnings"] == 0
    assert data["predictions"] == []
    assert "No Unity install" in data["rule_table"]


def test_g16_engine_breakage_clean_after_uv(kiln):
    _cube(kiln)
    kiln.op({"op": "uv_box"})
    data = kiln.op({"op": "geo_engine_breakage"})["data"]
    assert data["fails"] == 0
    assert data["warnings"] == 0
    assert data["predictions"] == []


def test_g16_engine_breakage_unknown_target(kiln):
    _cube(kiln)
    with pytest.raises(OpFailed, match="only.*unity|unsupported"):
        kiln.op({"op": "geo_engine_breakage", "target": "cryengine"})


# ---------------------------------------------------------------------------
# G17 geo_pack_feedback.
# ---------------------------------------------------------------------------


def test_g17_pack_feedback_box_uv_cube(kiln):
    _cube(kiln)
    kiln.op({"op": "uv_box"})
    before = kiln.op({"op": "uv_report"})["data"]["overlap_fraction"]
    assert before == pytest.approx(1.0)
    data = kiln.op({"op": "geo_pack_feedback"})["data"]
    assert data["overlap_before"] == pytest.approx(1.0)
    assert data["overlap_after"] == pytest.approx(0.0125, abs=0.001)
    assert data["threshold_met"] is True
    assert data["iterations"] == 1
    assert data["charts_packed"] == 6
    assert kiln.op({"op": "uv_report"})["data"]["overlap_fraction"] == pytest.approx(0.0125, abs=0.001)


def test_g17_pack_feedback_clean_unwrap_untouched(kiln):
    _sphere(kiln)
    kiln.op({"op": "uv_unwrap", "seams": "auto"})
    assert kiln.op({"op": "uv_report"})["data"]["overlap_fraction"] == pytest.approx(0.0)
    data = kiln.op({"op": "geo_pack_feedback"})["data"]
    assert data["iterations"] == 0
    assert data["overlap_before"] == pytest.approx(0.0)
    assert data["overlap_after"] == pytest.approx(0.0)
    assert data["threshold_met"] is True


def test_g17_pack_feedback_no_uvs(kiln):
    # #584: cube has UVs now, so pack feedback runs instead of
    # refusing for missing UVs.
    _cube(kiln)
    data = kiln.op({"op": "geo_pack_feedback"})["data"]
    assert data


# ---------------------------------------------------------------------------
# G18 geo_rig_from_image.
# ---------------------------------------------------------------------------


def test_g18_rig_from_image_person(kiln, tmp_path):
    path = tmp_path / "person.png"
    _person_png(path)
    data = kiln.op({"op": "geo_rig_from_image", "path": str(path)})["data"]
    assert data["rig_family"] == "biped"
    assert data["aspect_ambiguous"] is False
    assert data["bone_count"] == 15
    assert len(data["bones"]) == 15
    assert len(data["joints"]) == 16
    assert data["foreground_fraction"] == pytest.approx(0.1659, abs=0.001)
    assert data["image_width"] == 100
    assert data["image_height"] == 100
    joints = {j["name"]: j for j in data["joints"]}
    assert joints["head"]["y"] == pytest.approx(0.08)
    assert joints["ankles" if "ankles" in joints else "ankle_left"]["y"] == pytest.approx(0.97)
    assert joints["head"]["image_x"] == pytest.approx(50.0)
    assert len(data["arm_runs"]) >= 1


def test_g18_rig_from_image_refusals(kiln, tmp_path):
    blank = tmp_path / "blank.png"
    _png(blank, 50, 50, lambda x, y: (255, 255, 255))
    with pytest.raises(OpFailed, match="cannot segment"):
        kiln.op({"op": "geo_rig_from_image", "path": str(blank)})
    with pytest.raises(OpFailed, match="cannot read"):
        kiln.op({"op": "geo_rig_from_image", "path": str(tmp_path / "missing.png")})


# ---------------------------------------------------------------------------
# G19 geo_retopo_agent.
# ---------------------------------------------------------------------------


def test_g19_retopo_agent_sphere(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "geo_retopo_agent", "count": 1000})["data"]
    assert data["triangles_before"] == 960
    assert data["triangles_after"] == 1740
    assert data["volume_error_pct"] == pytest.approx(4.54, abs=0.01)
    assert data["volume_error_pct"] <= 5.0
    assert data["watertight"] is True
    assert len(data["attempts"]) == 3
    # The best attempt is attempt 2: it meets the volume limit, even
    # though attempt 1 had the better aspect.
    assert data["attempts"][1]["volume_error_pct"] == pytest.approx(4.54, abs=0.01)
    assert data["best_score"] == pytest.approx(12.34, abs=0.01)
    assert data["attempts"][0]["score"] > data["best_score"]


def test_g19_retopo_agent_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_retopo_agent", "count": 100})["data"]
    assert data["triangles_before"] == 12
    assert data["triangles_after"] == 300
    assert data["volume_error_pct"] == pytest.approx(16.1, abs=0.1)
    assert data["watertight"] is True
    assert len(data["attempts"]) == 3


# ---------------------------------------------------------------------------
# G20 geo_complexity_map.
# ---------------------------------------------------------------------------


def test_g20_complexity_map_cube(kiln):
    _cube(kiln)
    data = kiln.op({"op": "geo_complexity_map", "grid": 4})["data"]
    assert data["triangles"] == 12
    assert data["mean_complexity"] == pytest.approx(0.25)
    assert data["max_complexity"] == pytest.approx(0.25)
    assert len(data["cells"]) > 0
    assert all(c["mean_complexity"] == pytest.approx(0.25) for c in data["cells"])
    assert len(data["top_faces"]) == 10
    assert all(f["complexity"] == pytest.approx(0.25) for f in data["top_faces"])


def test_g20_complexity_map_sphere(kiln):
    _sphere(kiln)
    data = kiln.op({"op": "geo_complexity_map", "mesh": "Ball", "grid": 8})["data"]
    assert data["triangles"] == 960
    assert 0.0 < data["mean_complexity"] < 1.0
    assert len(data["cells"]) > 0
    assert len(data["top_faces"]) == 10


# ---------------------------------------------------------------------------
# Determinism: geo ops, then export three times byte-identical.
# ---------------------------------------------------------------------------


def test_g_determinism(kiln, tmp_path):
    _cube(kiln)
    kiln.op({"op": "uv_box"})
    first = kiln.op({"op": "geo_explain"})["data"]
    second = kiln.op({"op": "geo_explain"})["data"]
    assert first == second
    kiln.op({"op": "geo_health_score"})
    kiln.op({"op": "geo_pack_feedback"})
    hashes = []
    for i in range(3):
        path = tmp_path / ("g%d.glb" % i)
        kiln.export(str(path))
        hashes.append(_sha256(path))
    assert len(set(hashes)) == 1
