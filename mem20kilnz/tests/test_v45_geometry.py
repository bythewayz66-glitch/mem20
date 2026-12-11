"""v4.5 slice 4 — geometry fixes.

Measured ground truth, before this slice (base 3f3c30c):
- QEM decimation inverted faces on spheres: 32-segment sphere LOD1/2/3
  carried 51/50/39 flipped faces, which geo_lod_autorepair then repaired
  after the fact. Root cause: the flip guard only examined faces
  containing both collapse endpoints — the faces that die — and never the
  surviving incident faces whose geometry actually moves.
- LOD UV seams smeared: acceptance asset (subdivided sphere, box UVs)
  UV deviation vs LOD0 measured mean 0.010/0.022/0.035 and max
  0.50/0.45/0.40 at LOD1/2/3, the maxima at box-projection seams where
  two charts' UVs were averaged into empty UV space.
- `translate` meant two operations: the op moves a scene node's
  transform; the graph node baked an offset into vertices. Same for
  rotate/scale.

After: zero flipped faces at every LOD level and decimate ratio swept,
autorepair a no-op, ceilings still exact; UV deviation max 0.0811 at
every level; graph transform nodes renamed mesh_translate/mesh_rotate/
mesh_scale with the old names as canonicalised aliases.
"""

from __future__ import annotations

from pathlib import Path

import pytest

from test_lods import _build_lod_scene, _uv_deviation


def _survey(kiln, target="Ball"):
    return kiln.op({"op": "geo_defect_survey", "target": target})["data"]["meshes"][0]


@pytest.mark.parametrize("ratio", [0.6, 0.5, 0.3, 0.15, 0.08])
def test_decimate_sphere_inverts_no_faces(kiln, ratio):
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "segments": 32})
    kiln.op({"op": "decimate", "target": "Ball", "ratio": ratio})
    d = _survey(kiln)
    assert d["flipped_faces"] == 0, d
    assert d["boundary_edges"] == 0, d
    assert d["nonmanifold_edges"] == 0, d
    assert d["degenerate_faces"] == 0, d
    assert d["watertight"] is True, d


def test_lod_levels_invert_no_faces_and_autorepair_is_noop(kiln):
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "segments": 32})
    kiln.op({"op": "lod", "target": "Ball"})
    r = kiln.op({"op": "geo_lod_autorepair", "target": "Ball"})["data"]
    assert r["meshes_repaired"] == 0, r
    assert [lvl["flips_found"] for lvl in r["levels"]] == [0, 0, 0], r
    # Ceilings still exact: 960 tris at 60/30/15%.
    assert [lvl["triangles_after"] for lvl in r["levels"]] == [576, 288, 144], r


def test_acceptance_lods_invert_no_faces(kiln):
    _build_lod_scene(kiln)
    kiln.op({"op": "lod", "target": "Ball"})
    r = kiln.op({"op": "geo_lod_autorepair", "target": "Ball"})["data"]
    assert [lvl["flips_found"] for lvl in r["levels"]] == [0, 0, 0], r
    assert [lvl["triangles_after"] for lvl in r["levels"]] == [1324, 662, 330], r


def test_lod_uv_seam_smear_is_bounded(kiln, tmp_path):
    """Seam-aware collapse cost + no cross-chart UV averaging.

    Before: max deviation 0.50/0.45/0.40. After: 0.0811 at every level,
    mean 0.0059/0.0225/0.0316. Bounds below pin the improvement with
    headroom, not the exact floats.
    """
    _build_lod_scene(kiln)
    kiln.op({"op": "export_lods", "path": str(tmp_path / "hero.glb"), "format": "glb"})
    base = tmp_path / "hero_LOD0.glb"
    for level, mean_bound in ((1, 0.01), (2, 0.03), (3, 0.04)):
        mean, worst = _uv_deviation(base, tmp_path / f"hero_LOD{level}.glb")
        assert mean < mean_bound, f"LOD{level} mean UV deviation {mean:.4f}"
        assert worst < 0.15, f"LOD{level} worst UV deviation {worst:.4f}"


def _graph(kiln, name="g"):
    kiln.op({"op": "graph_create", "name": name})
    return name


def test_graph_transform_nodes_are_mesh_prefixed(kiln):
    types = {t["type"] for t in kiln.op({"op": "graph_types"})["data"]["types"]}
    assert {"mesh_translate", "mesh_rotate", "mesh_scale"} <= types
    # The ambiguous names are not advertised: they belong to the ops.
    assert "translate" not in types
    assert "rotate" not in types
    assert "scale" not in types


def test_graph_transform_alias_canonicalises(kiln):
    _graph(kiln)
    r = kiln.op({"op": "graph_node", "graph": "g", "type": "translate", "name": "t"})
    assert r["data"]["type"] == "mesh_translate", r
    r = kiln.op({"op": "graph_node", "graph": "g", "type": "scale", "name": "s"})
    assert r["data"]["type"] == "mesh_scale", r
    info = kiln.op({"op": "graph_info", "graph": "g"})["data"]
    stored = {n["name"]: n["type"] for n in info["nodes"]}
    assert stored == {"t": "mesh_translate", "s": "mesh_scale"}, stored


def test_mesh_translate_bakes_vertices_op_translate_moves_node(kiln):
    # Graph node: offset baked into the evaluated mesh bounds.
    _graph(kiln)
    kiln.op({"op": "graph_node", "graph": "g", "type": "primitive", "name": "P"})
    kiln.op({"op": "graph_set", "graph": "g", "node": "P", "socket": "primitive",
             "value": "cube"})
    kiln.op({"op": "graph_node", "graph": "g", "type": "mesh_translate", "name": "T"})
    kiln.op({"op": "graph_set", "graph": "g", "node": "T", "socket": "offset",
             "value": [2, 0, 0]})
    kiln.op({"op": "graph_link", "graph": "g", "node": "T", "socket": "mesh",
             "from": "P"})
    kiln.op({"op": "graph_node", "graph": "g", "type": "output", "name": "o"})
    kiln.op({"op": "graph_link", "graph": "g", "node": "o", "socket": "mesh",
             "from": "T"})
    r = kiln.op({"op": "graph_evaluate", "graph": "g"})["data"]
    row = [n for n in r["nodes"] if n["name"] == "T"][0]
    assert row["type"] == "mesh_translate", row
    assert row["bounds_min"][0] == pytest.approx(1.5, abs=1e-5), row
    assert row["bounds_max"][0] == pytest.approx(2.5, abs=1e-5), row

    # Op: node transform moves, vertices stay.
    kiln.op({"op": "create", "primitive": "cube", "name": "Box"})
    kiln.op({"op": "translate", "target": "Box", "delta": [2, 0, 0]})
    node = [n for n in kiln.describe()["nodes"] if n["name"] == "Box"][0]
    assert node["t"][0] == pytest.approx(2.0, abs=1e-5), node
    assert node["local_min"][0] == pytest.approx(-0.5, abs=1e-5), node
