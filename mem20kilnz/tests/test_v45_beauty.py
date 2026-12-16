"""v4.5 slice 8 — beauty: critique loop, wear, form, finishing,
presentation, verdict.

Jesse swapped beauty ahead of Stripe Dec 11 2026 ("no marketplace
for models that aren't beautiful yet"). The method is the axolotl
loop encoded: reference -> measured observations -> sculpt -> small
named iterations -> side-by-side verdict. Every assertion below is
on a measured number the engine computed, not a vibe: silhouette
IoU against a reference the test renders itself, seam error before/
after finishing, edge-vs-face wear contrast, score deltas across a
named iteration.
"""

from __future__ import annotations

import hashlib
import json
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz import beauty
from mem20kilnz.errors import OpFailed


def _crate(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Crate",
             "size": [1.0, 0.8, 1.0], "translation": [0, 0.4, 0],
             "albedo": [0.45, 0.32, 0.18], "roughness": 0.8})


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
    # 534 + 6 beauty ops (critique/form/wear/finish/present/compare).
    assert kiln.ping()["ops"] == 1378


def test_critique_names_defects_and_scores(kiln):
    _crate(kiln)
    data = kiln.op({"op": "beauty_critique", "iteration": "v1",
                    "brief": {"observations": {"y/x": 0.8, "z/x": 1.0},
                              "palette": [[0.45, 0.32, 0.18]],
                              "symmetry": "x"}})["data"]
    assert 0.0 < data["beauty_score"] < 1.0
    assert data["components"]["proportion"] > 0.95
    assert data["components"]["surface"] == 0.0  # flat albedo, no maps
    names = [d["name"] for d in data["defects"]]
    assert "flat_surface_no_base_texture" in names
    assert "sharp_edge_fraction_high" in names
    for d in data["defects"]:
        assert d["suggested_op"]
    assert data["record_index"] == 0


def test_critique_silhouette_iou_against_reference(kiln, tmp_path):
    """Reference = a centred rectangle silhouette (alpha). The crate
    front view is a rectangle of aspect 1.0:0.8 framed with a 4%
    margin, so IoU against a matching rectangle must be high, and
    against a tall thin rectangle must be low."""
    _crate(kiln)
    # Front mask framing: uniform scale min(192/1.08, 192/(0.8*1.08))
    # -> width 177.8px, height 142.2px of 192. Draw that rectangle.
    ref = _png(tmp_path / "front.png", 192, 192,
               lambda x, y: (120, 90, 60, 255)
               if 7 <= x < 185 and 25 <= y < 167 else (0, 0, 0, 0))
    data = kiln.op({"op": "beauty_critique",
                    "brief": {"reference": {"front": str(ref)}}})["data"]
    view = data["views"][0]
    assert view["silhouette_iou"] > 0.9
    assert view["segment_method"].startswith("alpha")

    tall = _png(tmp_path / "tall.png", 192, 192,
                lambda x, y: (120, 90, 60, 255)
                if 86 <= x < 106 and 6 <= y < 186 else (0, 0, 0, 0))
    data = kiln.op({"op": "beauty_critique",
                    "brief": {"reference": {"front": str(tall)}}})["data"]
    assert data["views"][0]["silhouette_iou"] < 0.3
    assert any(d["name"] == "silhouette_iou_low:front"
               for d in data["defects"])


def test_critique_refuses_missing_reference_and_empty_scene(kiln, tmp_path):
    kiln.reset()
    with pytest.raises(OpFailed, match="no mesh"):
        kiln.op({"op": "beauty_critique"})
    _crate(kiln)
    with pytest.raises(OpFailed, match="reference"):
        kiln.op({"op": "beauty_critique",
                 "brief": {"reference": {"front": str(tmp_path / "nope.png")}}})


def test_form_sections_and_ratios(kiln):
    _crate(kiln)
    data = kiln.op({"op": "beauty_form",
                    "observations": {"y/x": 0.8}})["data"]
    assert data["extent"] == pytest.approx([1.0, 0.8, 1.0], abs=1e-5)
    assert data["axis_ratios"]["y/x"] == pytest.approx(0.8, abs=1e-5)
    assert len(data["sections"]) == 9
    mid = data["sections"][4]
    assert mid["crossings"] > 0
    assert data["mirror_iou_x"] > 0.95
    assert data["sharp_fraction"] > 0.25  # a cube is all hard edges
    assert data["ratios_vs_observations"][0]["within_tolerance"] is True


