"""v6 slice 3 — audio-reactive & performance.

34 new own-design ops: 988 -> 1022, AI-only 718 -> 752 of 1,000.
Declared phoneme/beat/envelope/dialogue tracks are scene data;
WAV analysis is measured from real samples; lip-sync offset,
off-beat accents and expression asymmetry are measured against
the declared tracks and repaired with before/after numbers.

Acceptance: planted lip-sync offset + off-beat accents caught by
name with numbers, repairs measurably improve; expression
asymmetry caught and repaired.
"""

from __future__ import annotations

import math
import struct

import pytest

from mem20kilnz.errors import OpFailed

AUDIO_OPS = (
    "audio_track_list", "audio_track_inspect", "audio_envelope_report",
    "audio_beat_report", "lip_sync_report", "lip_sync_offset_report",
    "viseme_coverage_report", "beat_alignment_report",
    "expression_report", "expression_asymmetry_report",
    "expression_readability_report", "expression_combination_report",
    "performance_timing_report", "dialogue_overlap_report",
    "reaction_timing_report", "envelope_correlation_report",
    "performance_audit", "performance_gate",
    "audio_track_declare", "audio_track_remove", "audio_track_copy",
    "audio_wav_analyze", "viseme_preset_apply", "lip_sync_bake",
    "lip_sync_repair", "beat_accent_add", "beat_snap_repair",
    "expression_preset_apply", "expression_symmetry_repair",
    "expression_blend_repair", "envelope_drive_bake",
    "performance_retime", "reaction_add", "performance_repair_pass",
)

PHONEMES = [
    {"time": 0.0, "duration": 0.2, "label": "M"},
    {"time": 0.2, "duration": 0.3, "label": "AA"},
    {"time": 0.5, "duration": 0.2, "label": "T"},
    {"time": 0.7, "duration": 0.3, "label": "IY"},
    {"time": 1.0, "duration": 0.2, "label": "P"},
    {"time": 1.2, "duration": 0.4, "label": "OW"},
    {"time": 1.6, "duration": 0.2, "label": "SIL"},
]


def op(kiln, payload):
    return kiln.op(payload)["data"]


def _head(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [0.4, 0.5, 0.4]})
    op(kiln, {"op": "viseme_preset_apply", "target": "Head"})
    kiln.op({"op": "clip_create", "name": "Talk"})
    op(kiln, {"op": "audio_track_declare", "name": "Line",
              "kind": "phoneme", "fps": 24, "events": PHONEMES})


def test_op_surface_is_1124(kiln):
    assert kiln.ping()["ops"] == 1590
    names = kiln.op_names()
    for name in AUDIO_OPS:
        assert name in names


def test_acceptance_lip_sync_offset_caught_and_repaired(kiln):
    _head(kiln)
    cov = op(kiln, {"op": "viseme_coverage_report", "track": "Line",
                    "target": "Head"})
    assert cov["coverage"] == 1.0
    assert cov["missing"] == []
    baked = op(kiln, {"op": "lip_sync_bake", "track": "Line",
                      "clip": "Talk", "target": "Head"})
    assert baked["events_baked"] == len(PHONEMES)
    good = op(kiln, {"op": "lip_sync_report", "track": "Line",
                     "clip": "Talk", "target": "Head"})
    assert good["offset_frames"] == 0
    assert good["score"] > 0.8

    # Planted defect: mouth 5 frames late.
    op(kiln, {"op": "performance_retime", "clip": "Talk",
              "shift_frames": 5})
    bad = op(kiln, {"op": "lip_sync_offset_report", "track": "Line",
                    "clip": "Talk", "target": "Head"})
    assert bad["offset_frames"] == 5
    assert bad["direction"] == "mouth_late"
    assert bad["offset_ms"] == pytest.approx(5 * 1000 / 24, rel=0.01)

    fixed = op(kiln, {"op": "lip_sync_repair", "track": "Line",
                      "clip": "Talk", "target": "Head"})
    assert fixed["shift_frames"] == -5
    assert fixed["after"]["offset_frames"] == 0
    assert fixed["after"]["mae"] < fixed["before"]["mae"]
    assert fixed["after"]["score"] > fixed["before"]["score"]


def test_acceptance_off_beat_accents_caught_and_snapped(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Body",
             "size": [0.3, 0.3, 0.3]})
    kiln.op({"op": "clip_create", "name": "Dance"})
    beats = [{"time": t, "label": "beat"} for t in (0.0, 0.5, 1.0, 1.5)]
    op(kiln, {"op": "audio_track_declare", "name": "Music",
              "kind": "beat", "fps": 24, "events": beats})
    report = op(kiln, {"op": "audio_beat_report", "track": "Music"})
    assert report["bpm"] == pytest.approx(120.0)
    # Accents planted 3 frames after every beat (frames 4,16,28,40
    # vs beats at 1,13,25,37).
    for frame in (4, 16, 28, 40):
        kiln.op({"op": "key", "target": "Body", "frame": frame,
                 "translation": [0, 0.2, 0]})
    align = op(kiln, {"op": "beat_alignment_report", "track": "Music",
                      "clip": "Dance", "target": "Body"})
    assert align["on_beat_fraction"] == 0.0
    assert align["mean_abs_error_frames"] == pytest.approx(3.0)
    assert len(align["off_beat"]) == 4

    snapped = op(kiln, {"op": "beat_snap_repair", "track": "Music",
                        "clip": "Dance", "target": "Body"})
    assert snapped["snapped"] == 4
    assert snapped["after"]["on_beat_fraction"] == 1.0
    assert snapped["after"]["mean_abs_error_frames"] == 0.0


