"""v5 slice 2 — reference library + OCR ingestion.

Jesse, Dec 12 2026: reference images and measurements stored where
the agent accesses them live, out of active context but readily
available. Acceptance: a full reference set stored for a subject,
single view/measurement/palette queried with bounded answers,
measurements fed into beauty_critique via ref_brief, and a synthetic
blueprint OCR'd with known dimension labels recovered — or, where no
OCR backend exists, the named refusal plus the manual path proven.
OCR output is never faked: the test branches on ref_ocr_status.
"""

from __future__ import annotations

import hashlib
import json
import struct
import zlib
from pathlib import Path

import pytest

from mem20kilnz.errors import OpFailed

VIEWS = ["front", "back", "left", "right", "top", "bottom", "three_quarter"]


def _png(path: Path, w: int, h: int, rgba) -> Path:
    def chunk(kind: bytes, payload: bytes) -> bytes:
        return (struct.pack(">I", len(payload)) + kind + payload +
                struct.pack(">I", zlib.crc32(kind + payload) & 0xFFFFFFFF))

    raw = b"".join(b"\x00" + bytes(rgba) * w for _ in range(h))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" +
                     chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
    return path


def _subject(kiln, tmp_path, name="axolotl"):
    kiln.reset()
    kiln.op({"op": "ref_subject_add", "name": name, "kind": "creature"})
    paths = {}
    for i, view in enumerate(VIEWS):
        p = _png(tmp_path / f"{view}.png", 64, 48, (200, 160 + i, 160, 255))
        paths[view] = p
        data = kiln.op({"op": "ref_view_add", "subject": name, "view": view,
                        "stage": 1, "path": str(p),
                        "source": "seven-view turnaround",
                        "licence": "CC0", "measurer": "playto",
                        "date": "2026-12-12"})["data"]
        assert data["view"]["width"] == 64 and data["view"]["height"] == 48
        assert data["view"]["sha256"] == hashlib.sha256(p.read_bytes()).hexdigest()
    tex = _png(tmp_path / "texture.png", 32, 32, (230, 180, 180, 255))
    kiln.op({"op": "ref_view_add", "subject": name, "view": "texture",
             "stage": 2, "path": str(tex), "source": "texture reference",
             "licence": "CC0", "measurer": "playto", "date": "2026-12-12"})
    kiln.op({"op": "ref_measure_add", "subject": name, "name": "y/x",
             "kind": "ratio", "value": 0.62, "stage": 3,
             "source": "observations doc", "measurer": "playto",
             "date": "2026-12-12"})
    kiln.op({"op": "ref_measure_add", "subject": name, "name": "body_length",
             "kind": "length", "value": 230, "unit": "mm", "stage": 3,
             "source": "observations doc", "measurer": "playto",
             "date": "2026-12-12"})
    kiln.op({"op": "ref_palette_set", "subject": name,
             "colours": [[0.9, 0.7, 0.7], [0.85, 0.4, 0.45]],
             "source": "texture reference", "measurer": "playto",
             "date": "2026-12-12"})
    return paths


def test_op_surface_is_808(kiln):
    # 540 + 11 reflib ops (subject/view/measure/palette/query/list/
    # brief/verify/remove/ocr_status/ocr_ingest).
    assert kiln.ping()["ops"] == 1124


def test_reference_set_queries_are_bounded(kiln, tmp_path):
    paths = _subject(kiln, tmp_path)

    listing = kiln.op({"op": "ref_list"})["data"]
    assert listing["count"] == 1
    assert len(listing["subjects"][0]["views"]) == 8
    # Index carries names/counts, not payloads: bounded answer.
    assert len(json.dumps(listing)) < 2000

    view = kiln.op({"op": "ref_query", "subject": "axolotl",
                    "what": "view", "view": "front"})["data"]["view"]
    assert view["path"] == str(paths["front"])
    assert view["file_status"] == "ok"
    assert view["licence"] == "CC0" and view["measurer"] == "playto"
    assert len(json.dumps(view)) < 1000

    measure = kiln.op({"op": "ref_query", "subject": "axolotl",
                       "what": "measurement", "name": "y/x"})["data"]["measurement"]
    assert measure["value"] == pytest.approx(0.62)
    assert measure["kind"] == "ratio"

    palette = kiln.op({"op": "ref_query", "subject": "axolotl",
                       "what": "palette"})["data"]["palette"]
    assert palette["colours"][0] == [0.9, 0.7, 0.7]

    with pytest.raises(OpFailed, match="no view"):
        kiln.op({"op": "ref_query", "subject": "axolotl",
                 "what": "view", "view": "detail"})
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "ref_subject_add", "name": "axolotl"})


def test_verify_names_missing_and_changed(kiln, tmp_path):
    paths = _subject(kiln, tmp_path)
    data = kiln.op({"op": "ref_verify"})["data"]
    assert data["ok"] == 8 and data["missing"] == 0 and data["changed"] == 0

    paths["left"].unlink()
    _png(paths["right"], 64, 48, (1, 2, 3, 255))
    data = kiln.op({"op": "ref_verify", "subject": "axolotl"})["data"]
    assert data["missing"] == 1 and data["changed"] == 1 and data["ok"] == 6
    view = kiln.op({"op": "ref_query", "subject": "axolotl",
                    "what": "view", "view": "right"})["data"]["view"]
    assert view["file_status"] == "changed"


