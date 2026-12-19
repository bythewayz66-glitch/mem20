"""v7 slice 12 — motion tracking & masking domain.

Eighth audit-domain slice: the Blender gap audit's motion tracking
& masking domain (26 real gaps, 11 in the top-200) filled with
native instruments, not Blender's tools. Tracking-object CRUD,
stabilize membership toggles, marker placement gestures, clipboard
and editor verbs struck as rebranding (TODO.md). Kilnz already had
track_points/track_camera/track_validate; what survived judges the
stored track records (quality, coverage, outliers, stabilization
common-mode, bundle cloud) and declared polygon masks, with
clean/gap-fill/smooth/average repairs.
15 new own-design ops: 1408 -> 1408, AI-only 1123 -> 1138.

Acceptance: planted weak track, outlier jump, lost gap and
self-intersecting mask are named/refused; clean removes the weak
track, gap fill interpolates marked points, smoothing reduces
jitter, averaging measures deviation, stabilization removes
common-mode shake; refusals by name.
"""

from __future__ import annotations

import json

import pytest

from mem20kilnz.errors import OpFailed

OPS = (
    "track_record_list", "track_quality_report", "track_coverage_report",
    "track_outlier_report", "stabilization_report", "bundle_cloud_report",
    "mask_coverage_report", "tracking_domain_audit", "track_clean",
    "track_gap_fill", "track_smooth", "track_average_synthesize",
    "mask_declare", "mask_transform", "tracking_domain_repair_pass",
)


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _record():
    """Two good tracks drifting +2px/frame with shake, one weak track
    with a jump, low scores and a lost gap."""
    tracks = []
    for name, x0, y0 in [("a", 100.0, 80.0), ("b", 200.0, 90.0)]:
        pts = []
        for f in range(1, 13):
            shake = 0.4 if f % 2 else -0.4
            pts.append({"frame": f, "x": x0 + 2 * (f - 1) + shake,
                        "y": y0, "score": 0.95, "lost": False})
        tracks.append({"name": name, "points": pts,
                       "mean_score": 0.95, "lost_frames": 0})
    pts = []
    for f in range(1, 13):
        if f in (6, 7):
            pts.append({"frame": f, "x": 50.0, "y": 50.0,
                        "score": 0.0, "lost": True})
        else:
            jump = 40.0 if f == 10 else 0.0
            shake = 0.4 if f % 2 else -0.4
            pts.append({"frame": f, "x": 50.0 + (f - 1) + shake + jump,
                        "y": 50.0, "score": 0.4, "lost": False})
    tracks.append({"name": "weak", "points": pts,
                   "mean_score": 0.4, "lost_frames": 2})
    return {"width": 320, "height": 180, "frames": 12,
            "frame_numbers": list(range(1, 13)), "tracks": tracks}


def _seed(kiln, tmp_path):
    kiln.reset()
    path = tmp_path / "scene.json"
    kiln.save(str(path))
    doc = json.loads(path.read_text())
    # Find the seq state wherever the serializer puts it.
    def find_seq(node):
        if isinstance(node, dict):
            if "tracks" in node and "strips" in node:
                return node
            for v in node.values():
                r = find_seq(v)
                if r is not None:
                    return r
        return None
    seq = find_seq(doc)
    assert seq is not None, "seq state not in saved scene"
    seq["tracks"] = {"shot": _record()}
    path.write_text(json.dumps(doc))
    kiln.open(str(path))


def test_op_surface_is_1423(kiln):
    assert kiln.ping()["ops"] == 1593
    names = kiln.op_names()
    for name in OPS:
        assert name in names


def test_quality_coverage_outliers(kiln, tmp_path):
    _seed(kiln, tmp_path)
    lst = op(kiln, {"op": "track_record_list"})
    assert lst["record_count"] == 1
    assert lst["records"][0]["tracks"] == 3

    q = op(kiln, {"op": "track_quality_report", "track": "shot"})
    assert q["weak"] == ["weak"]
    weak = [t for t in q["tracks"] if t["name"] == "weak"][0]
    assert "low_mean_score" in weak["weak_reasons"]
    assert weak["lost"] == 2

    cov = op(kiln, {"op": "track_coverage_report", "track": "shot",
                    "min_points": 3})
    below = {b["frame"] for b in cov["frames_below_min"]}
    assert below == {6, 7}
    assert cov["healthy"] is False

    out = op(kiln, {"op": "track_outlier_report", "track": "shot"})
    frames = {(o["track"], o["frame"]) for o in out["outliers"]}
    assert ("weak", 10) in frames


