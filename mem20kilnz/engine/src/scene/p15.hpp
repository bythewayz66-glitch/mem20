#pragma once

// P15 — FreeCAD tail (v4.0 slice 8): Draft, Path/CAM, Robot, BIM,
// Inspection, Measure, STEP/IGES.
//
// What already existed before this slice, and is NOT rebuilt here:
// STEP/IGES faceted read/write (Family H), the sketch solver and
// solid kernel (P7), measure/verify geometry intelligence
// (Families B and G: geo_mesh_diff's nearest-vertex Hausdorff,
// defect surveys, health scores), character rigging with two-bone
// IK (Pillar 3 / Family I), and NURBS curves (P7). None of that
// is drafting with dimensions, a toolpath, a serial robot arm, a
// parametric building element with quantities, a closest-surface
// deviation inspection, or a direct measure query. This module
// builds those gaps in Kilnz's own idiom — the capability tail,
// not a copy of another tool's op surface.
//
// Design, honestly scoped for a CPU asset factory:
// - Draft is a named 2D entity set on a named plane (xy/xz/yz):
//   lines, rectangles, circles, arcs, polylines, dimensions and
//   annotations. Dimensions carry a measured value computed from
//   their endpoints, never a typed-in number. Export writes real
//   SVG (y-flipped, viewBox from measured bounds) and a minimal
//   DXF ENTITIES section. No constraint solver — that is the P7
//   sketch; draft entities are placed, measured and exported.
// - Path/CAM generates a 2.5D toolpath for a rectangle or circle
//   profile: profile contour (inside or outside), pocket clearing
//   by concentric offsets, and drilling at named points. The
//   tool-centre path is offset by the tool radius, stepdown
//   passes reach the full depth, and the emitted G-code is
//   millimetres (scene units are metres, scaled x1000 and said
//   so) with feed, plunge feed and spindle recorded. It is a
//   toolpath and a program text — no machine is controlled, no
//   post-processor dialect beyond plain G21/G90/G0/G1/G2-free
//   linear moves is claimed, and arcs are segmented into lines
//   so the points list and the G-code describe the same path.
// - Robot is a serial kinematic chain: each joint rotates about
//   its axis, then the link vector translates. Forward kinematics
//   is exact composition; inverse kinematics is damped
//   least-squares over a numeric Jacobian with joint limits
//   clamped every iteration, reporting the measured end-effector
//   error and converged=false for an unreachable target instead
//   of pretending. Position only — orientation targets are not
//   solved and are not claimed.
// - BIM elements are parametric boxes with a job: wall (with
//   rectangular openings cut as real segment geometry), slab,
//   column and beam. Each creates a mesh node and a quantity
//   record; the analytic volume and the measured mesh volume are
//   both reported so they can be checked against each other.
//   Openings that overlap or leave the wall are refused. No IFC
//   export is claimed.
// - Inspection measures closest-surface deviation: sample
//   vertices of one mesh node against the triangles of a
//   reference node, both in world space, reporting max/RMS/mean,
//   signed mean (sign from the reference face normal at the
//   closest point) and the share within a named tolerance.
// - Measure is the direct query: distance, angle, polyline
//   length, mesh surface area and volume, curve arc length.
//
// State (drafts, robots, BIM records) lives on the Scene as JSON,
// like SeqState, so save/load, undo and the journal round-trip it.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

/// P15 state, stored on the Scene like SeqState: serialized in
/// scene JSON so save/load, undo and the journal round-trip it.
/// - drafts: [{"name", "plane", "origin", "entities":[...]}]
/// - robots: [{"name", "base", "joints":[{"axis","link",
///   "min_deg","max_deg","angle_deg"}]}]
/// - bim: [{"name","kind","volume","face_area","net_face_area",
///   "opening_area","length","height","thickness","width",
///   "openings"}]
struct P15State {
    nlohmann::json drafts = nlohmann::json::array();
    nlohmann::json robots = nlohmann::json::array();
    nlohmann::json bim = nlohmann::json::array();
};

nlohmann::json p15_state_to_json(const P15State& s);
void p15_state_from_json(const nlohmann::json& j, P15State& s);

/// Result of one P15 op: ok/message plus structured data.
/// ops.cpp converts this into an OpResult; this module never
/// touches the dispatcher.
struct P15Result {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// Draft. draft_create/draft_add mutate; draft_report reads;
// draft_export writes a file only.
P15Result draft_create_op(Scene& scene, const nlohmann::json& op);
P15Result draft_add_op(Scene& scene, const nlohmann::json& op);
P15Result draft_report_op(const Scene& scene, const nlohmann::json& op);
P15Result draft_export_op(const Scene& scene, const nlohmann::json& op);
// Path/CAM. Read-only (writes the .nc file only when `path` given).
P15Result cam_toolpath_op(const Scene& scene, const nlohmann::json& op);
// Robot. robot_create mutates; fk/ik read.
P15Result robot_create_op(Scene& scene, const nlohmann::json& op);
P15Result robot_fk_op(const Scene& scene, const nlohmann::json& op);
P15Result robot_ik_op(const Scene& scene, const nlohmann::json& op);
// BIM. bim_element mutates (mesh node + record); bim_report reads.
P15Result bim_element_op(Scene& scene, const nlohmann::json& op);
P15Result bim_report_op(const Scene& scene, const nlohmann::json& op);
// Inspection and Measure. Read-only.
P15Result inspect_deviation_op(const Scene& scene, const nlohmann::json& op);
P15Result measure_query_op(const Scene& scene, const nlohmann::json& op);

}  // namespace kiln