def test_brief_feeds_critique(kiln, tmp_path):
    _subject(kiln, tmp_path)
    brief = kiln.op({"op": "ref_brief", "subject": "axolotl"})["data"]["brief"]
    assert brief["observations"]["y/x"] == pytest.approx(0.62)
    assert brief["lengths"]["body_length"] == {"value": 230, "unit": "mm"}
    assert brief["palette"][0] == [0.9, 0.7, 0.7]
    assert set(brief["references"]) >= set(VIEWS)

    kiln.op({"op": "create", "primitive": "cube", "name": "Body",
             "size": [1.0, 0.62, 0.8], "translation": [0, 0.31, 0],
             "albedo": [0.9, 0.7, 0.7]})
    data = kiln.op({"op": "beauty_critique", "brief": brief})["data"]
    assert 0.0 < data["beauty_score"] <= 1.0


def test_remove_and_persistence(kiln, tmp_path):
    _subject(kiln, tmp_path)
    scene_path = tmp_path / "scene.json"
    kiln.save(str(scene_path))
    kiln.reset()
    assert kiln.op({"op": "ref_list"})["data"]["count"] == 0
    kiln.open(str(scene_path))
    assert kiln.op({"op": "ref_list"})["data"]["count"] == 1
    measure = kiln.op({"op": "ref_query", "subject": "axolotl",
                       "what": "measurement", "name": "body_length"})
    assert measure["data"]["measurement"]["value"] == 230

    kiln.op({"op": "ref_remove", "subject": "axolotl", "name": "body_length"})
    with pytest.raises(OpFailed, match="no measurement"):
        kiln.op({"op": "ref_query", "subject": "axolotl",
                 "what": "measurement", "name": "body_length"})
    kiln.op({"op": "ref_remove", "subject": "axolotl"})
    assert kiln.op({"op": "ref_list"})["data"]["count"] == 0


def _blueprint(path: Path) -> Path:
    from PIL import Image, ImageDraw, ImageFont

    img = Image.new("RGB", (1200, 700), "white")
    draw = ImageDraw.Draw(img)
    font = None
    for candidate in ("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                      "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"):
        if Path(candidate).exists():
            font = ImageFont.truetype(candidate, 64)
            break
    if font is None:
        font = ImageFont.load_default(size=64)
    draw.rectangle([80, 80, 1120, 620], outline="black", width=4)
    draw.text((120, 140), "WIDTH = 450 mm", fill="black", font=font)
    draw.text((120, 280), "HEIGHT = 320 mm", fill="black", font=font)
    draw.text((120, 420), "ANGLE = 45 deg", fill="black", font=font)
    img.save(path)
    return path


def test_ocr_ingest_recovers_dimensions_or_refuses_by_name(kiln, tmp_path):
    kiln.reset()
    kiln.op({"op": "ref_subject_add", "name": "crate", "kind": "prop"})
    blueprint = _blueprint(tmp_path / "blueprint.png")

    status = kiln.op({"op": "ref_ocr_status"})["data"]
    if not status["available"]:
        # Honest refusal, nothing faked; manual path proven instead.
        assert status["backend"] == "none"
        with pytest.raises(OpFailed, match="no OCR backend"):
            kiln.op({"op": "ref_ocr_ingest", "subject": "crate",
                     "path": str(blueprint)})
        kiln.op({"op": "ref_measure_add", "subject": "crate",
                 "name": "WIDTH", "kind": "length", "value": 450,
                 "unit": "mm", "source": "manual from blueprint",
                 "measurer": "agent"})
        got = kiln.op({"op": "ref_query", "subject": "crate",
                       "what": "measurement", "name": "WIDTH"})
        assert got["data"]["measurement"]["value"] == 450
        return

    assert status["backend"] == "tesseract"
    data = kiln.op({"op": "ref_ocr_ingest", "subject": "crate",
                    "path": str(blueprint), "date": "2026-12-12"})["data"]
    assert data["stored"] is True
    by_name = {m["name"].upper(): m for m in data["extracted"]}
    assert by_name["WIDTH"]["value"] == pytest.approx(450)
    assert by_name["WIDTH"]["unit"] == "mm"
    assert by_name["HEIGHT"]["value"] == pytest.approx(320)
    assert by_name["ANGLE"]["value"] == pytest.approx(45)
    assert by_name["ANGLE"]["kind"] == "angle"
    for m in data["extracted"]:
        assert m["source"].startswith("ocr:")
        assert m["measurer"] == "tesseract"
    # Stored in the library and queryable as structured data.
    got = kiln.op({"op": "ref_query", "subject": "crate",
                   "what": "measurement",
                   "name": by_name["WIDTH"]["name"]})["data"]["measurement"]
    assert got["value"] == pytest.approx(450)
    brief = kiln.op({"op": "ref_brief", "subject": "crate"})["data"]["brief"]
    assert any(v["value"] == pytest.approx(450)
               for v in brief["lengths"].values())
