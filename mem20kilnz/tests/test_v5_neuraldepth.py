"""v5 slice 13 — neural depth: generation under agent control.

28 new own-design ops: 836 -> 864, AI-only 566 -> 594 of 1,000.
Structured briefs compiled deterministically to prompts; conformance
of any PNG against a brief measured (palette distance/coverage,
pattern periodicity by autocorrelation, detail scale by gradient
octaves, seam tileability, contrast/saturation); variation ranking
by score; style transfer measured with content preservation;
classical inpaint/seam/grade repairs labelled honestly; provenance
lookup/reproducibility/audit; neural gate refusing failing assets
by name with quarantine.

Acceptance: brief-conformance separates a planted on-brief texture
from an off-brief one; variation ranking matches planted quality
order; provenance round-trips (record -> lookup -> hash verify ->
repro check -> audit). Generation ops refuse by name without the
backend/weights and are skipped honestly when generation would
actually run (slow CPU inference is covered by the v4.5 tests).
"""

from __future__ import annotations

import math

import pytest
from PIL import Image

from mem20kilnz.errors import OpFailed

NEURAL_OPS = (
    "neural_brief_inspect", "neural_brief_list", "neural_prompt_compile",
    "neural_seed_plan", "neural_conformance_report", "neural_palette_report",
    "neural_pattern_report", "neural_detail_scale_report",
    "neural_defect_report", "neural_style_score", "neural_variation_rank",
    "neural_variation_compare", "generation_provenance", "neural_repro_check",
    "neural_gate", "neural_audit",
    "neural_brief_create", "neural_brief_remove", "neural_texture_direct",
    "neural_style_transfer_measured", "neural_variation_set",
    "neural_variation_select", "neural_inpaint_repair", "neural_texture_grade",
    "neural_seam_repair", "neural_provenance_record", "neural_gate_record",
    "neural_repair_pass",
)

BRIEF = {
    "name": "ember_scales",
    "subject": "dragon scale texture",
    "style": "painterly",
    "pattern": "stripes",
    "palette": [[0.85, 0.30, 0.10], [0.95, 0.65, 0.20], [0.25, 0.08, 0.05]],
    "detail_scale_px": 16,
    "tileable": True,
    "seed": 7,
    "size": 128,
}


