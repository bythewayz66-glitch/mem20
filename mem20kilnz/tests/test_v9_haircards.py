"""v9 slice 1 — hair cards: generation + alpha rendering.

v8 slice 11 judged alpha-card readiness and solved the shared
alpha-mask material, but nothing generated card geometry and the
preview rasteriser never sampled texture alpha. This slice: declared
guide strands become flat tapered strips in one mesh node
(hair_card_generate_solve), strand-direction UV flow and seam phase
are measured (hair_card_uv_report), and alpha coverage is counted in
isolated renders against the forced-opaque footprint
(hair_card_render_verify) — the software renderer now discards
mask fragments below cutoff and composites blend fragments.
3 new own-design ops: 1590 -> 1593, AI-only 1320 -> 1323.

Acceptance: planted guide set -> card count/area exact, UV flow
alignment ~1 (rotated UVs named), planted half-alpha checker ->
render coverage ~0.5 within tolerance with transparent gaps
counted, declared-coverage mismatch named outside tolerance,
refusals by name.
"""

from __future__ import annotations

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "hair_card_generate_solve", "hair_card_uv_report",
    "hair_card_render_verify",
)

GUIDES = [
    [[-0.3, 1.0, 0.0], [-0.32, 0.5, 0.05], [-0.3, 0.0, 0.1]],
    [[0.0, 1.0, 0.0], [0.02, 0.5, 0.05], [0.0, 0.0, 0.1]],
    [[0.3, 1.0, 0.0], [0.32, 0.5, 0.05], [0.3, 0.0, 0.1]],
]


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _cards(kiln):
    kiln.op({"op": "new"})
    return op(kiln, {"op": "hair_card_generate_solve",
                     "name": "HairCards", "guides": GUIDES,
                     "width": 0.2, "taper": 0.5})


def test_op_surface(kiln):
    assert kiln.ping()["ops"] == 1593
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_generate_exact_count_area_taper(kiln):
    gen = _cards(kiln)
    assert gen["card_count"] == 3
    assert gen["segment_count"] == 6
    assert gen["triangle_count"] == 12
    assert gen["node_count"] == 1
    assert gen["root_width"] == pytest.approx(0.2)
    assert gen["tip_width"] == pytest.approx(0.1)
    # Each guide is ~1.01 long; trapezoid area per card is
    # mean width (0.15) x length, three cards.
    assert gen["guide_length_mean"] == pytest.approx(1.01, abs=0.02)
    assert gen["total_area"] == pytest.approx(
        3 * 0.15 * gen["guide_length_mean"], rel=0.05)
    assert gen["alpha_mode_after"] == "mask"
    assert gen["remaining_blockers"]  # no texture invented
    census = op(kiln, {"op": "strand_census_report",
                       "prefix": "HairCards"})
    assert census["strand_count"] == 1
    assert census["total_triangles"] == 12
    with pytest.raises(OpFailed, match="already exists"):
        kiln.op({"op": "hair_card_generate_solve", "name": "HairCards",
                 "guides": GUIDES})


def test_generate_straight_guide_area_exact(kiln):
    kiln.op({"op": "new"})
    gen = op(kiln, {"op": "hair_card_generate_solve",
                    "name": "OneCard",
                    "guides": [[[0, 1, 0], [0, 0, 0]]],
                    "width": 0.4, "taper": 0.5})
    # Trapezoid: (0.4 + 0.2) / 2 x 1.0 = 0.3 exactly.
    assert gen["total_area"] == pytest.approx(0.3, abs=1e-6)
    assert gen["guide_length_total"] == pytest.approx(1.0)


def test_uv_report_flow_and_bounds(kiln):
    _cards(kiln)
    uv = op(kiln, {"op": "hair_card_uv_report", "prefix": "HairCards"})
    assert uv["triangles"] == 12
    assert uv["triangles_with_uv"] == 12
    assert uv["u_min"] == pytest.approx(0.0)
    assert uv["u_max"] == pytest.approx(1.0)
    assert uv["v_min"] == pytest.approx(0.0)
    assert uv["v_max"] == pytest.approx(1.0)
    assert uv["v_flow_alignment"] > 0.95
    assert uv["degenerate_uv_triangles"] == 0
    assert uv["healthy"] is True