def test_stabilization_and_bundle(kiln, tmp_path):
    _seed(kiln, tmp_path)
    op(kiln, {"op": "track_clean", "track": "shot"})  # drop weak track
    stab = op(kiln, {"op": "stabilization_report", "track": "shot"})
    assert stab["total_shake_px"] > 0
    assert stab["jitter_after_px"] < stab["jitter_before_px"]

    bundle = op(kiln, {"op": "bundle_cloud_report", "track": "shot",
                       "points3d": {"a": [0, 0, 0], "b": [2, 0, 0],
                                    "ghost": [0, 2, 0]}})
    assert bundle["points"] == 3
    assert bundle["centroid"] == pytest.approx([2 / 3, 2 / 3, 0])
    assert bundle["unmatched_points"] == ["ghost"]
    assert bundle["healthy"] is False


def test_clean_gapfill_smooth_average(kiln, tmp_path):
    _seed(kiln, tmp_path)
    filled = op(kiln, {"op": "track_gap_fill", "track": "shot"})
    assert filled["filled_points"] == 2

    cleaned = op(kiln, {"op": "track_clean", "track": "shot"})
    assert cleaned["removed_tracks"] == ["weak"]
    assert cleaned["tracks_after"] == 2

    smooth = op(kiln, {"op": "track_smooth", "track": "shot", "window": 3})
    assert smooth["jitter_after_px"] < smooth["jitter_before_px"]
    assert smooth["max_deviation_px"] > 0

    avg = op(kiln, {"op": "track_average_synthesize", "track": "shot",
                    "names": ["a", "b"], "into": "avg", "as": "mid"})
    assert avg["frames"] == 12
    assert avg["rms_deviation_px"] == pytest.approx(50.0, abs=1.0)
    lst = op(kiln, {"op": "track_record_list"})
    assert lst["record_count"] == 2


def test_masks_and_domain(kiln, tmp_path):
    _seed(kiln, tmp_path)
    m = op(kiln, {"op": "mask_declare", "name": "hero", "shape": "square",
                  "cx": 0.5, "cy": 0.5, "width": 0.4, "height": 0.2,
                  "feather": 0.05})
    assert m["area_fraction"] == pytest.approx(0.08)
    assert m["healthy"] is True

    with pytest.raises(OpFailed):
        kiln.op({"op": "mask_declare", "name": "hero", "shape": "square"})
    with pytest.raises(OpFailed):  # bowtie self-intersects
        kiln.op({"op": "mask_declare", "name": "bow",
                 "points": [[0.1, 0.1], [0.9, 0.9], [0.9, 0.1], [0.1, 0.9]]})

    t = op(kiln, {"op": "mask_transform", "mask": "hero", "scale": 0.5})
    assert t["area_after"] == pytest.approx(t["area_before"] / 4)
    with pytest.raises(OpFailed):  # leaves frame
        kiln.op({"op": "mask_transform", "mask": "hero", "dx": 0.9})

    cov = op(kiln, {"op": "mask_coverage_report"})
    assert cov["mask_count"] == 1 and cov["healthy"] is True

    audit = op(kiln, {"op": "tracking_domain_audit"})
    assert audit["healthy"] is False and audit["weak_tracks"] == 1
    repair = op(kiln, {"op": "tracking_domain_repair_pass"})
    assert repair["issues_after"] < repair["issues_before"]


def test_refusals_by_name(kiln, tmp_path):
    _seed(kiln, tmp_path)
    for payload in [
        {"op": "track_quality_report", "track": "nope"},
        {"op": "track_quality_report"},
        {"op": "track_smooth", "track": "shot", "window": 4},
        {"op": "track_average_synthesize", "track": "shot",
         "names": ["a"], "into": "x"},
        {"op": "track_average_synthesize", "track": "shot",
         "names": ["a", "ghost"], "into": "x"},
        {"op": "bundle_cloud_report", "points3d": {"a": [0, 0]}},
        {"op": "mask_coverage_report", "mask": "nope"},
        {"op": "mask_declare", "name": "m",
         "points": [[0, 0], [2, 0], [0, 1]]},
    ]:
        with pytest.raises(OpFailed):
            kiln.op(payload)