def _stripes(path, period=16, palette=((217, 77, 26), (242, 166, 51),
                                       (64, 20, 13)), size=128, phase=0):
    img = Image.new("RGB", (size, size))
    px = img.load()
    for y in range(size):
        for x in range(size):
            band = ((x + phase) // period) % len(palette)
            # Smooth band edges so detail scale is not pure step noise.
            t = ((x + phase) % period) / period
            c = palette[band]
            n = palette[(band + 1) % len(palette)]
            f = 0.5 - 0.5 * math.cos(math.pi * min(1.0, t * 2)) if t < 0.5 else 1.0
            px[x, y] = tuple(int(c[i] * (1 - 0.35 * f) + n[i] * 0.35 * f)
                             for i in range(3))
    img.save(path)
    return str(path)


def _flat(path, colour=(40, 90, 200), size=128):
    Image.new("RGB", (size, size), colour).save(path)
    return str(path)


def _noise(path, size=128, seed=3):
    img = Image.new("RGB", (size, size))
    px = img.load()
    state = seed
    for y in range(size):
        for x in range(size):
            vals = []
            for _ in range(3):
                state = (state * 1103515245 + 12345) % (2 ** 31)
                vals.append(state % 256)
            px[x, y] = tuple(vals)
    img.save(path)
    return str(path)


def _brief(kiln):
    kiln.op({"op": "new"})
    return kiln.op({"op": "neural_brief_create", **BRIEF})["data"]


def test_op_surface_is_864(kiln):
    kiln.op({"op": "new"})
    assert kiln.ping()["ops"] == 1596
    names = kiln.op_names()
    assert len(names) == 1596
    for name in NEURAL_OPS:
        assert name in names


def test_brief_create_compile_seed_plan(kiln):
    data = _brief(kiln)
    compiled = data["compiled"]
    assert "dragon scale texture" in compiled["prompt"]
    assert "stripes pattern" in compiled["prompt"]
    assert "seamless tiling" in compiled["prompt"]
    again = kiln.op({"op": "neural_prompt_compile",
                     "brief": "ember_scales"})["data"]
    assert again["prompt"] == compiled["prompt"]  # deterministic
    listing = kiln.op({"op": "neural_brief_list"})["data"]
    assert listing["briefs"] == ["ember_scales"]
    seeds = kiln.op({"op": "neural_seed_plan", "seed": 7, "count": 4})["data"]
    seeds2 = kiln.op({"op": "neural_seed_plan", "seed": 7, "count": 4})["data"]
    assert seeds["seeds"] == seeds2["seeds"]
    assert len(set(seeds["seeds"])) == 4
    with pytest.raises(OpFailed):
        kiln.op({"op": "neural_brief_create", **BRIEF})  # duplicate
    with pytest.raises(OpFailed):
        kiln.op({"op": "neural_brief_create", "name": "bad",
                 "pattern": "plaid-9000"})


def test_conformance_separates_on_and_off_brief(kiln, tmp_path):
    _brief(kiln)
    on = _stripes(tmp_path / "on.png")
    off = _flat(tmp_path / "off.png")
    good = kiln.op({"op": "neural_conformance_report", "brief": "ember_scales",
                    "image": on})["data"]
    bad = kiln.op({"op": "neural_conformance_report", "brief": "ember_scales",
                   "image": off})["data"]
    assert good["score"] > bad["score"] + 0.25
    assert good["components"]["period_x_px"] in (16, 32, 48)
    assert bad["failures"]  # named, not silent


def test_measurement_reports(kiln, tmp_path):
    kiln.op({"op": "new"})
    img = _stripes(tmp_path / "s.png")
    pal = kiln.op({"op": "neural_palette_report", "image": img, "k": 3})["data"]
    assert len(pal["palette"]) == 3
    assert abs(sum(e["coverage"] for e in pal["palette"]) - 1.0) < 0.01
    pat = kiln.op({"op": "neural_pattern_report", "image": img})["data"]
    assert pat["period_x_px"] in (16, 32, 48)
    assert pat["strength_x"] > 0.5
    det = kiln.op({"op": "neural_detail_scale_report", "image": img})["data"]
    assert det["detail_scale_px"] > 0
    assert det["octaves"]
    flat = _flat(tmp_path / "f.png")
    defects = kiln.op({"op": "neural_defect_report", "image": flat})["data"]
    assert any("blur" in d for d in defects["named_defects"])


def test_variation_ranking_matches_planted_order(kiln, tmp_path):
    _brief(kiln)
    best = _stripes(tmp_path / "best.png")
    mid = _stripes(tmp_path / "mid.png", period=8,
                   palette=((180, 110, 60), (210, 160, 90), (110, 70, 45)))
    worst = _flat(tmp_path / "worst.png")
    ranked = kiln.op({"op": "neural_variation_rank", "brief": "ember_scales",
                      "candidates": [
                          {"path": worst, "label": "worst"},
                          {"path": best, "label": "best"},
                          {"path": mid, "label": "mid"}]})["data"]
    labels = [r["label"] for r in ranked["ranked"]]
    assert labels[0] == "best"
    assert labels[-1] == "worst"
    assert ranked["winner"]["rank"] == 1
    comp = kiln.op({"op": "neural_variation_compare",
                    "paths": [best, mid, worst]})["data"]
    assert comp["diversity_mean_distance"] > 0
    sel = kiln.op({"op": "neural_variation_select", "brief": "ember_scales",
                   "candidates": [worst, best]})["data"]
    assert sel["selected"]["path"] == best


def test_style_transfer_measured(kiln, tmp_path):
    kiln.op({"op": "new"})
    src = _stripes(tmp_path / "src.png", palette=((120, 120, 120),
                                                  (180, 180, 180),
                                                  (70, 70, 70)))
    style = _stripes(tmp_path / "style.png")
    out = str(tmp_path / "styled.png")
    data = kiln.op({"op": "neural_style_transfer_measured", "image": src,
                    "style": style, "out": out})["data"]
    assert data["mode"] == "statistical"
    assert "NOT neural" in data["honesty"]
    assert data["mean_colour_distance_after"] < \
        data["mean_colour_distance_before"]
    assert data["content_preservation"] > 0.8
    score = kiln.op({"op": "neural_style_score", "image": out, "style": style,
                     "reference": src})["data"]
    assert score["content_preservation"] > 0.8


def test_inpaint_and_seam_and_grade_repairs(kiln, tmp_path):
    _brief(kiln)
    img = Image.open(_stripes(tmp_path / "s.png")).convert("RGB")
    for y in range(40, 80):
        for x in range(40, 80):
            img.putpixel((x, y), (0, 255, 0))  # planted defect block
    damaged = str(tmp_path / "damaged.png")
    img.save(damaged)
    out = str(tmp_path / "fixed.png")
    data = kiln.op({"op": "neural_inpaint_repair", "image": damaged,
                    "rect": [40, 40, 79, 79], "out": out})["data"]
    assert data["mode"] == "classical"
    fixed = Image.open(out).convert("RGB")
    r, g, b = fixed.getpixel((60, 60))
    assert g < 200  # green block diffused away
    with pytest.raises(OpFailed):  # neural inpaint refuses by name
        kiln.op({"op": "neural_inpaint_repair", "image": damaged,
                 "rect": [40, 40, 79, 79], "out": out, "mode": "neural"})
    # Seam repair on a non-tileable gradient.
    grad = Image.new("RGB", (128, 128))
    for y in range(128):
        for x in range(128):
            grad.putpixel((x, y), (x * 2, 80, 200 - x))
    grad_path = str(tmp_path / "grad.png")
    grad.save(grad_path)
    seam = kiln.op({"op": "neural_seam_repair", "image": grad_path,
                    "out": str(tmp_path / "seamless.png"),
                    "blend_px": 24})["data"]
    assert seam["seam_error_after"] < seam["seam_error_before"] * 0.5
    # Grade an off-palette image toward the brief.
    off = _flat(tmp_path / "off.png", colour=(60, 90, 190))
    graded = kiln.op({"op": "neural_texture_grade", "brief": "ember_scales",
                      "image": off, "out": str(tmp_path / "graded.png")})["data"]
    assert graded["conformance_after"]["score"] >= \
        graded["conformance_before"]["score"]


def test_provenance_round_trip_and_gate(kiln, tmp_path):
    _brief(kiln)
    img = _stripes(tmp_path / "gen.png")
    rec = kiln.op({"op": "neural_provenance_record", "artifact": img,
                   "checkpoint": "SimianLuo/LCM_Dreamshaper_v7@a85df6a",
                   "revision": "a85df6a", "licence": "mit",
                   "runtime": "onnxruntime cpu", "prompt": "dragon scales",
                   "seed": 7, "width": 128, "height": 128, "steps": 4,
                   "guidance": 8.0, "brief": "ember_scales"})["data"]
    assert len(rec["record"]["output_sha256"]) == 64
    look = kiln.op({"op": "generation_provenance", "artifact": img})["data"]
    assert look["hash_matches_record"] is True
    repro = kiln.op({"op": "neural_repro_check", "artifact": img})["data"]
    assert repro["reproducible"] is True
    assert repro["hash_matches_record"] is True
    gate = kiln.op({"op": "neural_gate", "brief": "ember_scales",
                    "image": img, "min_conformance": 0.3,
                    "require_provenance": True})["data"]
    assert gate["pass"] is True
    # Off-brief asset fails the gate by name and is quarantined on record.
    off = _flat(tmp_path / "off.png")
    verdict = kiln.op({"op": "neural_gate_record", "brief": "ember_scales",
                       "image": off, "min_conformance": 0.6})["data"]
    assert verdict["pass"] is False
    assert verdict["quarantined"] is True
    audit = kiln.op({"op": "neural_audit"})["data"]
    assert audit["provenance_records"] == 1
    assert audit["provenance_hash_matches"] == 1
    assert audit["gate_verdicts"] == 1
    assert audit["quarantined"] >= 1
    with pytest.raises(OpFailed):
        kiln.op({"op": "neural_provenance_record",
                 "artifact": str(tmp_path / "missing.png"),
                 "checkpoint": "x"})


def test_repair_pass_improves(kiln, tmp_path):
    _brief(kiln)
    grad = Image.new("RGB", (128, 128))
    for y in range(128):
        for x in range(128):
            grad.putpixel((x, y), (60 + x, 70, 190 - x))
    src = str(tmp_path / "src.png")
    grad.save(src)
    data = kiln.op({"op": "neural_repair_pass", "brief": "ember_scales",
                    "image": src, "out": str(tmp_path / "repaired.png")})["data"]
    assert data["conformance_after"] >= data["conformance_before"]
    assert data["seam"]["seam_error_after"] <= data["seam"]["seam_error_before"]


def test_generation_refuses_honestly_without_backend(kiln, tmp_path):
    """No fake generation: backend ready means real generation runs;
    backend absent means named refusal, nothing faked to disk.

    Only-green CI (Jesse, Dec 18 2026): no skip when provisioned —
    the generation actually executes and its output is checked.
    """
    _brief(kiln)
    status = kiln.op({"op": "gen_neural_status"})["data"]
    backend_ready = status.get("weights_ready")
    if backend_ready:
        out = tmp_path / "gen.png"
        data = kiln.op({"op": "neural_texture_direct",
                        "brief": "ember_scales",
                        "out": str(out)})["data"]
        assert out.exists() and out.stat().st_size > 0
        with Image.open(out) as img:
            assert img.size[0] > 0 and img.size[1] > 0
        assert data
        return
    with pytest.raises(OpFailed) as exc:
        kiln.op({"op": "neural_texture_direct", "brief": "ember_scales",
                 "out": str(tmp_path / "gen.png")})
    msg = str(exc.value).lower()
    assert "neural" in msg
    assert not (tmp_path / "gen.png").exists()  # nothing faked to disk
    with pytest.raises(OpFailed):
        kiln.op({"op": "neural_variation_set", "brief": "ember_scales",
                 "out_dir": str(tmp_path / "vars"), "count": 2})
