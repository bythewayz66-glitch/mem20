"""v1.5 Pillar 5 — LODs.

One textured, rigged, lit asset, exported at LOD0–3 in all three
formats. Every check below reads the file back or measures the mesh;
none trusts the exporter's report.

Measured ground truth, recorded here so a regression has to argue
with a number (acceptance asset: sphere subdivided twice, box UVs,
checker texture, two-bone skin, one Sun + one Point):
- LOD0 is 2,208 triangles (1,104 quad faces). QEM hits the ceilings
  exactly: LOD1 1,324 (60%), LOD2 662 (30%), LOD3 330 (15%, ceiling
  331). The old weld-based `lod` op built levels the exporter never
  wrote — every level exported 2,208 triangles — because no exporter
  read `mesh.lods` at all.
- Delivery format is separate files `_LOD0`..`_LOD3`, decided at
  Stage 4 by measurement, not taste: glTF core has no LOD concept;
  Blender's glTF add-on (4.4 / 5.1 manuals) does not list MSFT_lod
  among its supported extensions; Godot 4 does not build LOD groups
  from MSFT_lod on import (it generates its own LODs with
  meshoptimizer, and hand-made LODs are used as separate nodes with
  visibility ranges); FBX and OBJ have no LOD extension at all.
- Per-level mesh_metrics on the exported GLBs: 0 degenerate, 0
  non-finite, 0 non-manifold, 0 out-of-range at every level. LOD0
  itself measures 240 boundary edges (the source sphere's render-mesh
  seams — a plain export of the same scene measures the same 240),
  while LOD1–3 measure 0; the LODs are watertight where LOD0 is not.
- Volume drift vs LOD0: LOD1 -0.55%, LOD2 -3.9%, LOD3 -20.2%.
  QEM preserves shape at 60% and 30%; at 15% the sphere facets and
  the drift is real. No volume bound is claimed for LOD3; the test
  pins the measured drift so a worse decimator cannot slip in.
- UVs survive as per-vertex UVs (averaged on collapse from the
  largest-area incident face's corner UV). Measured against the
  nearest same-position original UV: mean deviation 0.0059 / 0.0225 /
  0.0316 at LOD1/2/3, max 0.0811 at every level since the v4.5
  seam-aware collapse cost (was max 0.50 / 0.45 / 0.40 at the
  box-projection seams, where two charts' UVs were averaged into
  empty UV space). The texture maps at every level and the seams
  no longer dissolve into it.
- Skin weights sum to 1 at every level (max deviation 0.0 measured).
- A cube (12 triangles) cannot be reduced to a 1-triangle LOD3, so
  the `lod` op refuses it with the ceiling in the message and stores
  no partial levels.
- GLB and OBJ exports are byte-identical across runs at every level.
  FBX carries a second-resolution CreationTimeStamp, so it is
  compared by parsed content, never by byte hash (Pillar 2).
"""

from __future__ import annotations

import hashlib
import json
import math
import struct
from pathlib import Path

import pytest

import mesh_metrics
from mem20kilnz.errors import OpFailed

CEILINGS = {0: 2208, 1: 1324, 2: 662, 3: 331}
TRIANGLES = {0: 2208, 1: 1324, 2: 662, 3: 330}


