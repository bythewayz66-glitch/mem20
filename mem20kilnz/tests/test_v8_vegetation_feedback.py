"""v8 slice 2 — vegetation feedback (measured light/space).

Growth responds to measured light and space, deterministically:
vegetation_light_report raycasts a cosine-weighted golden-spiral
hemisphere from every alive terminal branch end against real
scene triangles (own plant excluded, other plants and all other
geometry block, main blocker named) and measures crowding as
the distance to the nearest other-plant branch segment.
vegetation_growth_step / vegetation_grove_growth_step elongate
terminals by species height-curve base * light_factor (measured
sky vs declared species shade_tolerance) * space_factor
(measured crowding over a declared crowding radius), bend
growth toward the mean unblocked-ray direction (phototropism),
suppress terminals below the declared shade/crowding thresholds
by name with declared leaf loss, and recompute leaf counts from
new length * measured sky. Grove steps measure every plant
before moving any (fair competition). Measured occlusion and
crowding, declared species response — not a botanical
simulation.

Acceptance: identical oaks, one under a planted blocker box,
diverge measurably (sky, extension, height, leaves, suppressed
named with reason shade and blocker named); a crowded pair is
suppressed by crowding where a spaced pair extends; grove step
competition (crowded grove extends less than spaced grove,
per-plant summaries); deterministic replay byte-identical;
refusals by name (unknown plant, steps 0/51, years <= 0,
thresholds out of range, ungrown plant, empty grove).
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

FEEDBACK_OPS = ("vegetation_light_report", "vegetation_growth_step",
                "vegetation_grove_growth_step")


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _oak(kiln, name="Oak1", position=(0, 0, 0), seed=7):
    op(kiln, {"op": "vegetation_declare", "name": name,
              "species": "oak", "biome": "temperate",
              "season": "summer", "age_years": 12, "seed": seed,
              "position": list(position)})
    return op(kiln, {"op": "vegetation_grow", "plant": name})


def _shaded_scene(kiln):
    """One oak under a planted blocker box overhead."""
    kiln.reset()
    grown = _oak(kiln)
    kiln.op({"op": "create", "primitive": "box", "name": "Blocker",
             "size": [40, 1, 40],
             "translation": [0, grown["height"] + 1.0, 0]})
    return grown


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1463
    names = kiln.op_names()
    for name in FEEDBACK_OPS:
        assert name in names


def test_light_report_open_sky_vs_blocker(kiln):
    kiln.reset()
    _oak(kiln)
    open_sky = op(kiln, {"op": "vegetation_light_report",
                         "plant": "Oak1"})
    assert open_sky["terminals"] > 0
    assert open_sky["mean_sky_fraction"] == pytest.approx(1.0)
    assert open_sky["shaded_terminals"] == 0
    assert open_sky["main_blocker"] is None
    assert open_sky["min_crowding_distance"] is None
    assert open_sky["shade_tolerance_declared"] == pytest.approx(0.35)

    _shaded_scene(kiln)
    shaded = op(kiln, {"op": "vegetation_light_report",
                       "plant": "Oak1"})
    assert shaded["mean_sky_fraction"] < 0.05
    assert shaded["min_sky_fraction"] < 0.05
    assert shaded["shaded_terminals"] == shaded["terminals"]
    assert shaded["main_blocker"] == "Blocker"
    for term in shaded["terminals_detail"]:
        assert term["shaded"] is True
        assert term["main_blocker"] == "Blocker"
        assert term["blocked_rays"] > 0


def test_shaded_and_unshaded_identical_plants_diverge(kiln):
    kiln.reset()
    _oak(kiln)
    lit = op(kiln, {"op": "vegetation_growth_step", "plant": "Oak1",
                    "steps": 5, "years_per_step": 1})
    assert lit["suppressed_terminals"] == 0
    assert lit["extended_terminals"] > 0
    assert lit["after"]["height"] > lit["before"]["height"]
    assert lit["after"]["estimated_leaves"] > \
        lit["before"]["estimated_leaves"]
    assert lit["after"]["age_years"] == \
        pytest.approx(lit["before"]["age_years"] + 5)
    assert lit["mean_bend_deg"] > 0  # phototropism toward open sky

    _shaded_scene(kiln)
    dark = op(kiln, {"op": "vegetation_growth_step", "plant": "Oak1",
                     "steps": 5, "years_per_step": 1})
    # Same plant, same seed: only the measured light differs.
    assert dark["before"]["height"] == \
        pytest.approx(lit["before"]["height"])
    assert dark["before"]["mean_sky_fraction"] < 0.05
    assert dark["extended_terminals"] == 0
    assert dark["suppressed_terminals"] > 0
    assert all(e["reason"] == "shade" for e in dark["suppressed"])
    assert all(e["main_blocker"] == "Blocker"
               for e in dark["suppressed"])
    assert dark["after"]["height"] == \
        pytest.approx(dark["before"]["height"])
    assert dark["after"]["height"] < lit["after"]["height"]
    assert dark["extension_total"] < lit["extension_total"]
    assert dark["after"]["estimated_leaves"] < \
        dark["before"]["estimated_leaves"]
    assert dark["after"]["estimated_leaves"] < \
        lit["after"]["estimated_leaves"]


def test_crowded_pair_suppressed_vs_spaced(kiln):
    def pair(spacing):
        kiln.reset()
        _oak(kiln, "OakA", (0, 0, 0))
        _oak(kiln, "OakB", (spacing, 0, 0))
        report = op(kiln, {"op": "vegetation_light_report",
                           "plant": "OakA"})
        grown = op(kiln, {"op": "vegetation_growth_step",
                          "plant": "OakA", "steps": 3,
                          "years_per_step": 1})
        return report, grown

    crowded_report, crowded = pair(1.0)
    assert crowded_report["min_crowding_distance"] < 0.5
    assert crowded_report["crowded_terminals"] > 0
    assert crowded["suppressed_terminals"] > 0
    assert any(e["reason"] == "crowding"
               for e in crowded["suppressed"])
    assert all(e["nearest_plant"] == "OakB"
               for e in crowded["suppressed"]
               if e["reason"] == "crowding")

    spaced_report, spaced = pair(40.0)
    assert spaced_report["min_crowding_distance"] > 10
    assert spaced_report["crowded_terminals"] == 0
    assert spaced["suppressed_terminals"] == 0
    assert spaced["extension_total"] > crowded["extension_total"]
    assert spaced["after"]["height"] > crowded["after"]["height"]


def test_grove_step_competition(kiln):
    def grove(spacing):
        kiln.reset()
        _oak(kiln, "OakA", (0, 0, 0))
        _oak(kiln, "OakB", (spacing, 0, 0), seed=11)
        return op(kiln, {"op": "vegetation_grove_growth_step",
                         "steps": 3, "years_per_step": 1})

    crowded = grove(1.0)
    assert crowded["plant_count"] == 2
    assert crowded["suppressed_terminals"] > 0
    for plant in crowded["plants"]:
        assert plant["after"]["age_years"] == \
            pytest.approx(plant["before"]["age_years"] + 3)
        assert plant["suppressed_terminals"] > 0
        assert plant["suppressed"]
    spaced = grove(40.0)
    assert spaced["suppressed_terminals"] == 0
    crowded_ext = sum(p["extension_total"] for p in crowded["plants"])
    spaced_ext = sum(p["extension_total"] for p in spaced["plants"])
    assert spaced_ext > crowded_ext


def test_deterministic_replay(kiln):
    def run():
        _shaded_scene(kiln)
        _oak(kiln, "OakB", (3.0, 0, 0), seed=11)
        return op(kiln, {"op": "vegetation_grove_growth_step",
                         "steps": 4, "years_per_step": 0.5})

    first = run()
    second = run()
    assert first == second


def test_refusals_by_name(kiln):
    kiln.reset()
    with pytest.raises(OpFailed, match="no plants"):
        kiln.op({"op": "vegetation_grove_growth_step"})
    _oak(kiln)
    for payload, match in [
        ({"op": "vegetation_light_report", "plant": "Nope"},
         "no plant named 'Nope'"),
        ({"op": "vegetation_growth_step", "plant": "Nope"},
         "no plant named 'Nope'"),
        ({"op": "vegetation_light_report", "plant": "Oak1",
          "shade_threshold": 1.5}, "shade_threshold"),
        ({"op": "vegetation_light_report", "plant": "Oak1",
          "shade_threshold": -0.1}, "shade_threshold"),
        ({"op": "vegetation_growth_step", "plant": "Oak1",
          "steps": 0}, "steps"),
        ({"op": "vegetation_growth_step", "plant": "Oak1",
          "steps": 51}, "steps"),
        ({"op": "vegetation_growth_step", "plant": "Oak1",
          "years_per_step": 0}, "years_per_step"),
        ({"op": "vegetation_growth_step", "plant": "Oak1",
          "years_per_step": -2}, "years_per_step"),
        ({"op": "vegetation_growth_step", "plant": "Oak1",
          "phototropism": 2}, "phototropism"),
        ({"op": "vegetation_growth_step", "plant": "Oak1",
          "crowding_radius": 0}, "crowding_radius"),
        ({"op": "vegetation_grove_growth_step", "steps": 0},
         "steps"),
    ]:
        with pytest.raises(OpFailed, match=match):
            kiln.op(payload)
    # Ungrown plant refused, and a grove containing one refuses
    # before mutating the grown plant.
    op(kiln, {"op": "vegetation_declare", "name": "Sapling",
              "species": "birch", "biome": "temperate",
              "position": [20, 0, 0]})
    with pytest.raises(OpFailed, match="not grown"):
        kiln.op({"op": "vegetation_light_report", "plant": "Sapling"})
    with pytest.raises(OpFailed, match="not grown"):
        kiln.op({"op": "vegetation_growth_step", "plant": "Sapling"})
    before = op(kiln, {"op": "vegetation_inspect", "plant": "Oak1"})
    with pytest.raises(OpFailed, match="not grown"):
        kiln.op({"op": "vegetation_grove_growth_step"})
    after = op(kiln, {"op": "vegetation_inspect", "plant": "Oak1"})
    assert after["age_years"] == before["age_years"]
    assert after["height"] == before["height"]