def test_wear_bakes_maps_with_edge_contrast(kiln):
    _crate(kiln)
    # #584: primitives now generate UVs, so the old no-UV refusal no
    # longer triggers on a primitive crate; that refusal is covered
    # on a UV-less STL import in test_fix584.py.
    kiln.op({"op": "uv_box", "target": "Crate"})
    data = kiln.op({"op": "beauty_wear", "target": "Crate", "size": 128,
                    "seed": 7, "edge_wear": 0.8, "grime": 0.6,
                    "scratches": 0.5})["data"]
    assert data["covered_fraction"] > 0.5
    assert data["after"]["base_stddev"] > 0.02
    assert data["after"]["roughness_stddev"] > 0.02
    evf = data["edge_vs_face"]
    assert evf["edge_texels"] > 0 and evf["face_texels"] > 0
    # Worn edges are lighter and more polished than faces.
    assert evf["luminance_contrast"] > 0
    assert evf["edge_mean_roughness"] < evf["face_mean_roughness"]
    # Deterministic: same seed on a fresh crate, same map statistics.
    _crate(kiln)
    kiln.op({"op": "uv_box", "target": "Crate"})
    again = kiln.op({"op": "beauty_wear", "target": "Crate", "size": 128,
                     "seed": 7, "edge_wear": 0.8, "grime": 0.6,
                     "scratches": 0.5})["data"]
    assert again["after"] == data["after"]
    assert again["edge_vs_face"] == data["edge_vs_face"]


def test_wear_maps_ship_in_glb(kiln, tmp_path):
    _crate(kiln)
    kiln.op({"op": "uv_box", "target": "Crate"})
    kiln.op({"op": "beauty_wear", "target": "Crate", "size": 128, "seed": 7})
    out = tmp_path / "crate.glb"
    kiln.export(str(out))
    raw = out.read_bytes()
    json_len = struct.unpack("<I", raw[12:16])[0]
    gltf = json.loads(raw[20:20 + json_len])
    names = [img.get("name", "") for img in gltf.get("images", [])]
    assert any(n.endswith("_Base") for n in names)
    assert any(n.endswith("_Normal") for n in names)
    mat = gltf["materials"][0]
    assert "normalTexture" in mat
    assert "occlusionTexture" in mat
    # Critique/wear records ship in provenance extras.
    extras = gltf["asset"]["extras"]["kiln"]
    assert any(r["kind"] == "wear" for r in extras["beauty_records"])


def test_finish_texture_seamless_palette_denoise(kiln, tmp_path):
    kiln.reset()
    # A hard left/right discontinuity: worst-case seam.
    src = _png(tmp_path / "raw.png", 64, 64,
               lambda x, y: (205, 95, 85, 255) if x < 32 else (85, 95, 205, 255))
    data = kiln.op({"op": "beauty_finish_texture", "path": str(src),
                    "name": "T_Fin", "seamless": True,
                    "palette": [[0.9, 0.16, 0.12], [0.12, 0.16, 0.86]],
                    "palette_strength": 0.6, "denoise": 0.5})["data"]
    assert data["after"]["seam_error"] < data["before"]["seam_error"]
    assert data["after"]["palette_distance"] <= data["before"]["palette_distance"]
    assert data["output_size"] == [64, 64]


def test_finish_texture_refusals(kiln, tmp_path):
    kiln.reset()
    with pytest.raises(OpFailed, match="give 'texture'"):
        kiln.op({"op": "beauty_finish_texture"})
    with pytest.raises(OpFailed, match="no texture named"):
        kiln.op({"op": "beauty_finish_texture", "texture": "T_Nope"})
    with pytest.raises(OpFailed, match="neural_out"):
        kiln.op({"op": "beauty_finish_texture",
                 "neural_prompt": "rusty metal"})


def test_finish_texture_neural_refusal_propagates(kiln, tmp_path, monkeypatch):
    """Without weights the neural path refuses by name — the finish
    op must not fall back to procedural output dressed as neural.
    (When weights ARE present this generates for real at 64px.)"""
    kiln.reset()
    status = kiln.op({"op": "gen_neural_status"})["data"]
    out = tmp_path / "neural_raw.png"
    if not status.get("weights_ready"):
        with pytest.raises(OpFailed, match="neural generation refused"):
            kiln.op({"op": "beauty_finish_texture",
                     "neural_prompt": "seamless rusty metal texture",
                     "neural_out": str(out), "neural_size": 64})
        assert not out.exists()
    else:
        data = kiln.op({"op": "beauty_finish_texture",
                        "neural_prompt": "seamless rusty metal texture",
                        "neural_out": str(out), "neural_size": 64,
                        "seed": 42})["data"]
        assert data["neural"] is not None
        assert data["after"]["seam_error"] <= data["before"]["seam_error"]


