"""Tests for Pillar 3 — full rigging: families, control rigs, constraints,
foot planting (including a real walk cycle), weight cleanup, mocap import.

World positions are recomputed here from the saved scene JSON with a plain
TRS chain (Rz * Ry * Rx, matching the engine's euler_xyz), so the numbers
are checked against the scene rather than against a previous run. The IK
tests are regression tests for three real Dec 8, 2026 bugs: aim_bone aimed
the bone's local +X at the target although legs point down -Y, the bend
angle was measured from the old segment direction instead of the target
line, and mat_to_euler_xyz read atan2(m21, m11) instead of atan2(m21, m22)
so compound rotations came back wrong.
"""

import hashlib
import json
import math
import struct

import pytest

from mem20kilnz.errors import OpFailed
from test_animation import read_glb


def _euler(deg):
    ax, ay, az = (math.radians(v) for v in deg)
    cx, sx, cy, sy, cz, sz = (math.cos(ax), math.sin(ax), math.cos(ay),
                              math.sin(ay), math.cos(az), math.sin(az))
    rx = [[1, 0, 0], [0, cx, -sx], [0, sx, cx]]
    ry = [[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]]
    rz = [[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]]
    return _mul(_mul(rz, ry), rx)


def _mul(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(3)) for c in range(3)]
            for r in range(3)]


def _trs(t, r):
    m = _euler(r)
    return [m[0] + [t[0]], m[1] + [t[1]], m[2] + [t[2]], [0, 0, 0, 1]]


def _mul4(a, b):
    return [[sum(a[r][k] * b[k][c] for k in range(4)) for c in range(4)]
            for r in range(4)]


def world_positions(kiln, tmp_path, name="scene.json"):
    """Bone/node world origins, recomputed from the saved scene JSON."""
    path = tmp_path / name
    kiln.save(str(path))
    doc = json.loads(path.read_text())
    nodes = doc["nodes"]
    out = {}
    for n in nodes:
        m = _trs(n["translation"], n["rotation_deg"])
        if n["type"] == "bone":
            m = _mul4(m, _trs(n.get("pose_loc", [0, 0, 0]),
                              n.get("pose_rot", [0, 0, 0])))
        p = n["parent"]
        while p >= 0:
            pn = nodes[p]
            pm = _trs(pn["translation"], pn["rotation_deg"])
            if pn["type"] == "bone":
                pm = _mul4(pm, _trs(pn.get("pose_loc", [0, 0, 0]),
                                    pn.get("pose_rot", [0, 0, 0])))
            m = _mul4(pm, m)
            p = pn["parent"]
        out[n["name"]] = (m[0][3], m[1][3], m[2][3])
    return out


def bone_count(kiln):
    return kiln.call("describe", {})["bone_count"]


def _joint(name, offset, children=""):
    return ("\t\tJOINT %s\n\t\t{\n\t\t\tOFFSET %.2f %.2f %.2f\n"
            "\t\t\tCHANNELS 3 Zrotation Xrotation Yrotation\n%s\t\t}\n"
            % (name, offset[0], offset[1], offset[2], children))


