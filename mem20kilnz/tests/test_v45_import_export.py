"""Kilnz v4.5 slice 3 — import/export fixes.

Four measured items from Jesse's v4.5 list:

1. FBX centimetre units: import converts by the file's declared
   UnitScaleFactor (cm per unit). Blender files declare 1.0 and
   arrive in metres; kiln files declare 100 (metres) and round-trip
   unchanged. The conversion is stated in the import result.
2. FBX animation keys: import_fbx imports aiAnimation clips
   (position/rotation/scale node channels) through the same core
   as mocap_import, measured against a Blender-written animated
   FBX and a kiln-written round-trip.
3. Exporters export the evaluated modifier stack (GLB/FBX/OBJ and
   LOD files), applied modifiers named in the result, base mesh in
   the scene unchanged.
4. Shape keys ride through LOD decimation: LOD GLB files contain
   morph targets whose deltas decimated with the same QEM collapse
   mapping, weights apply, bounds stay sane.
"""

from __future__ import annotations

import json
import os
import struct
import subprocess

import pytest

BLENDER = os.path.expanduser(
    "~/workspace/.tmp-blender-test/blender-5.2.0-linux-x64/blender")

needs_blender = pytest.mark.skipif(
    not os.path.exists(BLENDER), reason="Blender binary not on this host")


def _saved_scene(kiln, tmp_path, name="scene.json"):
    kiln.save(str(tmp_path / name))
    return json.loads((tmp_path / name).read_text())


def _node(scene, name):
    return next(n for n in scene["nodes"] if n["name"] == name)


def _glb_json(path):
    data = open(path, "rb").read()
    assert data[:4] == b"glTF"
    length = struct.unpack("<I", data[12:16])[0]
    return json.loads(data[20:20 + length])


def _glb_accessor_max(path, accessor_index):
    """Read a VEC3 float accessor's declared max from a GLB."""
    gltf = _glb_json(path)
    return gltf["accessors"][accessor_index]["max"]


# ---------------------------------------------------------------- units

