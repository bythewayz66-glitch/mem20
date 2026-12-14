#pragma once

// v6 slice 3 — audio-reactive & performance: performance judged
// against the sound, with numbers.
//
// What existed: clips/tracks/keys, morph weights tracks, motion
// quality judgement (v6 slice 1), sequencer strips. Nothing knew
// what a phoneme was, whether the mouth matched the dialogue,
// whether motion accents landed on the beat, or whether an
// expression read as the emotion it claimed. An agent could key a
// talking head and hope it synced.
//
// This slice is that layer, own-design and agent-native: Blender
// has sound strips and shape keys for humans; it has no op that
// measures lip-sync offset in frames against a phoneme track, names
// the off-beat accent, scores expression readability against a
// declared emotion model, or gates a performance on those numbers.
//
// Audio input honesty: tracks are DECLARED data supplied by the
// agent (phoneme timing, beat times, envelope samples, dialogue
// cues) — the engine does not transcribe speech and never claims
// to. audio_wav_analyze parses a real WAV file (PCM 8/16/24/32 and
// float32, mono-mixed) and derives a measured RMS envelope and
// onset times from the samples; compressed/unknown formats refuse
// by name. No fake audio analysis anywhere.
//
// Measurement model (stated, deterministic): phonemes map to 14
// visemes (rest, bilabial, labiodental, dental, alveolar,
// sibilant, postalveolar, velar, lateral, rhotic, rounded, open,
// spread, round_open), each with a declared mouth-aperture value in
// [0,1]. Lip-sync samples the clip's morph-weights track aperture
// (shape-key weights x viseme aperture) against the phoneme track's
// expected aperture per frame; offset is the integer frame shift in
// [-12,12] minimizing mean absolute error. Beat accents are
// keyframes on the target track (or every track); alignment error
// is frames to the nearest declared beat. Expression readability is
// distance from the live shape-value vector to declared emotion
// prototypes over canonical shape names — a stated model, not a
// perception claim. Asymmetry pairs _L/_R (or .L/.R, left_/right_)
// shape keys. Envelope correlation is Pearson r between declared
// envelope samples and a sampled channel. Declared tracks are scene
// state (audio_tracks), serialized in scene JSON so save/load,
// undo and the journal round-trip them; Scene layout changed, so
// deploy needs a clean rebuild.
//
// Read-only: audio_track_list, audio_track_inspect,
//   audio_envelope_report, audio_beat_report, lip_sync_report,
//   lip_sync_offset_report, viseme_coverage_report,
//   beat_alignment_report, expression_report,
//   expression_asymmetry_report, expression_readability_report,
//   expression_combination_report, performance_timing_report,
//   dialogue_overlap_report, reaction_timing_report,
//   envelope_correlation_report, performance_audit,
//   performance_gate.
// Mutating: audio_track_declare, audio_track_remove,
//   audio_track_copy, audio_wav_analyze, viseme_preset_apply,
//   lip_sync_bake, lip_sync_repair, beat_accent_add,
//   beat_snap_repair, expression_preset_apply,
//   expression_symmetry_repair, expression_blend_repair,
//   envelope_drive_bake, performance_retime, reaction_add,
//   performance_repair_pass.

#include "../core/math.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;

/// One declared audio event: a phoneme, a beat, or a dialogue cue.
/// Times are seconds from track start; `value` carries beat
/// strength / cue emphasis where declared.
struct AudioEvent {
    double time = 0;
    double duration = 0;
    std::string label;
    double value = 1.0;
};

/// A declared audio track (v6 slice 3). kind is phoneme | beat |
/// envelope | dialogue. Envelope tracks carry `samples` (amplitude
/// in [0,1]) at `sample_interval` seconds; the other kinds carry
/// `events`. `source` records provenance ("declared" or the WAV
/// path analysed) so a measured track is never confused with a
/// declared one.
struct AudioTrack {
    std::string name;
    std::string kind;
    double fps = 24.0;
    std::vector<AudioEvent> events;
    std::vector<double> samples;
    double sample_interval = 0.01;
    std::string source = "declared";
};

nlohmann::json audio_tracks_to_json(const std::vector<AudioTrack>& tracks);
void audio_tracks_from_json(const nlohmann::json& j,
                            std::vector<AudioTrack>& tracks);

struct AudioResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

AudioResult audio_track_list_op(Scene& s, const nlohmann::json& op);
AudioResult audio_track_inspect_op(Scene& s, const nlohmann::json& op);
AudioResult audio_envelope_report_op(Scene& s, const nlohmann::json& op);
AudioResult audio_beat_report_op(Scene& s, const nlohmann::json& op);
AudioResult lip_sync_report_op(Scene& s, const nlohmann::json& op);
AudioResult lip_sync_offset_report_op(Scene& s, const nlohmann::json& op);
AudioResult viseme_coverage_report_op(Scene& s, const nlohmann::json& op);
AudioResult beat_alignment_report_op(Scene& s, const nlohmann::json& op);
AudioResult expression_report_op(Scene& s, const nlohmann::json& op);
AudioResult expression_asymmetry_report_op(Scene& s, const nlohmann::json& op);
AudioResult expression_readability_report_op(Scene& s, const nlohmann::json& op);
AudioResult expression_combination_report_op(Scene& s, const nlohmann::json& op);
AudioResult performance_timing_report_op(Scene& s, const nlohmann::json& op);
AudioResult dialogue_overlap_report_op(Scene& s, const nlohmann::json& op);
AudioResult reaction_timing_report_op(Scene& s, const nlohmann::json& op);
AudioResult envelope_correlation_report_op(Scene& s, const nlohmann::json& op);
AudioResult performance_audit_op(Scene& s, const nlohmann::json& op);
AudioResult performance_gate_op(Scene& s, const nlohmann::json& op);
AudioResult audio_track_declare_op(Scene& s, const nlohmann::json& op);
AudioResult audio_track_remove_op(Scene& s, const nlohmann::json& op);
AudioResult audio_track_copy_op(Scene& s, const nlohmann::json& op);
AudioResult audio_wav_analyze_op(Scene& s, const nlohmann::json& op);
AudioResult viseme_preset_apply_op(Scene& s, const nlohmann::json& op);
AudioResult lip_sync_bake_op(Scene& s, const nlohmann::json& op);
AudioResult lip_sync_repair_op(Scene& s, const nlohmann::json& op);
AudioResult beat_accent_add_op(Scene& s, const nlohmann::json& op);
AudioResult beat_snap_repair_op(Scene& s, const nlohmann::json& op);
AudioResult expression_preset_apply_op(Scene& s, const nlohmann::json& op);
AudioResult expression_symmetry_repair_op(Scene& s, const nlohmann::json& op);
AudioResult expression_blend_repair_op(Scene& s, const nlohmann::json& op);
AudioResult envelope_drive_bake_op(Scene& s, const nlohmann::json& op);
AudioResult performance_retime_op(Scene& s, const nlohmann::json& op);
AudioResult reaction_add_op(Scene& s, const nlohmann::json& op);
AudioResult performance_repair_pass_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