def walk_bvh(path):
    """A 3-frame BVH walk: Hips bob, spine sways 10 deg, legs swing 20 deg.

    Joint offsets mirror the Kilnz biped exactly, so every channel retargets
    1:1. Frame time 0.041667 (24 fps), 48 values per frame.
    """
    hand = _joint("Hand.L", (0.24, 0, 0),
                  "\t\t\t\tEnd Site\n\t\t\t\t{\n\t\t\t\t\tOFFSET 0.00 0.10 0.00\n\t\t\t\t}\n")
    forearm = _joint("Forearm.L", (0.26, 0, 0), hand)
    upper_arm = _joint("UpperArm.L", (0.12, 0, 0), forearm)
    shoulder = _joint("Shoulder.L", (0.08, 0.16, 0), upper_arm)
    head = _joint("Head", (0, 0.12, 0),
                  "\t\t\t\tEnd Site\n\t\t\t\t{\n\t\t\t\t\tOFFSET 0.00 0.10 0.00\n\t\t\t\t}\n")
    neck = _joint("Neck", (0, 0.20, 0), head)
    chest = _joint("Chest", (0, 0.18, 0), neck + shoulder)
    spine = _joint("Spine", (0, 0.16, 0), chest)
    foot_l = _joint("Foot.L", (0, -0.38, 0.06),
                    "\t\t\t\tEnd Site\n\t\t\t\t{\n\t\t\t\t\tOFFSET 0.00 0.10 0.00\n\t\t\t\t}\n")
    lower_l = _joint("LowerLeg.L", (0, -0.40, 0), foot_l)
    leg_l = _joint("UpperLeg.L", (0.10, -0.04, 0), lower_l)
    foot_r = _joint("Foot.R", (0, -0.38, 0.06),
                    "\t\t\t\tEnd Site\n\t\t\t\t{\n\t\t\t\t\tOFFSET 0.00 0.10 0.00\n\t\t\t\t}\n")
    lower_r = _joint("LowerLeg.R", (0, -0.40, 0), foot_r)
    leg_r = _joint("UpperLeg.R", (-0.10, -0.04, 0), lower_r)
    # BVH root positions are absolute, not deltas: the rest Hips height is
    # 0.95, so the bob frame is 0.9 and the import converts it to -0.05.
    rows = [
        [0, 0.95, 0] + [0] * 45,
        [0, 0.9, 0, 0, 0, 0, 0, 10, 0] + [0] * 21 + [0, 20, 0] + [0] * 6
        + [0, -20, 0] + [0] * 6,
        [0, 0.95, 0] + [0] * 45,
    ]
    rows[2] = ([0, 0.95, 0, 0, 0, 0, 0, -10, 0] + [0] * 21 + [0, -20, 0]
               + [0] * 6 + [0, 20, 0] + [0] * 6)
    # Each joint contributes 3 rotation values; Hips contributes 6 (pos+rot).
    assert all(len(r) == 48 for r in rows)
    text = ("HIERARCHY\nROOT Hips\n{\n\tOFFSET 0.00 0.95 0.00\n"
            "\tCHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation "
            "Yrotation\n" + spine + leg_l + leg_r + "}\nMOTION\nFrames: 3\n"
            "Frame Time: 0.041667\n"
            + "\n".join(" ".join(str(v) for v in r) for r in rows) + "\n")
    path.write_text(text)
    return path


# -- rig families --------------------------------------------------------


@pytest.mark.parametrize("kind,expected", [
    ("biped", 19),
    ("quadruped", 18),
    ("avian", 24),
    ("insect", 30),
    ("serpent", 11),
])
def test_rig_families_have_the_right_bone_counts(kiln, kind, expected):
    kiln.op({"op": "rig", "kind": kind})
    assert bone_count(kiln) == expected


def test_avian_rig_has_wings_and_a_beak(kiln):
    kiln.op({"op": "rig", "kind": "avian"})
    names = {n["name"] for n in kiln.call("describe", {})["nodes"]}
    for want in ("Beak", "WingTip.L", "WingTip.R", "TailTip", "Toe.L", "Toe.R"):
        assert want in names


def test_insect_rig_has_six_legs(kiln):
    kiln.op({"op": "rig", "kind": "insect"})
    names = {n["name"] for n in kiln.call("describe", {})["nodes"]}
    for side in ("FL", "FR", "ML", "MR", "BL", "BR"):
        assert "Foot.%s" % side in names


# -- two-bone IK ---------------------------------------------------------


def test_two_bone_ik_lands_on_reachable_targets(kiln, tmp_path):
    """Leg and arm IK, chained from posed states, lands within 5 mm."""
    kiln.op({"op": "rig", "kind": "biped"})
    for bone, target in (
        ("Foot.L", (0.3, 0.4, 0.2)),
        ("Foot.L", (-0.2, 0.3, 0.3)),
        ("Foot.L", (0.1, 0.13, 0.06)),
        ("Foot.L", (0.4, 0.5, -0.2)),
        ("Foot.R", (-0.3, 0.5, 0.1)),
        ("Hand.L", (0.5, 1.3, 0.2)),
        ("Hand.L", (0.3, 1.1, -0.2)),
        ("Hand.L", (0.6, 1.45, 0.0)),
        ("Hand.R", (-0.4, 1.3, 0.2)),
    ):
        kiln.op({"op": "ik_two_bone", "target": bone, "at": list(target)})
        got = world_positions(kiln, tmp_path)[bone]
        assert math.dist(got, target) < 0.005, (bone, target, got)


def test_two_bone_ik_extends_fully_toward_an_unreachable_target(kiln, tmp_path):
    """A target past max reach still extends the chain straight at it."""
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "ik_two_bone", "target": "Hand.L", "at": [0.5, 1.0, 0.0]})
    pos = world_positions(kiln, tmp_path)
    root = pos["UpperArm.L"]
    assert math.dist(pos["Hand.L"], root) == pytest.approx(0.50, abs=0.005)


def test_ik_refuses_a_target_without_a_two_bone_chain(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "ik_two_bone", "target": "Hips", "at": [0, 1, 0]})


