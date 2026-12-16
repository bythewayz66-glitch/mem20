#pragma once

// v5 slice 6 — material transmission (Jesse, Dec 13, 2026: "add
// material transmission to slice 6"). Motivation is a measured
// sculpt failure: Playto's glasswing river dragon rendered with
// opaque aqua wings because Kilnz materials could not do true
// transmission — glass, wing membranes, resin and ice all faked it
// with opacity, which is a different physical thing (opacity blends
// toward whatever is behind in screen space; transmission refracts,
// attenuates by volume, and reflects by Fresnel).
//
// The material model follows glTF KHR_materials_transmission /
// _volume / _ior / _specular field-for-field (see Material in
// scene.hpp) so export/import round-trips. The path tracer gains a
// real refraction lobe (Snell + exact Fresnel + Beer-Lambert volume
// attenuation, TIR included); the software preview gains a
// screen-space transmission pass (named limit: single layer,
// background sampled with a refraction offset — the path tracer is
// the physical reference).
//
// Own design, agent-native: Blender has transmission sliders for
// humans; it has no op that probes what fraction and colour of
// light actually passes through a part, scores translucency over
// sampled directions, checks background visibility through a wing
// with numbers, audits transmission setups for the mistakes that
// make glass render opaque, or tunes the factor to a measured
// goal. Every op here measures with a named formula (exact Fresnel,
// Snell, Beer-Lambert), mutating ops report before/after, and
// unsupported inputs refuse by name.
//
// Read-only measurement:
//   transmission_report    per-material census + which parts use it.
//   transmission_probe     one ray through a part: entry/exit,
//                          geometric thickness, Fresnel losses,
//                          transmitted fraction and colour,
//                          background part reached.
//   translucency_score     sampled directions through the part:
//                          mean transmitted fraction (opaque = 0).
//   see_through_check      ray grid through the part toward what
//                          is behind it: background visibility
//                          measured, not eyeballed.
//   attenuation_report     per-channel transmittance at the
//                          material/measured thickness, half-distance.
//   attenuation_curve      transmittance vs distance table.
//   thickness_measure      raycast thickness statistics over the
//                          part's surface (mean/min/max/p95).
//   fresnel_report         reflectance vs incidence angle, F0,
//                          critical angle for TIR.
//   refraction_report      bend angle and slab lateral shift vs
//                          incidence angle.
//   ior_sweep              F0 / critical angle / bend across an
//                          IOR range, for choosing a material.
//   membrane_report        thin parts: translucency uniformity,
//                          double-sided status, thickness spread.
//   light_through_report   sun through the part onto the ground:
//                          transmitted fraction and focus ratio.
//   transmission_render_check  preview pixels with transmission vs
//                          forced opaque: changed fraction, mean
//                          delta — proof the renderer shows it.
//   transmission_compare   two materials diffed field by field
//                          with measured score delta.
//   transmission_audit     scene-wide setup mistakes named with
//                          the repair op for each.
//   transmission_gate      pass/fail vs named thresholds.
//
// Mutating, bounded, before/after measured:
//   transmission_set       set any transmission fields, validated.
//   transmission_preset    glass/water/ice/diamond/resin/amber/
//                          wing_membrane/frosted_glass real values.
//   transmission_clear     back to opaque defaults, before shown.
//   transmission_copy      copy the transmission setup material
//                          to material.
//   transmission_blend     interpolate two setups onto a target.
//   transmission_tune      solve the factor for a goal measured
//                          translucency score.
//   thickness_bake         material thickness := measured mean
//                          raycast thickness of the part.
//   attenuation_fit        solve attenuation colour/distance for a
//                          desired colour at a desired depth.
//   transmission_repair    fix audit findings, each fix named.
//   membrane_make          wing-membrane setup + double-sided +
//                          measured thickness, one call.
//   glass_make             glass setup + tint + measured thickness.
//   transmission_pass      audit + repair + tune + gate summary.
//
// v8 slice 3 — multi-interface geometric optics (own design):
//   optics_trace_report    one declared ray through ALL scene
//                          transmissive interfaces: medium stack
//                          (nested/overlapping bodies), Snell +
//                          exact Fresnel + Beer-Lambert per
//                          segment, TIR reflects and continues,
//                          opaque stop / escape named, deviation
//                          and lateral shift measured.
//   optics_deviation_report incidence-angle sweep at a target with
//                          analytic parallel-slab comparison where
//                          it applies and max measured-vs-analytic
//                          error.
//   optics_focus_report    parallel grid bundle through a target:
//                          least-squares focal point of exit rays,
//                          focal-plane spread vs entry spread,
//                          concentration ratio, ray fates counted.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;
struct Material;

struct TransmissionResult {
    bool ok = true;
    std::string message;
    nlohmann::json data;
};

/// Validate and apply transmission fields present in `op` onto `m`
/// (transmission, thickness, attenuation_color, attenuation_distance,
/// ior, specular_factor, specular_color). Shared by transmission_set
/// and by create/set_material so every entry point enforces the same
/// ranges. Returns false with `err` naming the offending field;
/// nothing is applied on failure (validate-then-write).
bool apply_transmission_fields(Material& m, const nlohmann::json& op,
                               std::string& err, const std::string& prefix);

TransmissionResult transmission_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_probe_op(Scene& s, const nlohmann::json& op);
TransmissionResult translucency_score_op(Scene& s, const nlohmann::json& op);
TransmissionResult see_through_check_op(Scene& s, const nlohmann::json& op);
TransmissionResult attenuation_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult attenuation_curve_op(Scene& s, const nlohmann::json& op);
TransmissionResult thickness_measure_op(Scene& s, const nlohmann::json& op);
TransmissionResult fresnel_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult refraction_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult ior_sweep_op(Scene& s, const nlohmann::json& op);
TransmissionResult membrane_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult light_through_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_render_check_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_compare_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_audit_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_gate_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_set_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_preset_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_clear_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_copy_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_blend_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_tune_op(Scene& s, const nlohmann::json& op);
TransmissionResult thickness_bake_op(Scene& s, const nlohmann::json& op);
TransmissionResult attenuation_fit_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_repair_op(Scene& s, const nlohmann::json& op);
TransmissionResult membrane_make_op(Scene& s, const nlohmann::json& op);
TransmissionResult glass_make_op(Scene& s, const nlohmann::json& op);
TransmissionResult transmission_pass_op(Scene& s, const nlohmann::json& op);
// v8 slice 3 — multi-interface geometric optics solver (medium
// stack, Snell/Fresnel/Beer-Lambert per interface, TIR continues).
TransmissionResult optics_trace_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult optics_deviation_report_op(Scene& s, const nlohmann::json& op);
TransmissionResult optics_focus_report_op(Scene& s, const nlohmann::json& op);

}  // namespace kiln
