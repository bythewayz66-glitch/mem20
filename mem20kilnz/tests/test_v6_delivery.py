"""v6 slice 10 — last mile: delivery & accessibility.

44 new own-design ops: 1226 -> 1270, AI-only 956 -> 1000 of
1,000. The gap audit (TODO.md) found every prior family judges
making the model and none judges shipping it: platform
budgets, manifest/checksum currency, license/attribution
obligations, filesystem-safe names, real-world scale
plausibility, and accessibility (alt-text coverage,
colour-vision confusability, material contrast, motion flash
proxy). Sizes are a stated byte model over measured counts;
colour vision a stated deuteranopia matrix; contrast the WCAG
luminance ratio; motion counts direction reversals/sec.

Acceptance: planted unsafe name, missing alt text, undeclared
license, over-budget triangles, confusable red/green pair,
flash-rate clip and a cm/m scale error are each caught by
name and repaired with before/after numbers; the delivery
gate passes only when every blocker clears.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

DELIVERY_OPS = (
    "delivery_profile_list", "delivery_profile_inspect",
    "delivery_size_report", "delivery_budget_report",
    "delivery_platform_fit_report", "delivery_manifest_report",
    "delivery_dependency_report", "delivery_license_report",
    "delivery_attribution_report", "delivery_checksum_report",
    "delivery_readiness_report", "delivery_audit", "delivery_gate",
    "accessibility_report", "alt_text_coverage_report",
    "alt_text_inspect", "color_vision_report",
    "material_contrast_report", "motion_safety_report",
    "naming_convention_report", "name_charset_report",
    "scale_plausibility_report", "unit_consistency_report",
    "accessibility_gate",
    "delivery_profile_declare", "delivery_profile_remove",
    "delivery_profile_copy", "delivery_budget_set",
    "delivery_platform_set", "license_declare", "attribution_add",
    "attribution_remove", "alt_text_set", "alt_text_clear",
    "alt_text_generate", "alt_text_generate_all", "naming_repair",
    "scale_normalize", "color_vision_repair",
    "material_contrast_repair", "motion_safety_repair",
    "delivery_manifest_pin", "accessibility_repair_pass",
    "delivery_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def test_op_surface_is_1270(kiln):
    assert kiln.ping()["ops"] == 1463
    names = kiln.op_names()
    for name in DELIVERY_OPS:
        assert name in names


def test_audit_catches_planted_blockers_and_repairs(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube",
             "name": "Hero Part!", "size": [2.0, 2.0, 2.0]})
    audit = op(kiln, {"op": "delivery_audit"})
    assert audit["issues"] == ["license_undeclared",
                                "alt_text_missing", "unsafe_names"]
    assert audit["measure"]["triangles"] == 12
    gate = op(kiln, {"op": "delivery_gate"})
    assert gate["pass"] is False and gate["gate"] == 0.0

    gen = op(kiln, {"op": "alt_text_generate_all"})
    assert gen["generated"] == 1 and gen["coverage"] == 1.0
    alt = op(kiln, {"op": "alt_text_inspect", "node": "Hero Part!"})
    assert alt["source"] == "generated"
    assert "12 triangles" in alt["alt_text"]

    naming = op(kiln, {"op": "naming_repair"})
    assert naming["unsafe_before"] == 1
    assert naming["unsafe_after"] == 0
    assert naming["renamed"] == {"Hero Part!": "Hero_Part_"}
    # Alt text followed the rename.
    alt = op(kiln, {"op": "alt_text_inspect", "node": "Hero_Part_"})
    assert alt["present"] is True

    op(kiln, {"op": "license_declare", "license": "CC-BY-4.0"})
    lic = op(kiln, {"op": "delivery_license_report"})
    assert lic["attribution_required"] is True
    assert lic["attribution_satisfied"] is False
    op(kiln, {"op": "attribution_add", "holder": "Jesse",
              "work": "Hero"})
    lic = op(kiln, {"op": "delivery_license_report"})
    assert lic["attribution_satisfied"] is True

    gate = op(kiln, {"op": "delivery_gate"})
    assert gate["pass"] is True and gate["gate"] == 1.0


def test_budget_platform_and_manifest_drift(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Hero",
             "size": [2.0, 2.0, 2.0]})
    op(kiln, {"op": "delivery_profile_declare", "name": "phone",
              "platform": "mobile"})
    budget = op(kiln, {"op": "delivery_budget_report",
                       "profile": "phone"})
    assert budget["within_budget"] is True
    op(kiln, {"op": "delivery_budget_set", "profile": "phone",
              "metric": "triangles", "value": 10})
    budget = op(kiln, {"op": "delivery_budget_report",
                       "profile": "phone"})
    assert budget["within_budget"] is False
    assert budget["over_count"] == 1
    fit = op(kiln, {"op": "delivery_platform_fit_report"})
    assert fit["tightest_fitting"] == "mobile"

    pin = op(kiln, {"op": "delivery_manifest_pin", "name": "v1"})
    manifest = op(kiln, {"op": "delivery_manifest_report"})
    assert manifest["manifest_current"] is True
    assert manifest["checksum"] == pin["checksum"]
    kiln.op({"op": "create", "primitive": "cube", "name": "Extra",
             "size": [1.0, 1.0, 1.0]})
    manifest = op(kiln, {"op": "delivery_manifest_report"})
    assert manifest["manifest_current"] is False
    assert manifest["checksum"] != pin["checksum"]


def test_color_vision_contrast_and_motion_repairs(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Red",
             "size": [1.0, 1.0, 1.0]})
    kiln.op({"op": "create", "primitive": "cube", "name": "Green",
             "size": [1.0, 1.0, 1.0]})
    kiln.op({"op": "set_material", "target": "Red",
             "albedo": [0.5, 0.0, 0.0]})
    kiln.op({"op": "set_material", "target": "Green",
             "albedo": [0.0, 0.25, 0.0]})
    cv = op(kiln, {"op": "color_vision_report"})
    assert cv["confusable_count"] == 1
    pair = cv["confusable_pairs"][0]
    assert pair["distance"] > 0.4
    assert pair["simulated_distance"] < 0.15
    repair = op(kiln, {"op": "color_vision_repair"})
    assert repair["confusable_before"] == 1
    assert repair["confusable_after"] == 0

    # Planted flash-rate clip: y alternates every frame.
    kiln.op({"op": "clip_create", "name": "Strobe"})
    for frame in range(1, 26):
        kiln.op({"op": "key", "target": "Red", "frame": frame,
                 "translation": [0, frame % 2, 0]})
    motion = op(kiln, {"op": "motion_safety_report"})
    assert motion["issue_count"] >= 1
    assert motion["worst_reversals_per_sec"] > 3.0
    fix = op(kiln, {"op": "motion_safety_repair"})
    assert fix["issues_after"] == 0
    assert fix["keys_removed"] > 0


def test_scale_plausibility_and_normalize(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Hero",
             "size": [2.0, 2.0, 2.0]})
    # Declared centimetres, reference a 1.8 m figure: the 2-unit
    # model measures 0.02 m — a unit error, caught by name.
    op(kiln, {"op": "delivery_profile_declare", "name": "figure",
              "platform": "web", "unit": "cm",
              "reference_height": 1.8})
    scale = op(kiln, {"op": "scale_plausibility_report",
                      "profile": "figure"})
    assert scale["height_metres"] == pytest.approx(0.02)
    assert scale["plausible"] is False
    assert scale["log10_deviation"] > 1.5
    norm = op(kiln, {"op": "scale_normalize", "profile": "figure"})
    assert norm["factor"] == pytest.approx(90.0)
    assert norm["height_after_metres"] == pytest.approx(1.8)
    scale = op(kiln, {"op": "scale_plausibility_report",
                      "profile": "figure"})
    assert scale["plausible"] is True
    units = op(kiln, {"op": "unit_consistency_report"})
    assert units["distinct_units"] == 1


def test_unknowns_refuse_by_name(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Hero",
             "size": [1.0, 1.0, 1.0]})
    with pytest.raises(OpFailed):
        kiln.op({"op": "delivery_profile_declare", "name": "x",
                 "platform": "toaster"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "license_declare", "license": "WTFPL-ish"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "alt_text_set", "node": "Ghost",
                 "text": "boo"})
    with pytest.raises(OpFailed):
        kiln.op({"op": "delivery_budget_report",
                 "profile": "nope"})
