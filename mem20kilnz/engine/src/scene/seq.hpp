#pragma once

// P14 — Sequencer + motion tracking (v4.0 slice 7).
//
// What already existed before this slice, and is NOT rebuilt here:
// NLA strips / drivers / easing / anim_bake (P6, clip-level timeline),
// Family L keyframe sheets, GP buffers, MJPEG novel-view video, AV
// sync and temporal scores (P13 slice 12), factory_shot (P17), and
// the software renderer + compositing passes (P11). None of that is
// an edit: there was no timeline of shots with in/out points,
// channels, transitions and a cut list, and nothing tracked a
// feature across frames or solved a camera from tracked points.
// This module builds those two gaps, reusing the renderer, the
// clip evaluator and Family L's MJPEG AVI writer.
//
// Design, honestly scoped for a CPU asset factory:
// - The sequencer is a strip timeline stored on the Scene (JSON,
//   like FactoryState, so save/load, undo and the journal
//   round-trip it). Strip kinds: `scene` (the live scene posed by
//   apply_frame at a mapped scene frame, through a named camera or
//   the active one), `color` (solid sRGB colour) and `image` (a
//   scene texture, stretched to the frame). Strips sit on numbered
//   channels; compositing is bottom-up alpha-over with per-strip
//   opacity and fade-in/fade-out ramps, which is how a crossfade
//   is expressed (the incoming strip fades in over whatever is
//   beneath it). Audio strips (v4.5 slice 5) place a WAV file on
//   the timeline with gain, source offset and frame fades; the
//   mix is sample-accurate against the frame grid, muxed into
//   the AVI as a PCM stream and/or written as a WAV sidecar,
//   with peak and clipped-sample count reported. Rendering
//   writes a real MJPEG AVI (Family L writer) and optionally PNG
//   frames; frame counts are exact arithmetic, reported per strip.
// - Motion tracking is classical: normalised cross-correlation
//   template matching, integer search around a constant-velocity
//   prediction plus parabolic subpixel refinement of the score
//   peak, and a lost flag when the best score falls under a named
//   threshold (with a widening recovery search after a lost
//   frame). The template is re-extracted from each tracked frame
//   by default — frame-to-frame appearance change is small, a
//   fixed first-frame template cannot follow a swinging camera —
//   and `update_template: false` keeps the first-frame template;
//   track_validate measures the drift either way. No ML model, no
//   GPU, deterministic. Frames come from the live scene (posed by
//   apply_frame, rendered through a camera) or supplied PNGs.
// - Camera solving is perspective-n-point by Levenberg-Marquardt
//   over the exact projection the software renderer uses
//   (camera_view + perspective, pixel = (ndc*0.5+0.5)*size), from
//   2D observations and known 3D points. The solve is 6 parameters
//   (eye xyz, pitch, yaw, roll): roll lives in rotation_deg.z and
//   both renderers honour it (v4.5 slice 5), so it is observable
//   and solved, never invented. A solved path can bake to a
//   camera node + clip, so it ships like any other animation.
// - `track_validate` is the measurement harness as an op: it
//   renders synthetic footage along a known camera path, projects
//   known 3D points with the renderer's own math for ground
//   truth, runs the tracker and the solver, and reports drift in
//   pixels and pose error against the known path. Every number
//   the slice claims comes from that op or from tests like it.
//
// Read-only split: seq_config, seq_add and seq_remove store state
// and mutate. seq_report and seq_render read (seq_render writes
// files only). track_points and track_validate read; track_points
// mutates only with `store`. track_camera mutates only with
// `bake_clip`.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

/// Sequencer + tracking state, stored on the Scene like
/// FactoryState: serialized in scene JSON so save/load, undo and
/// the journal round-trip it. Everything is JSON, one codec.
/// - config: {"fps", "width", "height", "sample_rate", "channels"}
/// - strips: [{"name", "kind", "channel", "start", "duration",
///   "source_in", "speed", "camera", "color", "texture",
///   "opacity", "fade_in", "fade_out", "path", "gain",
///   "source_offset_s"}]; start/duration are
///   1-based timeline frames, source_in is a scene frame, speed
///   is scene frames per timeline frame.
/// - tracks: {name: track_points result record} for track_camera
///   to consume by name.
struct SeqState {
    nlohmann::json config = {{"fps", 24}, {"width", 320}, {"height", 180}};
    nlohmann::json strips = nlohmann::json::array();
    nlohmann::json tracks = nlohmann::json::object();
    /// Declared polygon masks (v7 slice 12): {name: {"points":
    /// [[x, y], ...] normalized, "feather"}}.
    nlohmann::json masks = nlohmann::json::object();
    /// Declared stroke records (v7 slice 14, grease pencil / 2D
    /// animation domain): {name: {"frame", "layer", "closed",
    /// "cap", "width", "color", "points": [[x, y, pressure,
    /// opacity], ...]}} in declared units.
    nlohmann::json strokes = nlohmann::json::object();
};

nlohmann::json seq_state_to_json(const SeqState& s);
void seq_state_from_json(const nlohmann::json& j, SeqState& s);

/// Result of one sequencer/tracking op: ok/message plus structured
/// data. ops.cpp converts this into an OpResult; this module never
/// touches the dispatcher.
struct SeqResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// seq_config: set fps / width / height of the timeline. Mutating.
SeqResult seq_config_op(Scene& scene, const nlohmann::json& op);
// seq_add: place one strip on the timeline. Mutating.
SeqResult seq_add_op(Scene& scene, const nlohmann::json& op);
// seq_remove: remove one strip by name. Mutating.
SeqResult seq_remove_op(Scene& scene, const nlohmann::json& op);
// seq_report: the cut list — total frames, duration, per-strip
// placed ranges, gaps, same-channel overlaps, top-strip runs.
// Read-only.
SeqResult seq_report_op(const Scene& scene, const nlohmann::json& op);
// seq_render: render the timeline (or a frame range of it) to a
// MJPEG AVI and/or PNG frames. Read-only (writes files only).
SeqResult seq_render_op(const Scene& scene, const nlohmann::json& op);
// track_points: NCC template tracking of seed points across scene
// frames or PNG files. Read-only unless `store` names a record.
SeqResult track_points_op(Scene& scene, const nlohmann::json& op);
// track_camera: PnP camera solve from 2D observations (inline or
// a stored track record) and known 3D points. Read-only unless
// `bake_clip` writes a camera node + clip.
SeqResult track_camera_op(Scene& scene, const nlohmann::json& op);
// track_validate: synthetic-footage measurement of tracker drift
// and camera-solve error against a known camera path. Read-only.
SeqResult track_validate_op(const Scene& scene, const nlohmann::json& op);

}  // namespace kiln
