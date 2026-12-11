#pragma once

#include "../scene/scene.hpp"

#include <string>
#include <vector>

namespace kiln {

// What an FBX (or other assimp-readable) import actually brought in. Anything
// the reader could not represent is named here rather than dropped silently,
// which is the whole point of the struct: a caller must never have to guess
// whether a file's UVs survived.
struct FbxImportStats {
    int nodes = 0;
    int meshes = 0;
    int materials = 0;
    int faces = 0;
    int vertices = 0;
    int cameras = 0;
    int lights = 0;
    int bones = 0;
    int skins = 0;
    int root = -1;
    /// Animation brought in with the geometry (v4.5): clips, tracks
    /// and keys actually imported. Mesh/morph channels assimp
    /// exposes are named in dropped_attributes, never silent.
    int clips = 0;
    int tracks = 0;
    int keys = 0;
    /// Declared FBX UnitScaleFactor (1 unit = this many cm; -1 when
    /// the format declares none) and the metres-per-unit factor
    /// applied to positions, translations and animation position
    /// keys on import (v4.5). 1.0 means no conversion happened.
    double unit_scale_factor = -1.0;
    double metres_per_unit = 1.0;
    std::vector<std::string> dropped_attributes;
    std::string notice;
};

// Reads an FBX file, or any other format assimp can read, into `scene`,
// appending to whatever is already there. Returns false and sets `err` on a
// hard failure; a file that is merely partly unrepresentable is reported
// through the stats instead of aborting.
FbxImportStats import_fbx(Scene& scene, const std::string& path, std::string& err);

// Extensions the linked assimp can read, for capability reporting. Includes
// .fbx, plus .blend, .dae, .stl, .3ds and others.
std::vector<std::string> fbx_supported_extensions();

// What an FBX export actually carried, so a caller never has to guess.
// Anything the exporter could not represent is named in `dropped` rather
// than dropped silently: an FBX that quietly loses a material property is
// worse than one that says so in its report.
struct FbxExportStats {
    int nodes = 0;
    int meshes = 0;
    int materials = 0;
    int textures = 0;
    int lights = 0;
    int bones = 0;
    int animations = 0;
    int clips = 0;
    /// Modifier stacks evaluated for this export (v4.5), named
    /// "mesh:modifier (type)"; data evaluation stripped rides in
    /// `dropped` with the rest of the losses.
    std::vector<std::string> applied_modifiers;
    std::vector<std::string> dropped;
    std::string notice;
};

// Writes the scene as FBX 7.5 (binary) through assimp's exporter. Returns
// false and sets `err` on a hard failure; a file that is merely partly
// unrepresentable is still written, and the gap is reported in `stats`.
// Measured fidelity, assimp 5.3 (see TODO.md, "Pillar 2 — Export parity"):
// geometry, UVs, normals, skinning, diffuse colour, embedded diffuse
// texture and animation curves survive; metallic has no FBX/Phong slot
// and is dropped, roughness is mapped to Phong shininess, and the
// exporter's CreationTimeStamp (second resolution) means two exports a
// second apart are not byte-identical — compare parsed content, not hashes.
bool export_fbx(const Scene& scene, const std::string& path,
                FbxExportStats& stats, std::string& err);

// What a mocap import actually brought in: animation only, no geometry.
// A clip that arrives with tracks naming bones the scene does not have is
// not an error — `retarget` reports those tracks as dropped — but the
// names are listed here so the caller can see the gap before retargeting.
struct MocapImportStats {
    int clips = 0;
    int tracks = 0;
    int keys = 0;
    float fps = 24.0f;
    /// Location / Scale tracks assimp fills with a constant value on every
    /// joint (the joint's rest offset, an identity scale). They carry no
    /// motion, and applying one would set a bone's pose offset to its own
    /// rest offset — the offset twice. Dropped, and counted here.
    int dropped_static = 0;
    /// Location tracks kept absolute because their node was not in the
    /// scene at import time, so no rest offset existed to convert against.
    /// Kilnz bone Location tracks are pose deltas, not absolute positions;
    /// an absolute track applied to a bone after retargeting would move it
    /// by its own rest offset a second time. Import mocap after rigging.
    int locations_absolute = 0;
    std::vector<std::string> unmatched;
    std::string notice;
};

// Reads the animations of a file assimp can read — BVH mocap, an FBX with
// animation, or anything else with aiAnimations — into `scene` as named
// clips, without touching geometry. Returns false and sets `err` on a hard
// failure (unreadable file, no animations, no channels). Frame numbers are
// derived from key times: `fps` is the file's ticks-per-second when it
// looks like a frame rate (12..240, which covers BVH 24/30/60/120), else
// 24, and a key at `t` ticks lands on frame 1 + round((t / tps) * fps).
// Rotation keys arrive as quaternions and are converted to the Euler
// degrees every other Kilnz rotation uses.
bool import_mocap(Scene& scene, const std::string& path,
                  MocapImportStats& stats, std::string& err);

// True when assimp recognises this file, without reading it fully.
bool fbx_can_read(const std::string& path);

/// The extension list assimp is queried against, so the caller does not have to
/// carry its own copy and drift out of step with the linked library.
const char* const* assimp_extension_list();

}  // namespace kiln