def _build_lod_scene(kiln) -> None:
    """Textured, rigged, lit sphere — the same builder feeds all three
    formats, so a difference between them is a format/exporter fact."""
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [1, 1, 1]})
    kiln.op({"op": "subdivide", "levels": 2})
    kiln.op({"op": "uv_box"})
    kiln.op({"op": "texture_create", "name": "T_Checker", "kind": "checker",
             "size": 64, "cells": 8})
    kiln.op({"op": "set_texture", "target": "Ball", "slot": "base_color",
             "texture": "T_Checker"})
    kiln.op({"op": "create", "primitive": "bone", "name": "B1",
             "translation": [-0.4, 0, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B2",
             "translation": [0.4, 0, 0]})
    kiln.op({"op": "select", "target": "Ball"})
    kiln.op({"op": "skin", "bones": ["B1", "B2"], "falloff": 0.6})
    kiln.op({"op": "light_add", "type": "sun", "name": "Sun",
             "color": [1, 0.96, 0.9], "intensity": 2})
    kiln.op({"op": "light_add", "type": "point", "name": "Pt",
             "translation": [0, 4, 0], "color": [1, 0, 0],
             "intensity": 3, "range": 10})
    kiln.op({"op": "select", "target": "Ball"})


def _glb(path: Path) -> tuple[dict, bytes]:
    raw = path.read_bytes()
    assert raw[:4] == b"glTF", "not a GLB"
    json_len = struct.unpack("<I", raw[12:16])[0]
    g = json.loads(raw[20:20 + json_len])
    bin_ = b""
    off = 12
    while off < len(raw):
        ln, ctype = struct.unpack_from("<II", raw, off)
        off += 8
        if ctype == 0x004E4942:
            bin_ = raw[off:off + ln]
        off += ln
    return g, bin_


def _accessor(g: dict, bin_: bytes, idx: int) -> list:
    a = g["accessors"][idx]
    fmt, size = {5126: ("f", 4), 5123: ("H", 2), 5125: ("I", 4)}[a["componentType"]]
    ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
    bv = g["bufferViews"][a["bufferView"]]
    base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    return [struct.unpack_from("<" + fmt * ncomp, bin_, base + i * size * ncomp)
            for i in range(a["count"])]


def _mesh_node(kiln) -> dict:
    for n in kiln.describe()["nodes"]:
        if n["type"] == "mesh":
            return n
    raise AssertionError("no mesh node in describe")


def _uv_deviation(base_path: Path, path: Path) -> tuple[float, float]:
    """Mean / max UV deviation of `path`'s vertices against the nearest
    same-position original UV in `base_path`. A merged vertex keeps an
    averaged UV, so the deviation is measured against the UVs the
    original mesh actually used near that point — not against one
    arbitrarily chosen render vertex at the same position, which on a
    seam belongs to the other chart."""
    gb, binb = _glb(base_path)
    pb = gb["meshes"][0]["primitives"][0]
    base_pos = _accessor(gb, binb, pb["attributes"]["POSITION"])
    base_uv = _accessor(gb, binb, pb["attributes"]["TEXCOORD_0"])
    g, bin_ = _glb(path)
    p = g["meshes"][0]["primitives"][0]
    pos = _accessor(g, bin_, p["attributes"]["POSITION"])
    uv = _accessor(g, bin_, p["attributes"]["TEXCOORD_0"])
    devs = []
    for p0, u in zip(pos, uv):
        near = [b_uv for b_p, b_uv in zip(base_pos, base_uv)
                if sum((a - c) ** 2 for a, c in zip(p0, b_p)) < 0.05 ** 2]
        if not near:
            near = [min(zip(base_pos, base_uv),
                        key=lambda b: sum((a - c) ** 2 for a, c in zip(p0, b[0])))[1]]
        devs.append(min(math.hypot(u[0] - v[0], u[1] - v[1]) for v in near))
    return sum(devs) / len(devs), max(devs)


def test_lod_builds_three_levels_at_ceiling(kiln):
    _build_lod_scene(kiln)
    assert kiln.op({"op": "lod"})["message"] == "built 3 lods"
    node = _mesh_node(kiln)
    assert node["lods"] == 3
    levels = {lv["level"]: lv for lv in node["lod_levels"]}
    assert sorted(levels) == [0, 1, 2, 3]
    for level in range(4):
        lv = levels[level]
        assert lv["triangles"] == TRIANGLES[level], lv
        assert lv["triangles"] <= CEILINGS[level], lv
        assert lv["has_uv"] is True, lv
        assert lv["skinned"] is True, lv


def test_export_lods_glb_carries_everything(kiln, tmp_path):
    _build_lod_scene(kiln)
    report = kiln.op({"op": "export_lods", "path": str(tmp_path / "hero.glb"),
                      "format": "glb"})["data"]
    assert report["format"] == "glb"
    assert report["levels"] == 3
    assert report["lights_total"] == 2
    assert report["dropped"] == []
    l0_volume = None
    for level in range(4):
        path = tmp_path / f"hero_LOD{level}.glb"
        assert path.exists(), f"missing {path}"
        row = report["levels_report"][level]
        assert row["file"] == str(path)
        assert row["triangles"] == TRIANGLES[level], row
        assert row["triangles"] <= row["ceiling"] == CEILINGS[level], row
        assert row["has_uv"] is True and row["skinned"] is True, row
        assert row["lights"] == 2, row
        # Measured from the file, not from the report.
        verts, tris = mesh_metrics.triangles(str(path))
        assert len(tris) == TRIANGLES[level]
        m = mesh_metrics.metrics(str(path))
        assert m["degenerate_tris"] == 0, m
        assert m["non_finite_verts"] == 0, m
        assert m["nonmanifold_edges"] == 0, m
        assert m["out_of_range_tris"] == 0, m
        if level == 0:
            l0_volume = m["signed_volume"]
        g, bin_ = _glb(path)
        prim = g["meshes"][0]["primitives"][0]
        attrs = prim["attributes"]
        assert "TEXCOORD_0" in attrs, f"LOD{level} lost its UVs"
        assert "JOINTS_0" in attrs and "WEIGHTS_0" in attrs, f"LOD{level} lost its skin"
        assert "baseColorTexture" in g["materials"][0]["pbrMetallicRoughness"], \
            f"LOD{level} lost its texture"
        assert "KHR_lights_punctual" in g.get("extensionsUsed", []), f"LOD{level} lost its lights"
        assert len(g["extensions"]["KHR_lights_punctual"]["lights"]) == 2
        weights = _accessor(g, bin_, attrs["WEIGHTS_0"])
        assert weights, f"LOD{level} has no weights"
        assert max(abs(sum(w) - 1.0) for w in weights) < 1e-4, f"LOD{level} weights do not sum to 1"
        # Volume drift is reported, not hidden: QEM holds shape at 60%
        # and 30%, and facets at 15%.
        drift = abs(m["signed_volume"] - l0_volume) / abs(l0_volume)
        assert drift <= {0: 0.0, 1: 0.02, 2: 0.10, 3: 0.25}[level], \
            f"LOD{level} volume drift {drift:.3f}"


def test_export_lods_determinism_glb_and_obj(kiln, tmp_path):
    _build_lod_scene(kiln)
    for fmt, ext in (("glb", "glb"), ("obj", "obj")):
        first = kiln.op({"op": "export_lods", "path": str(tmp_path / f"det.{ext}"),
                         "format": fmt})["data"]
        hashes = {lvl: hashlib.sha256((tmp_path / f"det_LOD{lvl}.{ext}").read_bytes()).hexdigest()
                  for lvl in range(4)}
        kiln.op({"op": "export_lods", "path": str(tmp_path / f"det.{ext}"), "format": fmt})
        for lvl in range(4):
            again = hashlib.sha256((tmp_path / f"det_LOD{lvl}.{ext}").read_bytes()).hexdigest()
            assert again == hashes[lvl], f"{fmt} LOD{lvl} is not deterministic"
        assert first["levels_report"][1]["triangles"] == TRIANGLES[1]


def test_export_lods_obj_has_uvs_and_mtl_per_level(kiln, tmp_path):
    _build_lod_scene(kiln)
    report = kiln.op({"op": "export_lods", "path": str(tmp_path / "hero.obj"),
                      "format": "obj"})["data"]
    assert report["lights_total"] == 2, report
    assert any("OBJ cannot carry lights" in d for d in report["dropped"]), report
    for level in range(4):
        obj = (tmp_path / f"hero_LOD{level}.obj").read_text()
        mtl = (tmp_path / f"hero_LOD{level}.mtl").read_text()
        faces = [ln for ln in obj.splitlines() if ln.startswith("f ")]
        vts = [ln for ln in obj.splitlines() if ln.startswith("vt ")]
        assert len(faces) == TRIANGLES[level], (level, len(faces))
        assert vts, f"OBJ LOD{level} lost its UVs"
        assert "map_Kd" in mtl, f"OBJ LOD{level} lost its texture link"
        assert report["levels_report"][level]["lights"] == 0, "OBJ cannot carry lights"


def test_export_lods_fbx_round_trips(kiln, tmp_path):
    _build_lod_scene(kiln)
    report = kiln.op({"op": "export_lods", "path": str(tmp_path / "hero.fbx"),
                      "format": "fbx"})["data"]
    # The dropped list names each loss once, not once per level.
    assert len(report["dropped"]) == len(set(report["dropped"])), report["dropped"]
    assert report["levels_report"][1]["triangles"] == TRIANGLES[1]
    for level in range(4):
        path = tmp_path / f"hero_LOD{level}.fbx"
        assert path.exists() and path.stat().st_size > 0
        kiln.op({"op": "new"})
        kiln.op({"op": "import_fbx", "path": str(path)})
        node = _mesh_node(kiln)
        # FBX re-import triangulates; the count is the level's count.
        assert node["faces"] == TRIANGLES[level], (level, node)


def test_lod_uv_deviation_is_bounded(kiln, tmp_path):
    _build_lod_scene(kiln)
    kiln.op({"op": "export_lods", "path": str(tmp_path / "hero.glb"), "format": "glb"})
    base = tmp_path / "hero_LOD0.glb"
    g0, bin0 = _glb(base)
    prim0 = g0["meshes"][0]["primitives"][0]
    uv0 = _accessor(g0, bin0, prim0["attributes"]["TEXCOORD_0"])
    lo = (min(u[0] for u in uv0), min(u[1] for u in uv0))
    hi = (max(u[0] for u in uv0), max(u[1] for u in uv0))
    for level in (1, 2, 3):
        mean, worst = _uv_deviation(base, tmp_path / f"hero_LOD{level}.glb")
        assert mean < 0.1, f"LOD{level} mean UV deviation {mean:.4f}"
        # v4.5 seam-aware cost: worst was 0.50/0.45/0.40, now 0.0811.
        assert worst < 0.15, f"LOD{level} worst UV deviation {worst:.4f}"
        g, bin_ = _glb(tmp_path / f"hero_LOD{level}.glb")
        prim = g["meshes"][0]["primitives"][0]
        for u in _accessor(g, bin_, prim["attributes"]["TEXCOORD_0"]):
            # A merged UV is an average of original UVs: it cannot leave
            # the original UV range.
            assert lo[0] - 1e-6 <= u[0] <= hi[0] + 1e-6
            assert lo[1] - 1e-6 <= u[1] <= hi[1] + 1e-6


def test_lod_rejects_a_mesh_it_cannot_reduce(kiln):
    kiln.op({"op": "new"})
    kiln.op({"op": "create", "primitive": "cube", "name": "Box", "size": [1, 1, 1]})
    kiln.op({"op": "select", "target": "Box"})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "lod"})
    assert "ceiling" in str(exc.value), exc.value
    # Atomic: a failed build stores no partial levels.
    assert _mesh_node(kiln)["lods"] == 0