def test_render_verify_half_alpha_checker(kiln):
    _cards(kiln)
    # Half the texels transparent: checker cells alternate alpha.
    kiln.op({"op": "texture_create", "name": "HairAlpha",
             "kind": "checker", "size": 64, "cells": 2,
             "colors": [[0.2, 0.1, 0.05, 1.0], [0.2, 0.1, 0.05, 0.0]]})
    kiln.op({"op": "set_texture", "target": "HairCards",
             "slot": "base_color", "texture": "HairAlpha"})
    ready = op(kiln, {"op": "hair_card_readiness_report",
                      "prefix": "HairCards"})
    assert "no_base_texture" not in ready["blockers"]
    verify = op(kiln, {"op": "hair_card_render_verify",
                       "prefix": "HairCards",
                       "width": 256, "height": 256})
    assert verify["footprint_pixels"] > 100
    assert verify["transparent_gap_pixels"] > 0
    assert verify["declared_texel_coverage"] == pytest.approx(0.5)
    assert verify["alpha_coverage"] == pytest.approx(0.5, abs=0.08)
    assert verify["within_tolerance"] is True
    # A declared coverage the render does not meet is named, not
    # silently passed.
    mismatch = op(kiln, {"op": "hair_card_render_verify",
                         "prefix": "HairCards",
                         "declared_coverage": 0.95,
                         "tolerance": 0.05})
    assert mismatch["within_tolerance"] is False
    assert mismatch["deviation"] > 0.3


def test_render_verify_opaque_texture_full_coverage(kiln):
    _cards(kiln)
    kiln.op({"op": "texture_create", "name": "HairSolid",
             "kind": "checker", "size": 64, "cells": 2,
             "colors": [[0.2, 0.1, 0.05], [0.3, 0.15, 0.08]]})
    kiln.op({"op": "set_texture", "target": "HairCards",
             "slot": "base_color", "texture": "HairSolid"})
    verify = op(kiln, {"op": "hair_card_render_verify",
                       "prefix": "HairCards"})
    assert verify["alpha_coverage"] == pytest.approx(1.0, abs=0.02)
    assert verify["transparent_gap_pixels"] == 0


def test_refusals_by_name(kiln):
    kiln.op({"op": "new"})
    for payload, needle in [
        ({"op": "hair_card_generate_solve", "name": "X"}, "guides"),
        ({"op": "hair_card_generate_solve", "name": "X",
          "guides": [[[0, 0, 0]]]}, "at least 2 points"),
        ({"op": "hair_card_generate_solve", "name": "X",
          "guides": [[[0, 0, 0], [0, 0, 0]]]}, "duplicates"),
        ({"op": "hair_card_generate_solve", "name": "X",
          "guides": GUIDES, "width": 0}, "width"),
        ({"op": "hair_card_generate_solve", "name": "X",
          "guides": GUIDES, "taper": 1.5}, "taper"),
        ({"op": "hair_card_uv_report", "prefix": "Ghost"},
         "no card nodes"),
        ({"op": "hair_card_render_verify", "prefix": "Ghost"},
         "no card nodes"),
    ]:
        with pytest.raises(OpFailed, match=needle):
            kiln.op(payload)
    # Cards without a texture: verify refuses by name.
    _cards(kiln)
    with pytest.raises(OpFailed, match="no base-colour texture"):
        kiln.op({"op": "hair_card_render_verify",
                 "prefix": "HairCards"})


def test_dsl_verbs_reach_ops(kiln):
    _cards(kiln)
    kiln.command("hair_card_uv_report HairCards")
    # Generate via DSL names the node; guides are JSON-declared, so
    # the bare verb refuses by name rather than inventing guides.
    with pytest.raises(OpFailed, match="guides"):
        kiln.command("hair_card_generate_solve OtherCards")
