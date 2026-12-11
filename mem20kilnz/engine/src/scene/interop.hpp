#pragma once

// Family H — Cross-engine interop (P13 slice 8, v3.0).
//
// Format handling as intent preservation, not file shuffling. Every op
// reports what a conversion keeps, loses, or approximates in intent
// terms ("metallic dropped: FBX/Phong has no metallic slot"), never in
// byte terms, and a loss the kernel cannot avoid is named in the result
// instead of silently absorbed.
//
// What this is NOT, stated the same way Families A–G state their limits:
//
// - H13/H14 are a CLEANROOM FBX 7.4 reader and writer written from the
//   public FBX binary/ASCII node format — no assimp code path is used
//   for them. The writer carries triangulated geometry, normals, UVs,
//   materials (Phong diffuse/specular/shininess plus the PBR numbers as
//   custom properties), node hierarchy and transforms. It does NOT yet
//   carry skinning, animation, lights, cameras, or embedded textures:
//   those are reported as loss by the intent ops, and the assimp-based
//   `export_fbx` remains the route that carries skinning today.
// - H15 STEP/IGES is a FACETED subset: each triangle becomes a planar
//   face (STEP AP214 ADVANCED_FACE with a PLANE surface; IGES type 128
//   rational B-spline surface, degree 1x1). Real STEP/IGES files that
//   any AP214/IGES reader can open, but a faceted mesh, not a NURBS
//   B-rep: UVs, materials, rigs and animation are not carried, and
//   the reader only parses the faceted subset it writes (plus the
//   standard header/context entities around it).
// - H16 USD is USDA text (UsdGeom Mesh + UsdPreviewSurface) and USDZ
//   as a zip of that text with stored (uncompressed) entries. The
//   binary .usd crate format is NOT written; the reader refuses a
//   file only when it starts with the PXR-USDC magic, and reads USDA
//   text at a `.usd` path (that is what the writer emits). Skinning
//   and animation are not carried in v1.
// - H17 Alembic is built against the real SDK (Alembic 1.8.12 + HDF5
//   2.3.0 + Imath 3.2.3, vcpkg, vendored under
//   engine/third_party/alembic). The writer emits Ogawa `.abc` —
//   OPolyMesh per mesh node under an OXform carrying the node's world
//   matrix, with per-vertex normals and facevarying (per-corner) UVs.
//   The reader accepts Ogawa and HDF5-backed archives via IFactory
//   and applies ancestor Xform matrices on import. Skinning,
//   animation, materials and lights are NOT carried: a static
//   geometry cache is what Alembic is here, and the op says so in
//   its result instead of pretending otherwise. UVs are facevarying
//   because that is the Alembic convention and Blender's importer
//   reads only facevarying UVs (a vertex-scope `uv` arrives there
//   as all zeros); the render mesh is already split at UV seams,
//   so per-corner seam UVs survive.
// - P3 STL is a cleanroom binary + ASCII triangle soup: one solid,
//   world transforms baked, one facet normal per triangle computed
//   from the geometry. The reader sniffs ASCII vs binary (a binary
//   file whose header starts with "solid" is still binary) and
//   rebuilds flat shading from the facet normals. No UVs, materials,
//   rigs, animation, lights or hierarchy — the loss model says so.
// - P3 PLY is a cleanroom PLY 1.0 writer (ASCII) and reader (ASCII +
//   binary little-endian): one merged vertex/face list, world
//   transforms baked, quads preserved as 4-index faces, per-vertex
//   normals and UVs where the scene has them, vertex colours from
//   the mesh material albedo. The reader is property-driven and
//   skips unknown properties by type size; vertex colours come back
//   as the mean colour on the material albedo, and the result says
//   so. No skinning, animation, lights or hierarchy.
// - H06 extension handling is detection plus an honest support
//   verdict: Draco, meshopt and KTX2/BasisU are detected in a
//   glTF/GLB file and reported, but kiln has no Draco decoder
//   (libdraco headers are not installed), no meshopt decoder and no
//   BasisU decoder, so a mesh that exists only in compressed form is
//   reported unusable with the reason, never silently dropped.
// - H04/H18 preflight tables are fixed, documented rule tables over
//   measured scene values (the same standing as Family F's gate
//   tables). There is no Unity, Godot or Unreal install on this host;
//   the ops predict what those importers' documented rules do, they
//   do not run those importers.
// - H09/H10 rig mapping is name + hierarchy + bone-length matching.
//   H10 retargeting remaps tracks through that map and preserves foot
//   contacts by vertical root correction at planted frames; it is not
//   a full IK retargeter, and the result says so.
// - File-writing ops (intent_preserving with a path, fbx_write, step
//   write, usd write, roundtrip_gate) change no scene state and are
//   read-only like verify_evidence. File-reading ops (fbx_read, step
//   read, usd read) append to the scene and mutate with undo.

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

struct Scene;
struct Document;

/// Result of one interop op: ok/message plus structured data. ops.cpp
/// converts this into an OpResult; the interop module never touches the
/// dispatcher, so it cannot create an op-surface drift on its own.
struct InteropResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

