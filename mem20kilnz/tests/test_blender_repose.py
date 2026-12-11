"""Blender 5.2 re-pose check (v4.0 P4) — the last open item from Pillar 3.

A skinned mesh is exported to GLB, re-imported into Blender, and posed
there: rotating one bone must move the mesh it drives, and releasing the
pose must return the mesh to its rest shape. This is the check the Dec 8
export test never ran — it proved the GLB opens in Blender, not that a
Blender pose drives the mesh. Two cases: a two-bone sphere, and a full
19-bone biped rig skinned to a body box, posed at the upper arm.

Skipped when the Blender binary is not on this host; a skip is honest
here (Blender is an external verifier, not the engine under test).
"""

import json
import os
import subprocess

import pytest

BLENDER = os.path.expanduser(
    "~/workspace/.tmp-blender-test/blender-5.2.0-linux-x64/blender")

REPOSE_SCRIPT = '''
import bpy
import json
import math
import sys

glb_path = sys.argv[sys.argv.index("--") + 1]
out_path = sys.argv[sys.argv.index("--") + 2]
pose_bone = sys.argv[sys.argv.index("--") + 3]

bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=glb_path)

arm = next((o for o in bpy.data.objects if o.type == "ARMATURE"), None)
# The largest mesh: the import can carry small extra objects.
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
mesh = max(meshes, key=lambda o: len(o.data.vertices)) if meshes else None
assert arm is not None, "no armature in imported GLB"
assert mesh is not None, "no mesh in imported GLB"
bones = [b.name for b in arm.data.bones]
assert pose_bone in bones, "bone %s missing: %s" % (pose_bone, bones)
mods = [m.type for m in mesh.modifiers]
assert "ARMATURE" in mods, "no Armature modifier: %s" % mods


def deformed_positions():
    dg = bpy.context.evaluated_depsgraph_get()
    ev = mesh.evaluated_get(dg)
    m = ev.to_mesh()
    pos = [(v.co.x, v.co.y, v.co.z) for v in m.vertices]
    ev.to_mesh_clear()
    return pos


rest = deformed_positions()
# Pose the bone 45 degrees about Z: the mesh it drives must follow.
pb = arm.pose.bones[pose_bone]
pb.rotation_mode = "XYZ"
pb.rotation_euler = (0.0, 0.0, math.radians(45))
bpy.context.view_layer.update()
posed = deformed_positions()
disp = [math.dist(a, b) for a, b in zip(rest, posed)]
# Release the pose: the mesh must return to its rest shape.
pb.rotation_euler = (0.0, 0.0, 0.0)
bpy.context.view_layer.update()
back = deformed_positions()
back_disp = [math.dist(a, b) for a, b in zip(rest, back)]

result = {
    "bones": bones,
    "modifiers": mods,
    "verts": len(rest),
    "max_displacement": max(disp),
    "moved_verts": sum(1 for d in disp if d > 0.01),
    "max_return_error": max(back_disp),
}
with open(out_path, "w") as f:
    json.dump(result, f)
'''


def _run_repose(tmp_path, glb, pose_bone):
    script = tmp_path / "repose.py"
    script.write_text(REPOSE_SCRIPT)
    out = tmp_path / "repose.json"
    run = subprocess.run(
        [BLENDER, "-b", "--python", str(script), "--",
         str(glb), str(out), pose_bone],
        capture_output=True, text=True, timeout=300)
    assert run.returncode == 0, run.stdout[-2000:] + run.stderr[-2000:]
    return json.loads(out.read_text())


def _require_blender():
    if not os.path.exists(BLENDER):
        pytest.skip("Blender 5.2.0 not on this host: %s" % BLENDER)


def test_blender_repose_drives_skinned_mesh(kiln, tmp_path):
    _require_blender()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball", "size": [1, 1, 1]})
    kiln.op({"op": "subdivide", "levels": 2})
    kiln.op({"op": "create", "primitive": "bone", "name": "B1",
             "translation": [-0.4, 0, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B2",
             "translation": [0.4, 0, 0]})
    kiln.op({"op": "select", "target": "Ball"})
    kiln.op({"op": "skin", "bones": ["B1", "B2"], "falloff": 0.6})
    glb = tmp_path / "skinned.glb"
    kiln.export(str(glb))
    result = _run_repose(tmp_path, glb, "B2")
    assert set(result["bones"]) >= {"B1", "B2"}
    assert "ARMATURE" in result["modifiers"]
    # The subdivided sphere, however Blender's importer splits its verts.
    assert result["verts"] > 1000
    # The pose moved the mesh: a third or more of the sphere follows B2.
    assert result["max_displacement"] > 0.05
    assert result["moved_verts"] > result["verts"] // 3
    # Releasing the pose returns the mesh to rest.
    assert result["max_return_error"] < 1e-4


def test_blender_repose_full_biped(kiln, tmp_path):
    """The Pillar 3 leftover as written: a full biped re-pose in Blender."""
    _require_blender()
    kiln.op({"op": "create", "primitive": "cube", "name": "Body",
             "size": [0.6, 1.8, 0.4], "translation": [0, 0.9, 0]})
    kiln.op({"op": "subdivide", "levels": 3})
    kiln.op({"op": "rig", "kind": "biped"})
    bones = [n["name"] for n in kiln.describe()["nodes"] if n["type"] == "bone"]
    assert len(bones) == 19
    kiln.op({"op": "select", "target": "Body"})
    kiln.op({"op": "skin", "bones": bones, "falloff": 0.6})
    glb = tmp_path / "biped.glb"
    kiln.export(str(glb))
    result = _run_repose(tmp_path, glb, "UpperArm.L")
    assert set(result["bones"]) >= set(bones)
    assert "ARMATURE" in result["modifiers"]
    assert result["max_displacement"] > 0.05
    assert result["moved_verts"] > 0
    assert result["max_return_error"] < 1e-4
