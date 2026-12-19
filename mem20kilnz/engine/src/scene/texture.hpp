#pragma once

#include "scene.hpp"

#include <string>
#include <vector>

namespace kiln {

// ---------------------------------------------------------------------------
// Image dimensions, from the encoded bytes alone.
//
// kiln has no image decoder (third_party carries stb_image_write.h, the
// encoder, only), so dimensions are read from the file headers: PNG IHDR and
// JPEG SOF0/SOF2. Anything else is rejected rather than guessed at, because a
// texture whose size is unknown cannot be checked against a budget.
// ---------------------------------------------------------------------------

/// PNG signature + IHDR: width/height are big-endian uint32 at bytes 16/20.
bool parse_png_dimensions(const uint8_t* data, size_t len, int& width, int& height);

/// JPEG: walk the marker segments to the first SOF0/SOF2 frame header.
bool parse_jpeg_dimensions(const uint8_t* data, size_t len, int& width, int& height);

/// Detect PNG or JPEG from the bytes, fill `mime_type` ("image/png" or
/// "image/jpeg") and the real width/height. False for anything else.
bool parse_image_dimensions(const std::vector<uint8_t>& bytes, std::string& mime_type,
                            int& width, int& height);

/// Encode RGBA8 pixels as a PNG. False with `err` when the pixels are not
/// width*height*4 bytes.
bool encode_png_rgba(int width, int height, const std::vector<uint8_t>& rgba,
                     std::vector<uint8_t>& out, std::string& err);

/// Decode a PNG to RGBA8 pixels, expanding every colour type the format
/// allows (grey, RGB, palette, grey+alpha, RGBA; bit depths 1/2/4/8/16,
/// 16-bit keeping its high byte). Interlaced (Adam7) images are refused
/// with the reason named. False with `err` for anything else the decoder
/// cannot read. JPEG has no decoder: a JPEG source is refused by the
/// caller, never passed here.
bool decode_png_rgba(const std::vector<uint8_t>& bytes, int& width, int& height,
                     std::vector<uint8_t>& rgba, std::string& err);

// ---------------------------------------------------------------------------
// Texture budgets.
//
// The caps mirror mem20kilnz/budgets.py TEXTURE_BUDGETS exactly (hero 2048,
// normal 1024, modular 1024, small 512): the longest edge of the image must
// be at or under the cap for the role. -1 means the role is unknown.
// ---------------------------------------------------------------------------
int texture_budget_cap(const std::string& role);

// ---------------------------------------------------------------------------
// Procedural textures.
//
// Encoded to real PNG bytes with stb_image_write, the same encoder the
// preview path uses, so the bytes are a file any viewer can open, not a
// kiln-private blob. Colours are 0..1 sRGB triples.
// ---------------------------------------------------------------------------

/// Checkerboard: `cells` squares per edge, alternating `a` and `b`.
/// `size` is the edge in pixels; `cells` must divide the work sensibly
/// (1..size). Empty + `err` on a bad argument.
/// `alpha_a`/`alpha_b` (v9 slice 1) carry per-colour alpha so an
/// alpha-mask hair-card texture can be authored in-engine; defaults
/// keep every existing caller opaque exactly as before.
std::vector<uint8_t> make_checker_png(int size, Vec3 a, Vec3 b, int cells,
                                      std::string& err,
                                      float alpha_a = 1.0f,
                                      float alpha_b = 1.0f);

/// Left-to-right linear gradient from `a` to `b` (alpha lerps too).
std::vector<uint8_t> make_gradient_png(int size, Vec3 a, Vec3 b,
                                       std::string& err,
                                       float alpha_a = 1.0f,
                                       float alpha_b = 1.0f);

/// Value-noise texture: fBm octaves of 2D lattice noise, mapped through
/// the `a` → `b` colour ramp. `mode` is "fbm" (signed sum, normalised to
/// [0, 1]), "billow" (1 - |n|, soft clouds) or "ridged" ((1 - |n|)^2, sharp
/// crests). `frequency` is the number of noise cells across the texture;
/// `seed` makes the field deterministic. Empty + `err` on a bad argument.
std::vector<uint8_t> make_noise_png(int size, Vec3 a, Vec3 b, int seed, int octaves,
                                    float frequency, const std::string& mode,
                                    std::string& err);

// ---------------------------------------------------------------------------
// Material texture slots.
// ---------------------------------------------------------------------------

/// Canonical slot name for a caller spelling: "base_color" (aliases base,
/// diffuse, albedo, map_kd), "metallic_roughness" (mr, roughness),
/// "normal" (bump), "occlusion" (ao), "emissive" (emission). Empty when the
/// name is not a slot.
std::string texture_slot_canonical(const std::string& slot);

/// Assign texture `tex_index` to `slot` on `mat`, and record `texcoord`.
/// False when the slot name is unknown or the index is out of range.
bool set_material_texture_slot(Material& mat, const std::string& slot, int tex_index,
                               int texcoord);

/// The texture index in `slot` on `mat`, or -1 when the slot is empty
/// or the slot name is unknown.
int material_texture_slot(const Material& mat, const std::string& slot);

/// Empty `slot` on `mat` (v4.5 kernel ops). Returns the texture index
/// that was cleared, or -1 when the slot was already empty or the slot
/// name is unknown. The texture itself stays in the scene store; the
/// caller decides whether an unreferenced texture is dropped.
int clear_material_texture_slot(Material& mat, const std::string& slot);

// ---------------------------------------------------------------------------
// Normal-map strength (v4.5 kernel ops).
//
// The strength a renderer actually applies is the map's texel normals
// with their tangent-space XY scaled by the material's normal_scale
// (glTF normalTexture.scale semantics): effective normal =
// normalize(nx*scale, ny*scale, nz). The gate (Family F) and the
// `normal_strength` op share this one measurement so a repair the gate
// names re-validates under the same numbers it was judged by.
// ---------------------------------------------------------------------------

struct NormalStrength {
    double mean_deg = 0.0;  ///< mean angular deviation from flat (0,0,1)
    double p95_deg = 0.0;
    double max_deg = 0.0;
    size_t texels = 0;      ///< readable texels measured
};

/// Measure the effective strength of a PNG normal map at `scale`.
/// False with `err` when the bytes do not decode or hold no readable
/// texels. JPEG has no decoder and is refused by the caller.
bool measure_normal_strength(const std::vector<uint8_t>& png_bytes, double scale,
                             NormalStrength& out, std::string& err);

/// The largest normal_scale the `normal_strength` op will solve for.
/// Past this the map is so flat that scaling amplifies quantisation
/// noise, not detail; the op refuses and names the required scale
/// instead of pretending the repair is honest.
inline constexpr double kMaxSolvedNormalScale = 64.0;

// ---------------------------------------------------------------------------
// UV generation on the selected mesh.
//
// Both write real UVs into `corner_attr` in triangulated fan order and call
// mesh_sync_render, so the render vertices carry them and the exporters see
// TEXCOORD_0. `scale` multiplies the UVs (1.0 = one repeat across the mesh
// bounds for the projected axes); it must be positive.
// ---------------------------------------------------------------------------

/// Box projection: each face is projected on the plane its normal faces
/// most, with UVs normalised across the mesh bounds on that plane.
bool apply_uv_box(Mesh& mesh, float scale);

/// Planar projection along `axis` ("x", "y" or "z"): UVs are the other two
/// coordinates, normalised across the mesh bounds.
bool apply_uv_planar(Mesh& mesh, const std::string& axis, float scale);

}  // namespace kiln