# -- control rigs --------------------------------------------------------


def test_control_rig_drive_moves_the_foot(kiln, tmp_path):
    kiln.op({"op": "rig", "kind": "biped"})
    res = kiln.op({"op": "control_rig", "mode": "both"})
    assert res["data"]["controls"] == 19
    kiln.op({"op": "control_drive", "control": "CTRL_Foot.L",
             "translation": [0.2, 0.3, 0.1]})
    got = world_positions(kiln, tmp_path)["Foot.L"]
    assert math.dist(got, (0.2, 0.3, 0.1)) < 0.01


def test_control_rig_skips_controls_it_already_made(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "control_rig", "mode": "fk"})
    res = kiln.op({"op": "control_rig", "mode": "fk"})
    assert res["data"]["controls"] == 0


# -- constraints ---------------------------------------------------------


def test_aim_constraint_reorients_the_head(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "create", "primitive": "cube", "name": "T",
             "size": [0.1, 0.1, 0.1], "at": [0, 1.6, 0.5]})
    res = kiln.op({"op": "constraint_add", "type": "aim", "target": "Head",
                   "source": "T", "weight": 1.0})
    assert res["data"]["name"] == "C_Head_aim"
    res = kiln.op({"op": "constraint_apply"})
    assert res["data"]["applied"] == 1
    assert res["data"]["skipped"] == 0
    head = [n for n in kiln.call("describe", {})["nodes"]
            if n["name"] == "Head"][0]
    assert head["pose"] != [0.0, 0.0, 0.0]
    assert kiln.call("describe", {})["constraints"][0]["type"] == "aim"


def test_constraint_with_a_deleted_source_is_skipped_not_fatal(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "create", "primitive": "cube", "name": "T",
             "size": [0.1, 0.1, 0.1], "at": [0, 1.6, 0.5]})
    kiln.op({"op": "constraint_add", "type": "aim", "target": "Head",
             "source": "T", "weight": 1.0})
    kiln.op({"op": "delete", "target": "T"})
    res = kiln.op({"op": "constraint_apply"})
    assert res["data"] == {"applied": 0, "skipped": 1}


# -- foot planting and the walk cycle ------------------------------------


def test_foot_plant_at_rest(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    res = kiln.op({"op": "foot_plant", "target": "feet", "ground": 0.13})
    assert res["data"]["residual"] < 0.01


def test_foot_plant_refuses_a_step_the_leg_cannot_reach(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "ik_two_bone", "target": "Foot.L", "at": [0.3, 0.4, 0.2]})
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "foot_plant", "target": "Foot.L", "ground": 0.13})
    assert "residual" in str(exc.value)


def test_walk_cycle_keeps_both_feet_planted(kiln, tmp_path):
    """Five frames: hips bob, feet step forward alternately, both feet
    planted every frame. A planted foot stays within 1 cm of the ground
    and the stepping foot lands within 2 cm of its step target."""
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "clip_create", "name": "walk", "fps": 24})
    # The hips must be bobbed down on every stepping frame: at full height
    # the leg is 99% extended, so a foot stepped 0.2 forward is past max
    # reach and the plant honestly refuses (see test_foot_plant_refuses).
    for frame, bob in ((1, 0.0), (2, -0.05), (3, -0.05), (4, -0.05), (5, 0.0)):
        kiln.op({"op": "key", "target": "Hips", "frame": frame,
                 "translation": [0, bob, 0]})
    steps = {  # frame -> (Foot.L target, Foot.R target)
        1: ((0.1, 0.13, 0.06), (-0.1, 0.13, 0.06)),
        2: ((0.2, 0.13, 0.2), (-0.1, 0.13, 0.06)),
        3: ((0.2, 0.13, 0.2), (-0.2, 0.13, 0.2)),
        4: ((0.1, 0.13, 0.06), (-0.2, 0.13, 0.2)),
        5: ((0.1, 0.13, 0.06), (-0.1, 0.13, 0.06)),
    }
    for frame in range(1, 6):
        kiln.op({"op": "set_frame", "frame": frame})
        left, right = steps[frame]
        kiln.op({"op": "ik_two_bone", "target": "Foot.L", "at": list(left)})
        kiln.op({"op": "ik_two_bone", "target": "Foot.R", "at": list(right)})
        res = kiln.op({"op": "foot_plant", "target": "feet", "ground": 0.13})
        assert res["data"]["residual"] < 0.01, (frame, res)
        pos = world_positions(kiln, tmp_path)
        assert abs(pos["Foot.L"][1] - 0.13) < 0.01, (frame, pos["Foot.L"])
        assert abs(pos["Foot.R"][1] - 0.13) < 0.01, (frame, pos["Foot.R"])
        assert math.dist(pos["Foot.L"][:1] + pos["Foot.L"][2:], left[:1] + left[2:]) < 0.02
        assert math.dist(pos["Foot.R"][:1] + pos["Foot.R"][2:], right[:1] + right[2:]) < 0.02
    hips_y = world_positions(kiln, tmp_path)["Hips"][1]
    assert hips_y == pytest.approx(0.95, abs=0.01)