def test_kiln_fbx_roundtrip_units_unchanged(kiln, tmp_path):
    """Kiln-written FBX declares metres and re-imports identical."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "size": [2, 2, 2]})
    kiln.op({"op": "translate", "target": "Box", "delta": [1, 3, -2]})
    path = str(tmp_path / "box.fbx")
    kiln.op({"op": "export_fbx", "path": path})

    kiln.op({"op": "new"})
    data = kiln.op({"op": "import_fbx", "path": path})["data"]
    assert data["unit_scale_factor"] == pytest.approx(100.0)
    assert data["metres_per_unit"] == pytest.approx(1.0)
    scene = _saved_scene(kiln, tmp_path)
    box = _node(scene, "Box")
    assert box["translation"] == pytest.approx([1.0, 3.0, -2.0], abs=1e-4)
    xs = [p[0] for p in scene["meshes"][0]["positions"]]
    assert min(xs) == pytest.approx(-1.0, abs=1e-4)
    assert max(xs) == pytest.approx(1.0, abs=1e-4)


@needs_blender
def test_blender_fbx_animation_imports_in_metres(kiln, tmp_path):
    """Blender animated FBX: clip imports, keys in metres.

    The cube is keyed at frame 1 (location (0,0,0), rotation 0,
    scale 1) and frame 25 (location (2,0,0), rotation z 90 deg,
    scale (1,2,1)) at 24 fps. Blender samples every frame and
    writes centimetres; kiln must land the clip with position keys
    in metres and rotation/scale keys carried.
    """
    script = tmp_path / "make_anim.py"
    script.write_text(
        "import bpy\n"
        "bpy.ops.wm.read_factory_settings(use_empty=True)\n"
        "bpy.ops.mesh.primitive_cube_add(size=2.0, location=(0, 0, 0))\n"
        "obj = bpy.context.active_object\n"
        "obj.name = 'Mover'\n"
        "bpy.context.scene.frame_set(1)\n"
        "obj.keyframe_insert('location')\n"
        "obj.keyframe_insert('rotation_euler')\n"
        "obj.keyframe_insert('scale')\n"
        "bpy.context.scene.frame_set(25)\n"
        "obj.location = (2.0, 0.0, 0.0)\n"
        "obj.rotation_euler = (0.0, 0.0, 1.5707963)\n"
        "obj.scale = (1.0, 2.0, 1.0)\n"
        "obj.keyframe_insert('location')\n"
        "obj.keyframe_insert('rotation_euler')\n"
        "obj.keyframe_insert('scale')\n"
        "bpy.ops.export_scene.fbx(filepath=%r)\n"
        % str(tmp_path / "mover.fbx"))
    subprocess.run([BLENDER, "-b", "--python", str(script)],
                   check=True, capture_output=True, timeout=300)

    data = kiln.op({"op": "import_fbx",
                    "path": str(tmp_path / "mover.fbx")})["data"]
    assert data["unit_scale_factor"] == pytest.approx(1.0)
    assert data["metres_per_unit"] == pytest.approx(0.01)
    assert data["clips"] == 1
    assert data["tracks"] == 3
    assert data["keys"] >= 3 * 25

    scene = _saved_scene(kiln, tmp_path)
    assert len(scene["clips"]) == 1
    clip = scene["clips"][0]
    assert clip["fps"] == pytest.approx(24.0)
    # Scene JSON stores channel as its enum: 0 location,
    # 1 rotation, 2 scale.
    by_channel = {t["channel"]: t for t in clip["tracks"]}
    assert set(by_channel) == {0, 1, 2}

    loc = by_channel[0]["keys"]
    assert loc[0]["frame"] == 1
    assert loc[0]["value"] == pytest.approx([0.0, 0.0, 0.0], abs=1e-3)
    assert loc[-1]["frame"] == 25
    # x travels 0 -> 2 m (not 0 -> 200 cm).
    assert loc[-1]["value"][0] == pytest.approx(2.0, abs=1e-3)

    rot = by_channel[1]["keys"]
    # Blender bakes its Z-up -> Y-up conversion into the keys: the
    # track starts at -90 deg about x, and the 90 deg z rotation
    # lands as the equivalent euler [-90, ~90, ~-18.4] (measured).
    assert rot[0]["value"] == pytest.approx([-90.0, 0.0, 0.0], abs=1e-2)
    assert rot[-1]["value"][0] == pytest.approx(-90.0, abs=1.0)
    assert rot[-1]["value"][1] == pytest.approx(90.0, abs=1.0)

    scale = by_channel[2]["keys"]
    assert scale[0]["value"] == pytest.approx([100.0, 100.0, 100.0],
                                              rel=1e-3)
    assert max(scale[-1]["value"]) == pytest.approx(200.0, rel=1e-3)


def test_kiln_fbx_animation_roundtrip(kiln, tmp_path):
    """A kiln clip survives FBX export -> import with its keys."""
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "size": [2, 2, 2]})
    kiln.op({"op": "clip_create", "name": "slide", "fps": 24})
    kiln.op({"op": "key", "target": "Box", "frame": 1,
             "translation": [0, 0, 0]})
    kiln.op({"op": "key", "target": "Box", "frame": 25,
             "translation": [2, 0, 0]})
    path = str(tmp_path / "slide.fbx")
    kiln.op({"op": "export_fbx", "path": path})

    kiln.op({"op": "new"})
    data = kiln.op({"op": "import_fbx", "path": path})["data"]
    assert data["clips"] >= 1
    scene = _saved_scene(kiln, tmp_path)
    loc_tracks = [t for c in scene["clips"] for t in c["tracks"]
                  if t["channel"] == 0 and len(t["keys"]) >= 2]
    assert loc_tracks, scene["clips"]
    xs = [k["value"][0] for k in loc_tracks[0]["keys"]]
    assert min(xs) == pytest.approx(0.0, abs=1e-3)
    assert max(xs) == pytest.approx(2.0, abs=1e-3)


# ------------------------------------------------- evaluated modifiers

def _array_box(kiln):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "size": [2, 2, 2]})
    kiln.op({"op": "modifier_add", "target": "Box", "type": "array",
             "count": 3, "offset": [2, 0, 0]})


def _base_unchanged(kiln, tmp_path):
    scene = _saved_scene(kiln, tmp_path, "after.json")
    mesh = scene["meshes"][0]
    assert len(mesh["positions"]) == 8
    assert len(mesh.get("modifiers", [])) == 1


def test_glb_export_evaluates_array(kiln, tmp_path):
    _array_box(kiln)
    path = str(tmp_path / "array.glb")
    result = kiln.export(path)
    assert any("array" in a for a in result["applied_modifiers"]), result
    gltf = _glb_json(path)
    prim = gltf["meshes"][0]["primitives"][0]
    pos = gltf["accessors"][prim["attributes"]["POSITION"]]
    # 3 copies of the 2 m cube at x offsets 0/2/4: bounds -1..5.
    assert pos["min"][0] == pytest.approx(-1.0, abs=1e-4)
    assert pos["max"][0] == pytest.approx(5.0, abs=1e-4)
    assert pos["count"] >= 24
    _base_unchanged(kiln, tmp_path)


def test_obj_export_evaluates_array(kiln, tmp_path):
    _array_box(kiln)
    path = str(tmp_path / "array.obj")
    data = kiln.op({"op": "export_obj", "path": path})["data"]
    assert any("array" in a for a in data["applied_modifiers"]), data
    verts = [line.split()[1:] for line in open(path)
             if line.startswith("v ")]
    xs = [float(v[0]) for v in verts]
    assert len(verts) >= 24
    assert min(xs) == pytest.approx(-1.0, abs=1e-4)
    assert max(xs) == pytest.approx(5.0, abs=1e-4)
    _base_unchanged(kiln, tmp_path)


def test_fbx_export_evaluates_array(kiln, tmp_path):
    _array_box(kiln)
    path = str(tmp_path / "array.fbx")
    data = kiln.op({"op": "export_fbx", "path": path})["data"]
    assert any("array" in a for a in data["applied_modifiers"]), data
    kiln.op({"op": "new"})
    kiln.op({"op": "import_fbx", "path": path})
    scene = _saved_scene(kiln, tmp_path)
    xs = []
    for mesh in scene["meshes"]:
        xs += [p[0] for p in mesh["positions"]]
    # Evaluated geometry is in the file (node at origin, verts span
    # the array), not the 8-vert base cube.
    assert max(xs) - min(xs) == pytest.approx(6.0, abs=1e-3)


def test_export_without_modifiers_reports_none(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "cube", "name": "Box",
             "size": [2, 2, 2]})
    result = kiln.export(str(tmp_path / "plain.glb"))
    assert result["applied_modifiers"] == []
    assert result["dropped"] == []


def test_lod_export_evaluates_modifiers(kiln, tmp_path):
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    kiln.op({"op": "subdivide", "levels": 2})
    kiln.op({"op": "modifier_add", "target": "Ball", "type": "array",
             "count": 2, "offset": [3, 0, 0]})
    data = kiln.op({"op": "export_lods",
                    "path": str(tmp_path / "ball.glb"),
                    "levels": 2})["data"]
    assert any("array" in a for a in data["applied_modifiers"]), data
    gltf = _glb_json(str(tmp_path / "ball_LOD0.glb"))
    prim = gltf["meshes"][0]["primitives"][0]
    pos = gltf["accessors"][prim["attributes"]["POSITION"]]
    assert pos["max"][0] > 3.0  # second copy present at LOD0
    # Base scene restored whole: stack still there, base verts only.
    scene = _saved_scene(kiln, tmp_path, "after.json")
    assert len(scene["meshes"][0].get("modifiers", [])) == 1


# ------------------------------------------------------- shape key LODs

def test_shape_keys_carry_to_lod_files(kiln, tmp_path):
    """Morph targets decimate with the mesh into every LOD file."""
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    kiln.op({"op": "subdivide", "levels": 2})
    # Inject a shape key through scene JSON: +x bulge proportional
    # to x, so the delta field is smooth and bounds are predictable.
    scene = _saved_scene(kiln, tmp_path, "inject.json")
    mesh = scene["meshes"][0]
    delta = [[0.5 * p[0], 0.0, 0.0] for p in mesh["positions"]]
    mesh["shapes"] = [{"name": "bulge", "value": 0.0, "delta": delta}]
    (tmp_path / "inject.json").write_text(json.dumps(scene))
    kiln.op({"op": "new"})
    kiln.open(str(tmp_path / "inject.json"))

    data = kiln.op({"op": "export_lods",
                    "path": str(tmp_path / "ball.glb"),
                    "levels": 3})["data"]
    for level in data["levels_report"]:
        assert level["morph_targets"] == 1, level

    for level in range(4):
        path = str(tmp_path / f"ball_LOD{level}.glb")
        gltf = _glb_json(path)
        mesh_json = gltf["meshes"][0]
        prim = mesh_json["primitives"][0]
        assert len(prim.get("targets", [])) == 1, (level, prim)
        assert mesh_json["extras"]["targetNames"] == ["bulge"]
        assert mesh_json["weights"] == pytest.approx([0.0])
        pos = gltf["accessors"][prim["attributes"]["POSITION"]]
        morph = gltf["accessors"][prim["targets"][0]["POSITION"]]
        # Morph vertex count matches the level's vertex count, and
        # the bulge delta stays within the authored 0.5 * |x| bound.
        assert morph["count"] == pos["count"]
        assert morph["max"][0] <= 0.5 * pos["max"][0] + 1e-4
        assert morph["max"][0] > 0.2  # delta survived decimation
        assert morph["min"][0] >= -0.5 * abs(pos["min"][0]) - 1e-4

    # Reimport LOD2: the shape key is back in the scene.
    kiln.op({"op": "new"})
    kiln.op({"op": "import", "path": str(tmp_path / "ball_LOD2.glb")})
    scene = _saved_scene(kiln, tmp_path, "reimport.json")
    shapes = scene["meshes"][0].get("shapes", [])
    assert [s["name"] for s in shapes] == ["bulge"]
    assert len(shapes[0]["delta"]) == len(scene["meshes"][0]["positions"])