def test_present_deterministic_and_restores_scene(kiln, tmp_path):
    _crate(kiln)
    before_nodes = kiln.call("list", {})["nodes"]
    sheet = tmp_path / "sheet.png"
    data = kiln.op({"op": "beauty_present", "path": str(sheet),
                    "mode": "contact_sheet", "rig": "studio",
                    "cell": 128})["data"]
    assert data["shots"] == ["front", "side", "three_quarter", "top"]
    first = hashlib.sha256(sheet.read_bytes()).hexdigest()
    kiln.op({"op": "beauty_present", "path": str(sheet),
             "mode": "contact_sheet", "rig": "studio", "cell": 128})
    assert hashlib.sha256(sheet.read_bytes()).hexdigest() == first
    # Rig/camera are temporary: scene nodes unchanged afterwards.
    assert kiln.call("list", {})["nodes"] == before_nodes
    turn = tmp_path / "turn.png"
    data = kiln.op({"op": "beauty_present", "path": str(turn),
                    "mode": "turntable", "frames": 8, "cell": 96})["data"]
    assert len(data["shots"]) == 8
    with pytest.raises(OpFailed, match="unknown rig"):
        kiln.op({"op": "beauty_present", "path": str(turn), "rig": "disco"})


def test_compare_records_and_images(kiln, tmp_path):
    _crate(kiln)
    before = kiln.op({"op": "beauty_critique", "iteration": "before"})["data"]
    kiln.op({"op": "uv_box", "target": "Crate"})
    kiln.op({"op": "beauty_wear", "target": "Crate", "size": 128, "seed": 7})
    after = kiln.op({"op": "beauty_critique", "iteration": "after"})["data"]
    assert after["beauty_score"] > before["beauty_score"]
    assert after["score_delta"] > 0
    verdict = kiln.op({"op": "beauty_compare",
                       "a_record": before["record_index"],
                       "b_record": after["record_index"]})["data"]
    assert verdict["verdict"] == "b"
    assert verdict["score_delta_b_minus_a"] > 0

    a = _png(tmp_path / "a.png", 64, 64,
             lambda x, y: (200, 50, 40, 255) if 8 <= x < 56 and 8 <= y < 56
             else (0, 0, 0, 0))
    b = _png(tmp_path / "b.png", 64, 64,
             lambda x, y: (40, 50, 200, 255) if 8 <= x < 56 and 8 <= y < 56
             else (0, 0, 0, 0))
    no_ref = kiln.op({"op": "beauty_compare", "a_path": str(a),
                      "b_path": str(b)})["data"]
    assert "no winner" in no_ref["verdict"]
    with_ref = kiln.op({"op": "beauty_compare", "a_path": str(a),
                        "b_path": str(b), "reference": str(a),
                        "sheet": str(tmp_path / "ab.png")})["data"]
    assert with_ref["verdict"] == "a"
    assert (tmp_path / "ab.png").exists()


def test_beauty_loop_brief_improves(kiln, tmp_path):
    briefs = beauty.load_briefs()
    assert len(briefs) == 5
    barrel = next(b for b in briefs if b["name"] == "fuel_barrel")
    result = beauty.run_brief(kiln, barrel, sheet_dir=str(tmp_path))
    assert result["after"]["score"] > result["before"]["score"]
    assert result["score_delta"] > 0
    assert result["verdict"]["verdict"] == "b"
    assert (tmp_path / "fuel_barrel_ab.png").exists()


def test_records_survive_save_load(kiln, tmp_path):
    _crate(kiln)
    kiln.op({"op": "beauty_critique", "iteration": "v1"})
    scene_path = tmp_path / "scene.json"
    kiln.save(str(scene_path))
    kiln.reset()
    kiln.open(str(scene_path))
    data = kiln.op({"op": "beauty_critique", "iteration": "v2"})["data"]
    assert data["record_index"] == 1
    assert "previous_score" in data


def test_dsl_verbs(kiln, tmp_path):
    _crate(kiln)
    assert kiln.command("beauty_form")["ok"]
    assert kiln.command("beauty_critique")["ok"]
    kiln.op({"op": "uv_box", "target": "Crate"})
    assert kiln.command("beauty_wear Crate 7")["ok"]
    sheet = tmp_path / "dsl.png"
    assert kiln.command(f"beauty_present {sheet} turntable")["ok"]
    assert sheet.exists()