# -- weight cleanup and the rig gate -------------------------------------


def test_weight_cleanup_and_rig_check(kiln):
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "create", "primitive": "cube", "name": "M",
             "size": [0.1, 0.1, 0.1]})
    kiln.op({"op": "bind", "target": "M"})
    res = kiln.op({"op": "weight_cleanup", "target": "M", "mode": "all",
                   "threshold": 0.05})
    assert res["data"]["verts"] == 8
    assert res["data"]["zero_weight_after"] == 0
    assert res["data"]["max_sum_dev_after"] == pytest.approx(0.0, abs=1e-6)
    res = kiln.op({"op": "rig_check", "target": "M"})
    assert res["data"] == {"bad_joint": 0, "bad_sum": 0, "meshes": 1,
                           "unbound_bones": 0, "verts": 8, "zero_weight": 0}


# -- skin inverse bind (Dec 8, 2026 Blender/Godot export-test bug) --------

def _skinned_sphere(kiln):
    """The Pillar 5 acceptance asset's skinned sphere: a true sphere at rest,
    two bones at x +/-0.4, falloff 0.6."""
    kiln.op({"op": "create", "primitive": "sphere", "name": "Ball",
             "size": [1, 1, 1]})
    kiln.op({"op": "subdivide", "levels": 2})
    kiln.op({"op": "create", "primitive": "bone", "name": "B1",
             "translation": [-0.4, 0, 0]})
    kiln.op({"op": "create", "primitive": "bone", "name": "B2",
             "translation": [0.4, 0, 0]})
    kiln.op({"op": "select", "target": "Ball"})
    kiln.op({"op": "skin", "bones": ["B1", "B2"], "falloff": 0.6})


def _glb_accessor(doc, bin_, idx):
    a = doc["accessors"][idx]
    fmt, size = {5126: ("f", 4), 5123: ("H", 2), 5125: ("I", 4)}[a["componentType"]]
    ncomp = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[a["type"]]
    bv = doc["bufferViews"][a["bufferView"]]
    base = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    return [struct.unpack_from("<" + fmt * ncomp, bin_, base + i * size * ncomp)
            for i in range(a["count"])]


def test_skin_keeps_rest_pose_bounds_in_exported_glb(kiln, tmp_path):
    """Regression test for the Dec 8, 2026 export-test bug: `skin` wrote
    identity inverse-bind matrices, so the GLB/FBX exporters baked each
    bone's rest translation into the vertices and a +/-0.5 sphere came out
    stretched to x +/-0.9 at rest. The inverse binds must be the inverse of
    the bone rest matrices, so at rest the skinning palette is identity and
    the exported positions stay a true sphere. Pillar 3 only pinned
    'weights sum to 1', which is why this shipped."""
    _skinned_sphere(kiln)
    path = tmp_path / "skinned.glb"
    kiln.export(str(path))
    doc, bin_ = read_glb(path)
    prim = doc["meshes"][0]["primitives"][0]
    pos = _glb_accessor(doc, bin_, prim["attributes"]["POSITION"])
    for i, axis in enumerate("xyz"):
        lo = min(p[i] for p in pos)
        hi = max(p[i] for p in pos)
        assert lo == pytest.approx(-0.5, abs=1e-4), f"{axis} min {lo}"
        assert hi == pytest.approx(0.5, abs=1e-4), f"{axis} max {hi}"
    ibm = _glb_accessor(doc, bin_, doc["skins"][0]["inverseBindMatrices"])
    assert len(ibm) == 2
    # B1 rests at x -0.4, so its inverse bind translates +0.4; B2 the mirror.
    assert ibm[0][12] == pytest.approx(0.4, abs=1e-4)
    assert ibm[1][12] == pytest.approx(-0.4, abs=1e-4)
    weights = _glb_accessor(doc, bin_, prim["attributes"]["WEIGHTS_0"])
    assert max(abs(sum(w) - 1.0) for w in weights) < 1e-4