def test_acceptance_expression_asymmetry_caught_and_repaired(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "sphere", "name": "Head",
             "size": [0.4, 0.5, 0.4]})
    op(kiln, {"op": "expression_preset_apply", "target": "Head",
              "emotion": "joy"})
    read = op(kiln, {"op": "expression_readability_report",
                     "target": "Head", "emotion": "joy"})
    assert read["nearest_emotion"] == "joy"
    assert read["reads_as_intended"] is True
    # Planted asymmetry: left smile only.
    kiln.op({"op": "shape", "name": "smile_R", "value": 0.1})
    asym = op(kiln, {"op": "expression_asymmetry_report",
                     "target": "Head"})
    assert asym["pairs"] >= 5
    assert asym["max_asymmetry"] == pytest.approx(0.8, abs=0.01)
    assert asym["worst"][0]["shape"] == "smile"

    fixed = op(kiln, {"op": "expression_symmetry_repair",
                      "target": "Head"})
    assert fixed["after_mean_asymmetry"] == pytest.approx(0.0, abs=1e-6)
    assert fixed["before_mean_asymmetry"] > 0


def test_wav_analysis_measured_envelope_and_onsets(kiln, tmp_path):
    kiln.reset()
    rate = 8000
    samples = []
    for i in range(rate):  # 1 s: silence, burst, silence, burst
        t = i / rate
        loud = (0.2 <= t < 0.4) or (0.6 <= t < 0.8)
        samples.append(int(12000 * math.sin(2 * math.pi * 440 * t))
                       if loud else 0)
    path = tmp_path / "line.wav"
    data = b"".join(struct.pack("<h", s) for s in samples)
    header = (b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
              + b"fmt " + struct.pack("<IHHIIHH", 16, 1, 1, rate,
                                      rate * 2, 2, 16)
              + b"data" + struct.pack("<I", len(data)))
    path.write_bytes(header + data)
    out = op(kiln, {"op": "audio_wav_analyze", "path": str(path),
                    "name": "LineEnv"})
    assert out["sample_rate"] == rate
    assert out["duration_s"] == pytest.approx(1.0)
    assert out["onsets"] == 2
    env = op(kiln, {"op": "audio_envelope_report", "track": "LineEnv"})
    assert env["peak"] == pytest.approx(1.0)
    assert env["onset_count"] == 2
    # Refusals are named, never faked.
    bad = tmp_path / "not.wav"
    bad.write_bytes(b"hello world, not audio at all........")
    with pytest.raises(OpFailed, match="not a RIFF/WAVE"):
        kiln.op({"op": "audio_wav_analyze", "path": str(bad)})


def test_dialogue_timing_overlap_and_gate(kiln):
    _head(kiln)
    op(kiln, {"op": "lip_sync_bake", "track": "Line", "clip": "Talk",
              "target": "Head"})
    op(kiln, {"op": "audio_track_declare", "name": "Script",
              "kind": "dialogue", "fps": 24, "events": [
                  {"time": 0.0, "duration": 1.0, "label": "Gabe"},
                  {"time": 0.8, "duration": 1.0, "label": "Jammee"},
                  {"time": 3.5, "duration": 0.5, "label": "Gabe"},
              ]})
    timing = op(kiln, {"op": "performance_timing_report",
                       "track": "Script"})
    assert timing["overlaps"] == 1
    assert timing["hold_count"] == 1
    overlap = op(kiln, {"op": "dialogue_overlap_report",
                        "track": "Script"})
    assert overlap["overlap_count"] == 1
    assert overlap["total_overlap_s"] == pytest.approx(0.2)
    gate = op(kiln, {"op": "performance_gate", "track": "Line",
                     "clip": "Talk", "target": "Head"})
    assert "lip_sync" in gate["sections"]
    assert gate["total"] >= 1
    # Unknown phonemes refuse by name at declare time.
    with pytest.raises(OpFailed, match="unknown phoneme"):
        kiln.op({"op": "audio_track_declare", "name": "Bad",
                 "kind": "phoneme",
                 "events": [{"time": 0, "duration": 0.1,
                             "label": "ZZZ"}]})


def test_envelope_drive_correlation(kiln):
    kiln.reset()
    kiln.op({"op": "create", "primitive": "cube", "name": "Lamp",
             "size": [0.2, 0.2, 0.2]})
    kiln.op({"op": "clip_create", "name": "Pulse"})
    samples = [0.5 + 0.5 * math.sin(i / 5.0) for i in range(100)]
    op(kiln, {"op": "audio_track_declare", "name": "Env",
              "kind": "envelope", "fps": 24, "sample_interval": 0.04,
              "samples": samples})
    baked = op(kiln, {"op": "envelope_drive_bake", "track": "Env",
                      "clip": "Pulse", "target": "Lamp", "scale": 1.0})
    assert baked["keys_added"] > 10
    assert baked["correlation"] > 0.95