// H01 — convert and report what was lost, in intent terms.
InteropResult interop_intent_preserving_op(const Scene& scene, const nlohmann::json& op);
// H02 — predict loss before converting.
InteropResult interop_lossy_predict_op(const Scene& scene, const nlohmann::json& op);
// H03 — choose the right format for a target engine.
InteropResult interop_auto_format_op(const Scene& scene, const nlohmann::json& op);
// H04 — one asset, validated for Unity, Godot and Unreal in one call.
InteropResult interop_multi_target_op(const Scene& scene, const nlohmann::json& op);
// H05 — round-trip verification as a standard gate.
InteropResult interop_roundtrip_gate_op(const Scene& scene, const nlohmann::json& op);
// H06 — Draco, meshopt, KTX2 detection and handling.
InteropResult interop_extension_aware_op(const Scene& scene, const nlohmann::json& op);
// H07 — auto-normalize scale, units and axis on import.
InteropResult interop_unit_normalize_op(Scene& scene, const nlohmann::json& op);
// H08 — preserve material intent across formats.
InteropResult interop_material_intent_op(const Scene& scene, const nlohmann::json& op);
// H09 — auto-infer a bone map between two rigs.
InteropResult interop_rig_map_infer_op(const Scene& scene, const nlohmann::json& op);
// H10 — retarget animation preserving foot contacts.
InteropResult interop_retarget_foot_op(Scene& scene, const nlohmann::json& op);
// H11 — Y-up / Z-up / handedness conversion, verified.
InteropResult interop_axis_convert_op(Scene& scene, const nlohmann::json& op);
// H12 — bake transform hierarchies safely.
InteropResult interop_bake_transforms_op(Scene& scene, const nlohmann::json& op);
// H13 — cleanroom FBX 7.x writer, both ASCII and binary.
InteropResult interop_fbx_write_op(const Scene& scene, const nlohmann::json& op);
// H14 — cleanroom FBX reader, both ASCII and binary.
InteropResult interop_fbx_read_op(Scene& scene, const nlohmann::json& op);
// H15 — STEP and IGES read/write for CAD interop.
InteropResult interop_step_op(Scene& scene, const nlohmann::json& op);
// H16 — USD and USDZ read/write.
InteropResult interop_usd_op(Scene& scene, const nlohmann::json& op);
// H17 — Alembic geometry-cache read/write via the real SDK.
InteropResult interop_alembic_op(Scene& scene, const nlohmann::json& op);
// P3 (v4.0) — STL (binary + ASCII) and PLY (ASCII write, ASCII +
// binary little-endian read) for manufacturing/mesh interop.
InteropResult interop_stl_op(Scene& scene, const nlohmann::json& op);
InteropResult interop_ply_op(Scene& scene, const nlohmann::json& op);
// H18 — full compatibility report for a target engine.
InteropResult interop_compat_report_op(const Scene& scene, const nlohmann::json& op);

// --- Cleanroom FBX I/O, shared by the ops and by the tests ---------------
// These are free functions (not ops) so the round-trip gate and the
// extension handling can use them without going through the dispatcher.

// Write the scene as FBX 7.4. `ascii` selects the text form; binary is
// the default. Returns false with `err` set on failure.
bool fbx_cleanroom_write(const Scene& scene, const std::string& path, bool ascii,
                         std::string& err);
// Read an FBX 7.x file (ASCII or binary) into `scene`, appending.
// Returns the number of meshes read, or -1 with `err` set on failure.
// `notes` names anything the file carried that kiln could not represent.
int fbx_cleanroom_read(Scene& scene, const std::string& path, std::string& err,
                       std::vector<std::string>& notes);

// --- STEP / IGES I/O (faceted subset, see header) ------------------------
bool step_write(const Scene& scene, const std::string& path, std::string& err);
int step_read(Scene& scene, const std::string& path, std::string& err,
              std::vector<std::string>& notes);
bool iges_write(const Scene& scene, const std::string& path, std::string& err);
int iges_read(Scene& scene, const std::string& path, std::string& err,
              std::vector<std::string>& notes);

// --- USD I/O (USDA text; USDZ = stored-entry zip of USDA) ----------------
bool usd_write(const Scene& scene, const std::string& path, bool usdz, std::string& err);
int usd_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes);

// --- Alembic I/O (Ogawa .abc write; Ogawa + HDF5 read via IFactory) ------
// Writer: one OPolyMesh per mesh node under an OXform carrying the node's
// world matrix; per-vertex normals, facevarying (per-corner) UVs; static single sample.
bool abc_write(const Scene& scene, const std::string& path, std::string& err);
// Reader: walks the archive, applies ancestor Xform matrices, appends
// meshes. Returns the number of meshes read, or -1 with `err` set.
// `notes` names anything the file carried that kiln could not represent.
int abc_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes);

// --- STL I/O (cleanroom binary + ASCII; P3) -------------------------------
// Writer: one merged solid, world transforms baked, one facet normal
// per triangle computed from the geometry. `ascii` selects the text
// form; binary is the default. Returns false with `err` set on failure.
// Reader: sniffs ASCII vs binary (a binary file whose header starts
// with "solid" is still binary), appends one mesh. Returns the number
// of meshes read (always 1), or -1 with `err` set. `notes` names the
// form read and anything the file carried that kiln could not represent.
bool stl_write(const Scene& scene, const std::string& path, bool ascii,
               std::string& err);
int stl_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes);

// --- PLY I/O (cleanroom PLY 1.0; P3) --------------------------------------
// Writer: ASCII PLY, one merged vertex/face list, world transforms
// baked, quads preserved as 4-index faces, per-vertex normals and UVs
// where the scene has them, vertex colours from the mesh material
// albedo. Returns false with `err` set on failure.
// Reader: ASCII + binary little-endian, property-driven (unknown
// properties are skipped by type size). Appends one mesh. Returns the
// number of meshes read (always 1), or -1 with `err` set. `notes`
// names the form read, the mean vertex colour when one was applied to
// the material, and anything the file carried that kiln could not
// represent.
bool ply_write(const Scene& scene, const std::string& path, std::string& err);
int ply_read(Scene& scene, const std::string& path, std::string& err,
             std::vector<std::string>& notes);

}  // namespace kiln