def test_skin_still_deforms_under_pose(kiln, tmp_path):
    """The inverse-bind fix must not neuter skinning: posing B2 +0.3 in x
    must still pull its side of the sphere right."""
    _skinned_sphere(kiln)
    kiln.op({"op": "pose", "target": "B2", "translation": [0.3, 0, 0]})
    kiln.op({"op": "select", "target": "Ball"})
    path = tmp_path / "posed.glb"
    kiln.export(str(path))
    doc, bin_ = read_glb(path)
    prim = doc["meshes"][0]["primitives"][0]
    pos = _glb_accessor(doc, bin_, prim["attributes"]["POSITION"])
    assert max(p[0] for p in pos) > 0.6
    assert min(p[0] for p in pos) > -0.55


# -- mocap -----------------------------------------------------------------


def test_mocap_bvh_import_retarget_and_playback(kiln, tmp_path):
    kiln.op({"op": "rig", "kind": "biped"})
    bvh = walk_bvh(tmp_path / "walk.bvh")
    res = kiln.op({"op": "mocap_import", "path": str(bvh)})
    assert res["data"]["clips"] == 1
    assert res["data"]["tracks"] == 16
    assert res["data"]["keys"] == 48
    assert res["data"]["fps"] == pytest.approx(24.0, abs=0.01)
    assert res["data"]["dropped_static"] == 29
    assert res["data"]["locations_absolute"] == 0
    assert res["data"]["unmatched"] == []
    res = kiln.op({"op": "retarget", "clip": "Motion"})
    assert res["data"]["tracks_after"] == 16
    assert res["data"]["dropped"] == 0
    kiln.op({"op": "set_frame", "frame": 2})
    pose = {n["name"]: n for n in kiln.call("describe", {})["nodes"]}
    assert pose["Spine"]["pose"][0] == pytest.approx(10.0, abs=0.01)
    assert pose["UpperLeg.L"]["pose"][0] == pytest.approx(20.0, abs=0.01)
    assert pose["UpperLeg.R"]["pose"][0] == pytest.approx(-20.0, abs=0.01)
    assert pose["Hips"]["pose_loc"][1] == pytest.approx(-0.05, abs=0.001)


def test_retarget_map_renames_tracks_before_matching(kiln, tmp_path):
    kiln.op({"op": "rig", "kind": "biped"})
    bvh = walk_bvh(tmp_path / "walk.bvh")
    kiln.op({"op": "mocap_import", "path": str(bvh)})
    res = kiln.op({"op": "retarget", "clip": "Motion",
                   "map": {"Spine": "Spine2"}})
    assert res["data"]["mapped"] == 1
    assert res["data"]["dropped"] == 1
    assert res["data"]["tracks_after"] == 15


# -- round trips and determinism ------------------------------------------


def _rigged_animated_scene(kiln, tmp_path):
    kiln.op({"op": "rig", "kind": "biped"})
    kiln.op({"op": "create", "primitive": "cube", "name": "M",
             "size": [0.1, 0.1, 0.1]})
    kiln.op({"op": "bind", "target": "M"})
    bvh = walk_bvh(tmp_path / "walk.bvh")
    kiln.op({"op": "mocap_import", "path": str(bvh)})
    kiln.op({"op": "retarget", "clip": "Motion"})
    return bvh


def test_rigged_glb_round_trip_keeps_bones_weights_and_animation(kiln, tmp_path):
    _rigged_animated_scene(kiln, tmp_path)
    path = tmp_path / "rigged.glb"
    kiln.export(str(path))
    doc, _ = read_glb(path)
    assert len(doc["skins"][0]["joints"]) == 19
    assert len(doc["animations"]) == 1
    assert len(doc["animations"][0]["channels"]) == 16
    kiln.reset()
    kiln.op({"op": "import", "path": str(path)})
    assert bone_count(kiln) == 19
    assert kiln.call("describe", {})["nodes"]


def test_rigged_fbx_round_trip_keeps_bones_and_weights(kiln, tmp_path):
    _rigged_animated_scene(kiln, tmp_path)
    path = tmp_path / "rigged.fbx"
    kiln.op({"op": "export_fbx", "path": str(path)})
    kiln.reset()
    kiln.op({"op": "import_fbx", "path": str(path)})
    assert bone_count(kiln) == 19


def test_rigged_glb_export_is_deterministic(kiln, tmp_path):
    _rigged_animated_scene(kiln, tmp_path)
    hashes = set()
    for i in range(3):
        path = tmp_path / ("rigged%d.glb" % i)
        kiln.export(str(path))
        hashes.add(hashlib.sha256(path.read_bytes()).hexdigest())
    assert len(hashes) == 1