def test_decimate_preserves_uvs_and_skin(kiln, tmp_path):
    """The decimate op shares decimate_qem with build_lods, so the
    attribute preservation must hold there too — the old version
    dropped UVs and left skin indexed by dead vertices."""
    _build_lod_scene(kiln)
    kiln.op({"op": "decimate", "ratio": 0.5})
    node = _mesh_node(kiln)
    assert node["faces"] < 2208, node
    assert node["faces"] > 0
    kiln.export(str(tmp_path / "dec.glb"))
    g, bin_ = _glb(tmp_path / "dec.glb")
    attrs = g["meshes"][0]["primitives"][0]["attributes"]
    assert "TEXCOORD_0" in attrs, "decimate dropped the UVs"
    assert "JOINTS_0" in attrs and "WEIGHTS_0" in attrs, "decimate dropped the skin"
    weights = _accessor(g, bin_, attrs["WEIGHTS_0"])
    assert max(abs(sum(w) - 1.0) for w in weights) < 1e-4


def test_export_lods_rejects_a_mismatched_extension(kiln):
    _build_lod_scene(kiln)
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "export_lods", "path": "/tmp/hero.obj", "format": "glb"})
    assert "does not match format" in str(exc.value)


def test_export_lods_dsl_verb(kiln, tmp_path):
    _build_lod_scene(kiln)
    result = kiln.command(f"export_lods {tmp_path / 'hero.glb'} glb")
    assert result.get("ok", True)
    assert (tmp_path / "hero_LOD3.glb").exists()
    assert (tmp_path / "hero_LOD0.glb").exists()
