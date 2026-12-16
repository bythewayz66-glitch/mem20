#pragma once

#include "../core/math.hpp"
#include "gen.hpp"
#include "intent.hpp"
#include "mem.hpp"
#include "ux.hpp"
#include "genpipe.hpp"
#include "factory.hpp"
#include "seq.hpp"
#include "p15.hpp"
#include "collab.hpp"
#include "market.hpp"
#include "reflib.hpp"
#include "modifier.hpp"
#include "proto.hpp"
#include "prov.hpp"
#include "nurbs.hpp"
#include "p8.hpp"
#include "sketch.hpp"
#include "solid.hpp"
#include "detail.hpp"
#include "audio.hpp"
#include "declared.hpp"
#include "groom.hpp"
#include "cloth.hpp"
#include "destruction.hpp"
#include "vegetation.hpp"
#include "architecture.hpp"
#include "water.hpp"
#include "teamwork.hpp"
#include "capstone.hpp"
#include "delivery.hpp"
#include "simcache.hpp"

#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace kiln {

enum class NodeType { Mesh, Camera, Light, Empty, Bone };
/// Sun = directional (parallel rays, no position falloff), Point = omni
/// (radiates in all directions from its position), Spot = cone from its
/// position along its -Z (rotation) axis. Spot arrived in v1.5 Pillar 4;
/// before it a spot read back as a Sun, which is wrong in a way that
/// looks right until the light is re-posed.
enum class LightType { Sun, Point, Spot };
enum class PrimType { Cube, Plane, Sphere, Cylinder, Cone, Torus };
enum class EditMode { Object, Face, Edge, Vert };

struct Edge {
    uint32_t a = 0, b = 0;
};

inline Edge make_edge(uint32_t u, uint32_t v) { return u < v ? Edge{u, v} : Edge{v, u}; }
inline bool operator==(Edge x, Edge y) { return x.a == y.a && x.b == y.b; }

struct Vertex {
    Vec3 p;
    Vec3 n;
    Vec2 uv;
};

struct Face {
    std::vector<uint32_t> v;
};

struct SkinVert {
    uint16_t j[4] = {0, 0, 0, 0};
    float w[4] = {1, 0, 0, 0};
};

struct ShapeKey {
    std::string name;
    std::vector<Vec3> delta;
    float value = 0;
};

/// Per-face-corner attributes, the standard mesh "loop" representation.
///
/// `positions` + `faces` are what the editing ops work on. Normals and UVs are
/// per corner, because that is the only way a UV seam or a split normal can be
/// expressed at all. Stored as a flat array of three entries per triangulated
/// face, in fan order: a quad face contributes two triangles, six entries.
/// mesh_sync_render counts triangles, not faces, when it checks the array, so
/// a quad's second triangle reads its own corners instead of re-reading the
/// first triangle's.
struct CornerAttr {
    Vec3 n{0, 1, 0};
    Vec2 uv{0, 0};
    bool has_uv = false;
    /// False when only the UV is authored (primitive/NURBS generators,
    /// issue #584): mesh_sync_render then computes the normal from the
    /// shading mode instead of letting a placeholder normal flatten a
    /// smooth-shaded primitive. Defaults true so every pre-#584 writer
    /// that sets `n` keeps its meaning.
    bool has_normal = true;
};

/// One reduced level of a mesh, built by build_lods() with the QEM
/// decimator. A level is a complete mesh snapshot, not just positions:
/// UVs (corner_attr), skin weights and the shading mode travel with it,
/// because an LOD that silently drops its texture or its rig is not an
/// LOD — it is a broken mesh at a smaller triangle count. Joints,
/// inverse-bind matrices and materials are mesh-level data shared with
/// LOD0, so they are not duplicated here. Shape keys are carried
/// (v4.5): the QEM decimator merges each collapse's two deltas by
/// averaging, exactly as it merges UVs, so a level's morph targets
/// are the same keys at the level's resolution.
struct LodLevel {
    std::vector<Vec3> positions;
    std::vector<Face> faces;
    std::vector<CornerAttr> corner_attr;
    bool has_uv = false;
    /// Per-position skin weights, one entry per position, empty when the
    /// source mesh is unskinned. Weights are merged on collapse and
    /// renormalised to sum 1, exactly as rig_check requires of LOD0.
    std::vector<SkinVert> skin;
    /// Shape keys at this level's resolution: same names and values
    /// as LOD0, one delta per level position.
    std::vector<ShapeKey> shapes;
    bool smooth = false;
};

/// A named measured attribute layer (v7 slice 7, mesh editing
/// domain). One value row per element of `domain`
/// (vertex|face|corner), `components` doubles per row (1 or 3),
/// flat in `values`. `source` records what measured it
/// (curvature, valence, height, converted_from:vertex, ...).
/// Topology edits that change element counts make a layer stale;
/// mesh_attribute_report measures that, mesh_attribute_repair
/// fixes it — staleness is never silently trusted.
struct MeshAttribute {
    std::string name;
    std::string domain = "vertex";
    int components = 1;
    std::string source;
    std::vector<double> values;
};

struct Mesh {
    std::string name;
    std::vector<Vec3> positions;
    std::vector<Face> faces;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<int> tri_face;
    std::vector<SkinVert> skin;
    std::vector<int> joints;
    /// World-space bone positions matching `joints`, used when authoring weights.
    std::vector<Vec3> joint_positions;
    std::vector<Mat4> inv_bind;
    std::vector<ShapeKey> shapes;
    std::vector<LodLevel> lods;
    int lod = 0;
    bool smooth = false;
    /// Modifier stack (v2.0 P9 slice 1). Ordered, non-destructive: the
    /// base positions/faces are never touched by the stack; evaluation
    /// copies the base and applies the enabled modifiers in order.
    /// Serialized in scene JSON so save/load, undo and the journal all
    /// round-trip it; an entry that fails validation on load is dropped,
    /// never silently repaired.
    std::vector<Modifier> modifiers;
    /// UV seam edges (v2.0 P10 slice 1). The cut edges the last uv_unwrap
    /// used, stored so the unwrap is reproducible and survives save/load.
    /// Serialized in scene JSON; an entry naming a vertex the mesh does
    /// not have is dropped on load, never silently repaired.
    std::vector<Edge> uv_seams;
    /// Three entries per face. Empty means "no authored corner attributes",
    /// in which case normals are computed and no UVs exist.
    std::vector<CornerAttr> corner_attr;
    /// True only when at least one corner carried a real UV. The exporter omits
    /// TEXCOORD_0 when this is false rather than writing placeholder coordinates.
    bool has_uv = false;
    /// Named attribute layers (v7 slice 7). Serialized in scene
    /// JSON; a duplicate name or malformed entry is dropped on
    /// load, never silently repaired.
    std::vector<MeshAttribute> attributes;
};

/// How a keyframe interpolates towards the next one.
enum class Interp { Step, Linear, Bezier };

/// Easing applied to the segment parameter before interpolation
/// (v4.0 P6). `None` is the plain parameter. The named curves are the
/// standard analytic definitions (sine/quad/cubic/quart/expo/circ/
/// back/bounce/elastic, each in/out/in-out); they warp time, so they
/// compose with Linear and Bezier segments and are ignored by Step.
/// glTF has no easing slot: an eased segment exports as its interp
/// mode only, so `anim_bake` is how the eased shape reaches a file.
enum class Ease {
    None = 0,
    SineIn, SineOut, SineInOut,
    QuadIn, QuadOut, QuadInOut,
    CubicIn, CubicOut, CubicInOut,
    QuartIn, QuartOut, QuartInOut,
    ExpoIn, ExpoOut, ExpoInOut,
    CircIn, CircOut, CircInOut,
    BackIn, BackOut, BackInOut,
    BounceIn, BounceOut, BounceInOut,
    ElasticIn, ElasticOut, ElasticInOut
};

/// Canonical name ("sine_in", ...) for an easing, "none" for None.
const char* ease_name(Ease e);
/// Parse a canonical name or an "ease_in_sine" style alias.
/// Returns false (and leaves `out` alone) for an unknown name.
bool parse_ease(const std::string& s, Ease& out);
/// Eased parameter for u in [0,1], by the analytic definition.
/// Endpoints are exact: f(0)=0 and f(1)=1 for every curve.
double ease_apply(Ease e, double u);

/// One channel of one node over time.
///
/// `in_tan` and `out_tan` are Hermite slopes in value units per frame, which is
/// what makes them convertible to glTF CUBICSPLINE tangents without guessing. A
/// zero slope is a corner, not a flat handle: the auto-tangent path fills them in
/// when they are left unset, so a key that was never touched still curves.
struct Keyframe {
    int frame = 1;
    Vec3 value;
    Interp interp = Interp::Linear;
    Vec3 in_tan{0, 0, 0};
    Vec3 out_tan{0, 0, 0};
    /// Time warp for the segment starting at this key (v4.0 P6).
    Ease ease = Ease::None;
    /// Morph-target weights (v4.0 P12 physics bake): one weight per
    /// shape key on the target mesh, used only by Weights tracks.
    /// Empty on every transform key. Last field so existing
    /// aggregate initializers keep compiling.
    std::vector<float> weights;
};

/// Which transform a track drives.
/// Weights (v4.0 P12) drives morph-target weights: the key's
/// `weights` vector holds one weight per shape key, which is how a
/// baked cloth/soft simulation ships in glTF (path "weights").
enum class Channel { Location = 0, Rotation = 1, Scale = 2, Weights = 3 };

struct Track {
    std::string node;   ///< node name, so a clip survives a scene rebuild
    Channel channel = Channel::Location;
    std::vector<Keyframe> keys;

    int start() const { return keys.empty() ? 1 : keys.front().frame; }
    int end() const { return keys.empty() ? 1 : keys.back().frame; }
};

/// A named animation: a set of tracks plus a frame range and rate.
///
/// The previous representation was a flat list of bone poses with no name, no
/// channels, no rate and no interpolation choice, so nothing could be authored,
/// two clips could not coexist, and no clip could be exported.
struct Clip {
    std::string name;
    float fps = 24.0f;
    std::vector<Track> tracks;

    int start() const;
    int end() const;
    /// Keys sorted by frame, per track, so evaluation is a bracket search.
    void sort_keys();
    Track* track_for(const std::string& node, Channel channel);
    const Track* track_for(const std::string& node, Channel channel) const;
    int track_count() const { return static_cast<int>(tracks.size()); }
    int key_count() const;
};

/// A driver (v4.0 P6): one component of one node's channel computed
/// from one component of another's, evaluated after the clip/NLA
/// sample in `apply_frame`, in dependency order. The expression is a
/// named function, never arbitrary code:
///   linear: offset + scale * x
///   square: offset + scale * x * |x|      (signed, keeps direction)
///   sqrt:   offset + scale * sign(x) * sqrt(|x|)
///   sine:   offset + scale * sin(x degrees)
///   abs:    offset + scale * |x|
/// `clamp` then bounds the result to [min_value, max_value]. Drivers
/// form a graph over (node, channel, axis); a cycle is refused at
/// `driver_add` time and skipped (counted) if one arrives via load.
struct Driver {
    std::string name;
    std::string source_node;
    Channel source_channel = Channel::Location;
    int source_axis = 0;  ///< 0=x, 1=y, 2=z
    std::string target_node;
    Channel target_channel = Channel::Location;
    int target_axis = 0;
    std::string mode = "linear";
    double scale = 1.0;
    double offset = 0.0;
    bool clamp = false;
    double min_value = 0.0;
    double max_value = 0.0;
    bool enabled = true;
};

/// One NLA strip (v4.0 P6): a clip placed on the timeline and blended
/// over whatever the strips below it (and the active clip) produced.
/// Strips evaluate in vector order. `start` is the first timeline
/// frame; the strip plays the clip `repeat` times at clip speed, so
/// its length is ceil(clip_span * repeat) frames. Influence is
/// `weight` ramped by `fade_in`/`fade_out` frames at the ends.
/// Replace strips lerp the running value toward the strip value by
/// the influence; additive strips add (strip value minus the clip's
/// first-frame value) scaled by the influence, so an additive clip
/// authored around its start pose layers motion without a jump.
struct NlaStrip {
    std::string name;
    std::string clip;
    int start = 1;
    double repeat = 1.0;
    double weight = 1.0;
    int fade_in = 0;
    int fade_out = 0;
    bool additive = false;
    bool enabled = true;
};

/// One image texture held in the scene.
///
/// The bytes are the encoded file as imported or generated (PNG or JPEG),
/// never decoded pixels: kiln has no image decoder, and the exporters need
/// the encoded bytes anyway. Colour textures (base colour, emissive) are
/// sRGB data; data textures (metallic-roughness, normal, occlusion) are
/// linear. Neither is ever converted on the way through, so an imported
/// texture round-trips byte-identically.
struct Texture {
    std::string name;
    std::string mime_type = "image/png";
    std::vector<uint8_t> bytes;
    /// Path the bytes were imported from, empty for generated textures.
    std::string source;
    int width = 0;
    int height = 0;
};

/// What the numbers in Material::albedo mean. DSL-authored colours are
/// sRGB display values (the numbers a person types for "blue"); glTF
/// baseColorFactor and FBX diffuse colours are linear. Before this field
/// existed the GLB exporter converted every material as if sRGB, so a
/// glTF-imported material re-exported came out darker (0.477 -> 0.193).
/// Exporters convert only when the space is SRGB; importers record the
/// space the file's numbers were already in. Texture bytes are unaffected:
/// they are sRGB or linear by slot, never converted.
enum class ColorSpace { SRGB, Linear };

struct Material {
    std::string name = "Material";
    Vec3 albedo{0.72f, 0.73f, 0.76f};
    /// Space of `albedo` (and of the emissive colour derived from it).
    /// SRGB unless an importer recorded otherwise.
    ColorSpace albedo_space = ColorSpace::SRGB;
    float roughness = 0.45f;
    float metallic = 0.0f;
    float emission = 0.0f;
    /// Subsurface scattering (v2.0 P11 slice 2): 0 is opaque, 1 is fully
    /// translucent. The tracer models it as single-pass slab transmission
    /// (Beer-Lambert through the measured thickness, mean free path
    /// `sss_scale` in world units), not a dipole random walk — the model
    /// is named where it is used, so nobody mistakes it for a full BSSRDF.
    float sss = 0.0f;
    float sss_scale = 0.2f;
    /// glTF 2.0 core PBR (v4.0 P5): opacity and its blend mode, whether the
    /// material renders both faces, and the strengths of the normal and
    /// occlusion maps. The exporter writes alphaMode only when it is not
    /// OPAQUE, baseColorFactor carries opacity as its alpha, and
    /// normalTexture.scale / occlusionTexture.strength carry the two
    /// strengths — all four are core glTF properties, not extensions.
    /// AlphaMode::Mask needs alpha_cutoff in (0, 1); Blend ignores it.
    enum class AlphaMode { Opaque, Mask, Blend };
    float opacity = 1.0f;
    AlphaMode alpha_mode = AlphaMode::Opaque;
    float alpha_cutoff = 0.5f;
    bool double_sided = false;
    float normal_scale = 1.0f;
    float occlusion_strength = 1.0f;
    /// Material transmission (v5 slice 6, Jesse Dec 13, 2026): real
    /// light through the material — glass, wing membranes, resin, ice —
    /// instead of opacity faking it. Field semantics follow the glTF
    /// KHR_materials_transmission / _volume / _ior / _specular
    /// extensions so export/import round-trips exactly:
    /// `transmission` is the fraction of diffuse replaced by transmitted
    /// light (0 = opaque, the old behaviour, exports nothing);
    /// `thickness` is the volume depth in world units the attenuation
    /// is measured over (0 = thin-walled, no volume attenuation);
    /// `attenuation_color` is the colour white light becomes after
    /// travelling `attenuation_distance` world units through the volume
    /// (Beer-Lambert per channel; distance <= 0 means infinite, no
    /// attenuation); `ior` is the index of refraction (1.5 glass);
    /// `specular_factor`/`specular_color` scale and tint the dielectric
    /// F0 (KHR_materials_specular). Attenuation/specular colours are
    /// linear, as in glTF.
    float transmission = 0.0f;
    float thickness = 0.0f;
    Vec3 attenuation_color{1, 1, 1};
    float attenuation_distance = 0.0f;  // <= 0: infinite
    float ior = 1.5f;
    float specular_factor = 1.0f;
    Vec3 specular_color{1, 1, 1};
    /// Texture slots, as indices into Scene::textures, or -1 for none.
    int tex_base_color = -1;
    int tex_metallic_roughness = -1;
    int tex_normal = -1;
    int tex_occlusion = -1;
    int tex_emissive = -1;
    /// Which UV set the slots read (TEXCOORD_n). 0 unless set otherwise.
    int texcoord = 0;
};

/// A live constraint: one bone driven by one node, evaluated on demand.
///
/// Constraints are data, not ops: they live in the scene, survive a
/// save/load round trip, and are evaluated by `constraint_apply` (and by
/// `set_frame`, after the clip is applied, so a clip and its constraints
/// compose instead of fighting). `weight` blends between the bone's
/// unconstrained pose (0) and the fully constrained pose (1); the blend
/// is linear in Euler degrees for rotation and in world units for
/// translation, which is documented rather than hidden.
enum class ConstraintType { Parent, Point, Orient, Aim };

struct Constraint {
    std::string name;    ///< unique within the scene; "C_<target>_<type>" when auto-named
    ConstraintType type = ConstraintType::Parent;
    std::string target;  ///< bone name driven by the constraint
    std::string source;  ///< node name driving it
    float weight = 1.0f; ///< 0..1, clamped on add
};

/// Image-based lighting environment (v2.0 P11 slice 2). Either a
/// procedural sky — a gradient from `zenith` to `horizon` above the
/// horizon and `ground` below it, all sRGB like light colours — or a
/// lat-long texture from the scene texture store (`tex` >= 0, PNG).
/// A ray that misses every triangle returns the environment radiance
/// in its direction; surface hits also take diffuse irradiance from
/// it (fixed-quadrature, deterministic) and a cone-sampled specular
/// reflection. The environment sphere is treated as 100 world units
/// away for fog: a ray through fog scatters before it gets there.
struct Environment {
    bool enabled = false;
    /// "sky" (procedural gradient) or "texture" (lat-long texture).
    std::string mode = "sky";
    Vec3 zenith{0.35f, 0.55f, 0.9f};
    Vec3 horizon{0.85f, 0.9f, 1.0f};
    Vec3 ground{0.25f, 0.22f, 0.2f};
    float intensity = 1.0f;
    int tex = -1;
};

/// Homogeneous participating medium (v2.0 P11 slice 2): one density
/// for the whole scene. `density` is sigma_t per world unit;
/// `albedo` is sigma_s / sigma_t (the fraction of interactions that
/// scatter instead of absorbing); `g` is the Henyey-Greenstein
/// asymmetry (-1 back-scattering, 0 isotropic, 1 forward). The Sun is
/// treated as outside the medium, so its shadow rays are not
/// attenuated by fog; Point/Spot lights are attenuated by
/// exp(-density * distance) along the shadow ray.
struct Fog {
    bool enabled = false;
    float density = 0.0f;
    Vec3 albedo{1.0f, 1.0f, 1.0f};
    float g = 0.0f;
};

struct Node {
    uint32_t id = 0;
    std::string name;
    NodeType type = NodeType::Empty;
    Vec3 translation{0, 0, 0};
    Vec3 rotation_deg{0, 0, 0};
    Vec3 scale{1, 1, 1};
    int parent = -1;
    int mesh = -1;
    int material = -1;
    float fov_deg = 50.0f;
    LightType light = LightType::Sun;
    /// sRGB display colour, like Material::albedo. Exporters convert to
    /// linear (glTF KHR_lights_punctual colour and FBX diffuse are both
    /// linear); importers convert back. The intensity is a separate
    /// number and is never folded into the colour on the way through.
    Vec3 light_color{1, 0.96f, 0.90f};
    float light_intensity = 1.0f;
    /// Range in world units for Point/Spot. 0 = unlimited (no falloff
    /// distance is written to the file). Ignored for Sun.
    float light_range = 0.0f;
    /// Spot cone, FULL angle in degrees, 1..180, default 60. Exporters
    /// write the outer half-angle (angle/2) and an inner cone at 0.75x
    /// the outer; the inner cone is not stored, so a re-export uses the
    /// same 0.75 ratio. Ignored for Sun/Point.
    float light_angle_deg = 60.0f;
    Vec3 pose_rot{0, 0, 0};
    Vec3 pose_loc{0, 0, 0};
    float bone_length = 0.2f;
};

/// A value on a graph socket.
///
/// Deliberately a small explicit sum rather than a variant: a node that cannot be
/// fed a real number has to say so, and an agent reading an error needs the type
/// it actually wanted. Mesh sockets are the heavy case and are only populated for
/// them.
struct SockValue {
    enum class Type { Float, Int, Vec3, String, Mesh };
    Type type = Type::Float;
    float f = 0.0f;
    int i = 0;
    Vec3 v{0, 0, 0};
    std::string s;
    Mesh mesh;

    static SockValue of_float(float x) { SockValue r; r.type = Type::Float; r.f = x; return r; }
    static SockValue of_int(int x) { SockValue r; r.type = Type::Int; r.i = x; return r; }
    static SockValue of_vec3(Vec3 x) { SockValue r; r.type = Type::Vec3; r.v = x; return r; }
    static SockValue of_string(std::string x) { SockValue r; r.type = Type::String; r.s = std::move(x); return r; }
    static SockValue of_mesh(Mesh x) { SockValue r; r.type = Type::Mesh; r.mesh = std::move(x); return r; }
};

/// One input of a node instance: either a literal or a link to another node's
/// output. A link always wins over the literal, and the literal is kept so
/// disconnecting a link restores the previous value.
struct SockIn {
    std::string name;
    SockValue literal;
    /// True once a caller has set this literal. Needed to tell "left at its
    /// default, so the input is simply empty" from "explicitly set to something
    /// of the wrong type", which are different mistakes and need different
    /// messages.
    bool literal_set = false;
    int link_node = -1;
    int link_sock = 0;
    bool linked() const { return link_node >= 0; }
};

struct GraphNode {
    std::string type;              ///< registry key
    std::string name;              ///< unique within the graph, for readable ops
    /// For a `group` node, the graph it instantiates. Kept apart from the sockets
    /// because it is structural rather than a value.
    std::string target_graph;
    std::vector<SockIn> inputs;
    int x = 0, y = 0;              ///< layout, so a non-visual agent can place it
};

/// A procedural graph. Evaluation is demand-driven from the output node and
/// calls the real mesh operations, so a graph produces the same geometry the
/// equivalent op sequence would.
/// One exposed input of a graph, so another graph can instantiate it.
///
/// An entry names the socket it drives as well as the value, because a parameter
/// is a binding, not a duplicate of the default: `graph_param graph=parts
/// name=count node=gen socket=count` means "an instance may override gen.count".
struct GraphParam {
    std::string name;              ///< exposed name on the group node
    SockValue::Type type = SockValue::Type::Float;
    SockValue def;                 ///< value used when an instance does not override
    std::string node;              ///< node inside this graph whose socket is driven
    std::string socket;
};

struct NodeGraph {
    std::string name;
    std::vector<GraphNode> nodes;
    int output_node = -1;
    /// Exposed inputs, used when another graph instantiates this one as a group.
    std::vector<GraphParam> params;
    int find_node(const std::string& n) const;
    GraphNode* node_at(int i);
    const GraphNode* node_at(int i) const;
};

/// A node in a material shader graph (v4.0 P5). Unlike the P9 op graph,
/// whose nodes wrap mesh operations, a shader node produces one value
/// for the material model: a float, a colour, a texture reference, or a
/// normal-map binding (texture + scale). Inputs reuse SockIn, so a link
/// always wins over the literal and disconnecting restores it — the same
/// semantics as the op graph, on a different value domain. A node's
/// output type is fixed by its registry entry; linking a float output
/// into a colour socket (or any other mismatch) is refused at
/// evaluation time with both nodes named, never silently converted.
struct ShaderNode {
    std::string type;  ///< registry key
    std::string name;  ///< unique within the graph, for readable ops
    std::vector<SockIn> inputs;
    int x = 0, y = 0;  ///< layout, so a non-visual agent can place it
};

/// A shader graph: one material, expressed as nodes. Evaluation is
/// demand-driven from the single `output` node and resolves to a
/// Material, starting from a base material (the target's current one,
/// or a default) so a socket the graph leaves alone keeps the base
/// value instead of zeroing it. Serialized in scene JSON like the op
/// graphs, so save/load, undo and the journal round-trip it.
struct ShaderGraph {
    std::string name;
    std::vector<ShaderNode> nodes;
    int find_node(const std::string& n) const;
    ShaderNode* node_at(int i);
    const ShaderNode* node_at(int i) const;
};

struct Scene {
    std::string name = "untitled";
    std::vector<Node> nodes;
    std::vector<Mesh> meshes;
    /// B-Rep solids (v2.0 P7 slice 1). Addressed by name, not by node:
    /// a solid is a volume, not a render object; it becomes a mesh
    /// node only through `solid_tessellate`. Serialized in scene JSON
    /// so save/load, undo and the journal all round-trip them.
    std::vector<Solid> solids;
    /// NURBS curves and surfaces (v2.0 P7 slice 2). Addressed by
    /// name, like solids; serialized in scene JSON so save/load,
    /// undo and the journal round-trip them. An entry that fails
    /// validation on load is dropped, never silently repaired.
    std::vector<NurbsCurve> curves;
    std::vector<NurbsSurface> surfaces;
    /// 2D sketches (v2.0 P7 slice 4). Addressed by name, like
    /// solids; serialized in scene JSON so save/load, undo and the
    /// journal round-trip them. An entry that fails validation on
    /// load is dropped, never silently repaired.
    std::vector<Sketch> sketches;
    /// Metaball sets and cloud volumes (v4.0 P8). Addressed by
    /// name, like solids and curves; serialized in scene JSON so
    /// save/load, undo and the journal round-trip them. An entry
    /// that fails validation on load is dropped, never silently
    /// repaired. A metaball set becomes a mesh only through
    /// `metaball_polygonize`; a cloud volume is render state the
    /// path tracer integrates, not a mesh.
    std::vector<MetaballSet> metaballs;
    std::vector<CloudVolume> clouds;
    std::vector<Material> materials;
    std::vector<Texture> textures;
    uint32_t next_id = 1;
    int selection = -1;
    int active_camera = -1;
    EditMode edit_mode = EditMode::Object;
    std::vector<int> face_sel;
    std::vector<Edge> edge_sel;
    std::vector<uint32_t> vert_sel;
    int frame = 1;
    /// Procedural node graphs.
    std::vector<NodeGraph> graphs;

    NodeGraph* graph_named(const std::string& n);
    const NodeGraph* graph_named(const std::string& n) const;
    int find_graph(const std::string& n) const;

    /// Material shader graphs (v4.0 P5). Serialized in scene JSON like
    /// the op graphs, so save/load, undo and the journal round-trip them.
    std::vector<ShaderGraph> shaders;

    ShaderGraph* shader_named(const std::string& n);
    const ShaderGraph* shader_named(const std::string& n) const;
    int find_shader(const std::string& n) const;

    /// Animation clips. Serialized so the journal can replay a build that
    /// animated something, which it previously could not.
    std::vector<Clip> clips;
    int active_clip = -1;

    /// Drivers and NLA strips (v4.0 P6). Serialized in scene JSON
    /// like the clips, so save/load, undo and the journal round-trip
    /// them; an entry naming a node/clip that does not exist is kept
    /// (it may resolve after an import) but skipped at evaluation.
    std::vector<Driver> drivers;
    std::vector<NlaStrip> nla_strips;

    /// Live constraints (see Constraint above). Serialized in scene JSON.
    std::vector<Constraint> constraints;

    /// Render environment: image-based lighting and fog (v2.0 P11
    /// slice 2). Serialized in scene JSON so save/load, undo and the
    /// journal all round-trip them.
    Environment env;
    Fog fog;

    /// Intent compilation state (v3.0 P13 slice 1): the current brief
    /// and everything compiled from it (spec, plan, conformance suite,
    /// style lock). Serialized in scene JSON like every other scene
    /// state, so save/load, undo and the journal round-trip it.
    IntentState intent;

    /// Provenance state (v3.0 P13 slice 3, Family C): generation
    /// seed, embed flag, stamp, change-journal annotations, tamper
    /// baseline manifest, braid commit chain and origin overrides.
    /// Serialized in scene JSON like the intent state.
    ProvenanceState provenance;

    /// Agent-protocol state (v3.0 P13 slice 4, Family D): logical
    /// tick, branches, locks, leases, read-only sessions, namespaces,
    /// idempotency keys, plans, jobs and checkpoints. Serialized in
    /// scene JSON like the intent and provenance state.
    ProtocolState protocol;

    /// Generation state (v3.0 P13 slice 5, Family E): populations,
    /// quarantine, templates, reference lock, weight schedules, retry
    /// log, learned prompt adjustments, coverage plans, curricula and
    /// stored negatives. Serialized in scene JSON like the intent,
    /// provenance and protocol state.
    GenState gen;

    /// mem20 substrate state (v3.0 P13 slice 10, Family J): toolchest
    /// registration, asset catalogue, braid chain, learned skills,
    /// crew fan-outs, split tasks, cross-tool chains, external
    /// labels, failure log, confidence handoffs, capability
    /// advertisement, shared recipes, asset requests, quotas,
    /// lifecycle, release bundles and trump decisions. Serialized in
    /// scene JSON like the other family states.
    MemState mem;

    /// MSPaint-floor state (v3.0 P13 slice 11, Family K): canvas
    /// markers anchored to live nodes. Serialized in scene JSON
    /// like the other family states.
    UxState ux;

    /// Generative-pipeline state (v3.0 P13 slice 12, Family L):
    /// provider registry, revision pins, weight records, workers,
    /// jobs, GPU budgets, pipeline graphs, stage lineage, prompt
    /// cache, repro bundles, camera paths, confidences, quarantine,
    /// review reports, stage contracts and checkout provenance.
    /// Serialized in scene JSON like the other family states.
    GenPipeState genpipe;

    /// Factory state (v3.0 P17 slice 1): the brief-to-catalogue
    /// inbox and kilnz_ground. Serialized in scene JSON like the
    /// other family states.
    FactoryState factory;

    /// Sequencer + motion-tracking state (v4.0 P14): timeline
    /// config, strips and stored track records. Serialized in
    /// scene JSON like the other family states.
    SeqState seq;

    /// FreeCAD-tail state (v4.0 P15): drafts, robot arms and BIM
    /// quantity records. Serialized in scene JSON like the other
    /// family states.
    P15State p15;

    /// Collaborative-modelling state (beyond v3.0, v4.0 slice 10):
    /// presence register and submission registry for modelling
    /// together through the shared journal. Serialized in scene
    /// JSON like the other family states.
    CollabState collab;

    /// Marketplace state (beyond v3.0, v4.0 slice 11): listings
    /// with provenance manifests and frozen GLB payloads, plus the
    /// append-only transaction ledger. Serialized in scene JSON
    /// like the other family states.
    MarketState market;

    /// Reference library (v5 slice 2): reference sets indexed by
    /// subject/view/stage with provenance, measurements as structured
    /// data, OCR-extracted dimension labels. Serialized in scene JSON
    /// like the other family states.
    RefLibState reflib;

    /// Surface detail fields (v5 slice 7): procedural wrinkle/scale/
    /// feather/spot/fur/stripe patterns bound to parts with declared
    /// world feature size. Serialized in scene JSON like the other
    /// family states.
    std::vector<DetailField> detail_fields;

    /// Declared intents (v5 slice 8): the agent's structured statement
    /// of what the model should be — parts, proportions, materials,
    /// style, quality — versioned, with the built plan. Serialized in
    /// scene JSON like the other family states.
    std::vector<DeclaredIntent> declared_intents;

    /// Groom fields (v5 slice 14): hair/fur direction, length and
    /// density fields bound to parts, with presets and physical
    /// states. Serialized in scene JSON like the other family states.
    std::vector<GroomField> groom_fields;

    /// Cloth/soft/membrane bodies (v5 slice 15): declared bodies
    /// with rest-shape snapshots, drape records and quality gates.
    /// Serialized in scene JSON like the other family states.
    std::vector<ClothBody> cloth_bodies;

    /// Declared audio tracks (v6 slice 3): phoneme/beat/envelope/
    /// dialogue tracks for lip-sync, beat and performance
    /// measurement. Serialized in scene JSON like the other
    /// family states.
    std::vector<AudioTrack> audio_tracks;

    /// Declared destruction bodies (v6 slice 4): material class,
    /// integrity, fracture cells, debris pieces, support links
    /// and damage history bound to target nodes. Serialized in
    /// scene JSON like the other family states.
    std::vector<DestructionBody> destruction_bodies;

    /// Declared vegetation (v6 slice 5): species, biome, season,
    /// moisture, health, branch/root segments and leaf clusters.
    /// Serialized in scene JSON like the other family states.
    std::vector<VegetationPlant> vegetation_plants;

    /// Declared buildings (v6 slice 6): style, use, intent,
    /// rooms, openings and modular-kit pieces. Serialized in
    /// scene JSON like the other family states.
    std::vector<ArchBuilding> architecture_buildings;

    /// Declared water bodies (v6 slice 7): kind, level, wave/
    /// flow/tide parameters, splashes and ripples. Serialized
    /// in scene JSON like the other family states.
    std::vector<WaterBody> water_bodies;

    /// Crew collaboration state (v6 slice 8): tasks, reviews,
    /// handoffs, votes, logical tick. Serialized in scene JSON.
    TeamworkState teamwork;

    /// Quality capstone state (v6 slice 9): golden baselines,
    /// quality runs, waivers, release candidates, logical tick.
    /// Serialized in scene JSON.
    CapstoneState capstone;

    /// Delivery & accessibility state (v6 slice 10): profiles,
    /// license/attribution, alt text, manifest pins, tick.
    /// Serialized in scene JSON.
    DeliveryState delivery;

    /// Simulation caches (v7 slice 6): hash-chained captured
    /// solver state (debris/water/cloth) with source fingerprints
    /// for measured staleness. Serialized in scene JSON.
    std::vector<SimCache> sim_caches;

    Clip* active() {
        if (active_clip < 0 || active_clip >= static_cast<int>(clips.size())) return nullptr;
        return &clips[static_cast<size_t>(active_clip)];
    }
    const Clip* active() const {
        if (active_clip < 0 || active_clip >= static_cast<int>(clips.size())) return nullptr;
        return &clips[static_cast<size_t>(active_clip)];
    }
    Clip* clip_named(const std::string& n);
    /// Index of a named clip, or -1. Separate from clip_named because a null
    /// clip is ambiguous between "absent" and "not active".
    int find_clip(const std::string& n) const;
    const Clip* clip_named(const std::string& n) const;

    int find_node(const std::string& name) const;
    int find_node_id(uint32_t id) const;
    Node* node_by_name(const std::string& name);
    const Node* node_by_name(const std::string& name) const;
    std::string unique_name(std::string base) const;
    int add_node(Node n);
    bool remove_node_at(int index);
    Mat4 world_matrix(int index) const;
    Mat4 rest_matrix(int index) const;
    Mesh* selected_mesh();
};

Mesh make_primitive(PrimType type, Vec3 size, int segments = 24);
const char* prim_name(PrimType t);
bool parse_prim(const std::string& s, PrimType& out);
const char* node_type_name(NodeType t);
const char* edit_mode_name(EditMode m);

void mesh_sync_render(Mesh& m);

/// Measured quality of a mesh: topology and size, so an operation can report
/// what it produced instead of leaving the caller to export and guess.
struct MeshStats {
    int faces = 0;
    int verts = 0;
    int boundary_edges = 0;      ///< edges used by exactly one face: a hole
    int nonmanifold_edges = 0;   ///< edges used by more than two faces
    int degenerate_faces = 0;
    int non_finite = 0;
    double surface_area = 0.0;
    double signed_volume = 0.0;
    /// A closed surface has no boundary and no non-manifold edges.
    bool watertight() const { return boundary_edges == 0 && nonmanifold_edges == 0; }
};

MeshStats mesh_stats(const Mesh& m);

/// Move vertices along their normals by layered value noise. Deterministic for a
/// given seed, so a displaced mesh replays byte-identically. `octaves` is 1..8.
bool displace_mesh(Mesh& m, float amplitude, float frequency, int seed, int octaves,
                   bool along_normal);

/// Bind every vertex to up to four of `bone_nodes` with smooth falloff weights,
/// filling `skin`, `joints` and `inv_bind` the way the importers do. A vertex
/// beyond every bone's falloff binds fully to the nearest, so none is left
/// unbound. `falloff` is the bone radius in world units, clamped to (0, 1].
/// `inv_bind` holds the inverse of each bone's rest matrix (the same values
/// `bind_mesh` computes), so at rest the skinning palette is identity and a
/// skinned mesh keeps its shape: identity matrices here would apply each
/// bone's rest translation to the vertices and stretch the mesh.
/// Distances are measured in world space: vertices go through the mesh
/// node's world matrix, the same transform `bind_mesh` applies. Measuring
/// mesh-local vertices against world bone positions binds a translated
/// mesh to whichever bones happen to sit near the origin.
bool skin_mesh(Scene& s, int mesh_node, Mesh& m, const std::vector<int>& bone_nodes,
               float falloff);

/// Expand position-indexed skin weights to render-vertex-indexed weights.
///
/// `Mesh::skin` is indexed by `positions` (that is how `bind_mesh` and the
/// glTF/FBX importers fill it, and how `deform_positions` reads it), but
/// the render mesh (`vertices`) welds on (position, normal, uv), so a
/// flat-shaded or UV-seamed mesh has more render vertices than positions
/// — a textured cube has 8 positions and 24 render vertices. An exporter
/// that reads `skin[render_vertex]` reads past the end of the array; an
/// exporter that checks `skin.size() == vertices.size()` silently drops
/// the skin instead. Both are wrong. This expands by position: every
/// render vertex copies the weights of the source position it was welded
/// from (positions are exact copies, so the match is by quantised
/// position, the same quantisation `mesh_sync_render` welds on).
/// Returns empty when the mesh is not skinned, or when a render vertex
/// cannot be mapped to a source position — in which case the caller must
/// not write skin at all, rather than invent weights.
std::vector<SkinVert> expand_skin_to_render(const Mesh& m);

/// What one node produced when a graph was evaluated, so an agent can check
/// each step instead of only the output: a mesh node reports verts,
/// triangles, volume and bounds, a value node reports the value it computed.
/// Nodes the demand-driven evaluator never reached (not on the path to the
/// output) report evaluated=false and no measurements.
struct GraphNodeOutcome {
    std::string name;
    std::string type;
    bool evaluated = false;
    std::string value_type;  ///< "mesh", "float", "int", "vec3", "string"
    MeshStats stats;         ///< when value_type == "mesh"
    double volume = 0.0;     ///< |signed volume|, when mesh
    bool have_bounds = false;
    float bmin[3] = {0, 0, 0};
    float bmax[3] = {0, 0, 0};
    float f = 0.0f;          ///< when value_type == "float"
    int i = 0;               ///< when value_type == "int"
    Vec3 v{0, 0, 0};         ///< when value_type == "vec3"
    std::string s;           ///< when value_type == "string"
};

/// What a graph evaluation produced, with the measurements an agent needs to
/// check it without rendering anything.
struct GraphResult {
    bool ok = false;
    std::string error;      ///< empty when ok
    std::string failed_node;///< node that failed, for a readable error
    int nodes_evaluated = 0;
    Mesh mesh;
    MeshStats stats;
    std::vector<GraphNodeOutcome> node_outcomes;  ///< one row per graph node
};

/// Graph serialization, shared by the undo snapshot, the json sidecar and the
/// glTF export so there is exactly one format and one implementation of it.
nlohmann::json graph_to_json(const NodeGraph& g);
nlohmann::json graphs_to_json(const std::vector<NodeGraph>& graphs);
void graphs_from_json(const nlohmann::json& arr, std::vector<NodeGraph>& out);

/// Material shader graph (v4.0 P5): a material expressed as nodes, evaluated
/// to the same Material struct `set_material` writes, so a graph and the op
/// sequence it stands for produce the same material. Node types and their
/// sockets (output kind in brackets):
///
///   value(value:float) -> float
///   color(color:vec3) -> vec3
///   texture(texture:string) -> texture
///   mix(a:vec3, b:vec3, factor:float) -> vec3 (or float when a and b are floats)
///   math(a:float, b:float, op:string) -> float
///   normal_map(texture:string, scale:float) -> normal
///   output(base_color:vec3, metallic:float, roughness:float, emissive:float,
///          opacity:float, normal:normal, base_color_tex:texture,
///          mr_tex:texture, occlusion_tex:texture, emissive_tex:texture)
///
/// A texture socket's literal is the texture's name ("" is unset); a normal
/// socket's literal is likewise "" when unset. `math` op is one of
/// add/sub/mul/div/min/max/pow/invert; invert ignores b, division by zero
/// and non-finite results are refused, never produced.
std::vector<std::string> shader_node_types();
/// Input sockets (name + default literal) for the named shader node type,
/// empty when the type is unknown.
std::vector<std::pair<std::string, SockValue>> shader_node_inputs(
    const std::string& type);
/// Default literal of one socket of one shader node type.
SockValue shader_socket_default(const std::string& type, const std::string& socket);
/// Output kind of a shader node type: "float", "vec3", "texture", "normal",
/// or "" for the output node (which has no output) and unknown types.
std::string shader_node_output_kind(const std::string& type);

/// One row of a shader evaluation, so an agent can check what each node
/// produced without rendering anything.
struct ShaderNodeOutcome {
    std::string name;
    std::string type;
    bool evaluated = false;
    std::string value_kind;  ///< "float", "vec3", "texture", "normal"
    float f = 0.0f;          ///< when value_kind == "float"
    Vec3 v{0, 0, 0};         ///< when value_kind == "vec3"
    std::string tex;         ///< texture name, when texture or normal
    float scale = 1.0f;      ///< normal scale, when value_kind == "normal"
};

/// What a shader evaluation produced. `material` starts from `base` and
/// only the sockets the output node resolves change it, so a socket the
/// graph leaves alone keeps the base value.
struct ShaderEvalResult {
    bool ok = false;
    std::string error;        ///< empty when ok
    std::string failed_node;  ///< node that failed, for a readable error
    Material material;
    int nodes_evaluated = 0;
    std::vector<ShaderNodeOutcome> node_outcomes;  ///< one row per graph node
};

/// Evaluate a shader graph to a Material. Demand-driven from the single
/// `output` node with explicit cycle detection; a failure names the node
/// that failed and why. Texture names must resolve to scene textures, and
/// metallic/roughness/opacity/emissive/base_color must be finite and in
/// range — a graph that computes an impossible factor is refused, not
/// clamped, because a material that silently means something else is a
/// lying material.
ShaderEvalResult shader_evaluate(const Scene& scene, const ShaderGraph& g,
                                 const Material& base);

/// Shader graph serialization, in the same name-based format as the op
/// graphs: one format, one implementation, shared by the undo snapshot
/// and the json sidecar.
nlohmann::json shader_to_json(const ShaderGraph& g);
nlohmann::json shaders_to_json(const std::vector<ShaderGraph>& shaders);
void shaders_from_json(const nlohmann::json& arr, std::vector<ShaderGraph>& out);

/// Sockets a `group` node instantiating `target` would expose: one per
/// parameter of that graph. Empty if the graph does not exist.
std::vector<std::pair<std::string, SockValue::Type>> graph_group_inputs(
    const std::vector<NodeGraph>& all, const std::string& target);
/// The exposed parameters themselves, so a caller can seed a group node's
/// sockets with the right defaults. Empty if the graph does not exist.
std::vector<GraphParam> graph_group_params(const std::vector<NodeGraph>& all,
                                           const std::string& target);

/// The op algebra (v2.0 P9 slice 2): a node of type `op` is one Kilnz op,
/// chosen by its `op` socket, and its remaining sockets are that op's
/// parameters. The table is the whole surface an `op` node can wrap: only
/// ops that transform one mesh value into another belong here, and each one
/// calls the same kernel the same-named op calls, so a graph node and the
/// op sequence it stands for produce the same mesh. An op that needs a
/// scene selection, a second mesh, a solid, or a sketch cannot be a node
/// and is not in the table — the node refuses it by name instead of
/// pretending to wrap it.
std::vector<std::string> graph_op_names();
/// Input sockets (after `op` and `mesh`) for the named op, empty if the op
/// is not wrappable. The order is the order run_node reads them in.
std::vector<std::pair<std::string, SockValue::Type>> graph_op_inputs(
    const std::string& op);
/// Rebuild an `op` node's inputs from its `op` socket: the `op` and `mesh`
/// sockets are kept as they are (a linked mesh stays linked), every other
/// socket is replaced by the chosen op's parameters at their defaults.
/// False with `err` set when the `op` socket is empty or names an op the
/// table does not wrap.
bool graph_op_reseed(GraphNode& n, std::string& err);

/// Evaluate `g` from its output node (or `forced_output` when >= 0), resolving
/// `group` nodes against `all`. Reports the failing node and the reason rather
/// than returning a partial mesh. With `scene` given, `scene_mesh` nodes can
/// read meshes (and their modifier stacks) out of the scene; without it they
/// refuse, because there is nothing to read from.
GraphResult evaluate_graph_in(const std::vector<NodeGraph>& all, const NodeGraph& g,
                              int forced_output = -1, const Scene* scene = nullptr);

/// Names of every registered node type, for discovery.
std::vector<std::string> graph_node_types();
/// Canonical graph node type name. The transform nodes bake into mesh
/// vertices, unlike the same-named scene ops that move a node, so since
/// v4.5 they are `mesh_translate` / `mesh_rotate` / `mesh_scale`; the old
/// names are accepted here as documented aliases and canonicalised on
/// creation and load, so no advertised name means two operations.
std::string graph_canonical_node_type(const std::string& type);
/// Input socket names and types for a node type, empty if the type is unknown.
/// `op` returns its two base sockets (`op`, `mesh`); the op-specific
/// sockets come from graph_op_inputs once the op is chosen. `group` returns
/// empty: its sockets come from the target graph's parameters.
std::vector<std::pair<std::string, SockValue::Type>> graph_node_inputs(
    const std::string& type);
/// Default value for one input of a node type, so a caller can set one socket and
/// leave the rest at their defaults.
SockValue graph_socket_default(const std::string& type, const std::string& input);

/// Evaluate `g` from its output node (or `forced_output` when >= 0).
/// Reports the failing node and the reason rather than returning a partial mesh.
GraphResult evaluate_graph(const NodeGraph& g, int forced_output = -1);

/// Resample a closed mesh onto an isosurface extracted from a voxel field.
/// `res` is the target cell count along the longest axis (clamped to 6..192).
/// The result is closed by construction; the extracted surface sits within one
/// cell of the input, so volume error falls as O(h^2).
bool remesh_mesh(const Mesh& in, Mesh& out, int res);

/// Boolean of two closed meshes on a shared voxel grid. `mode`: 0 union,
/// 1 difference (a - b), 2 intersection. Both operands are sampled on one grid
/// over the union of their bounds, so a moved or rotated operand is handled
/// correctly. Requires closed inputs; a holed input has no well-defined inside.
bool boolean_mesh(const Mesh& a, const Mesh& b, Mesh& out, int mode, int res);

void mesh_ensure_faces(Mesh& m);
void mesh_compact(Mesh& m, std::vector<uint32_t>* remap_out = nullptr);
Vec3 face_normal(const Mesh& m, int fi);
Vec3 face_center(const Mesh& m, int fi);
std::vector<int> faces_matching(const Mesh& m, const std::string& region);
std::vector<Edge> edges_of_faces(const Mesh& m, const std::vector<int>& faces);
std::vector<Edge> edge_loop(const Mesh& m, Edge seed);
std::vector<Edge> edge_ring(const Mesh& m, Edge seed);
Edge pick_edge_axis(const Mesh& m, Vec3 axis);
bool extrude_faces(Mesh& m, const std::vector<int>& faces, float amount, std::vector<int>& new_sel);
bool inset_faces(Mesh& m, const std::vector<int>& faces, float amount, std::vector<int>& new_sel);
bool delete_faces_mesh(Mesh& m, const std::vector<int>& faces);
bool loop_cut(Mesh& m, Edge seed, int cuts, std::vector<Edge>& new_sel);
bool bevel_edges(Mesh& m, const std::vector<Edge>& edges, float amount, std::vector<Edge>& new_sel);

/// Modifier stack (v2.0 P9 slice 1). The stack is evaluated on a copy of
/// the base mesh, in order, skipping disabled modifiers; a modifier that
/// cannot run on the geometry it is given fails with the reason named.
/// The evaluated mesh carries no skin, corner attributes or LOD levels:
/// the kernels do not remap them, so keeping them would index the wrong
/// vertices. `modifier_apply` bakes that same stripped geometry.
nlohmann::json modifier_to_json(const Modifier& m);
/// Parse a modifier from JSON (stored form, or the op form which also
/// accepts axis as "x"/"y"/"z" and array offset as axis + spacing).
/// A missing `name` is filled from the type; the caller owns uniqueness.
bool modifier_from_json(const nlohmann::json& j, Modifier& out, std::string& err);
/// A fully built modifier is in range: mirror axis 0..2, array count
/// 2..16 with a non-zero offset, bevel amount > 0 with a non-empty
/// explicit edge list when it does not bevel all edges.
bool modifier_validate(const Modifier& m, std::string& err);
/// Apply the parameters present in `j` to an existing modifier. Only
/// the parameters of the modifier's own type are accepted; a parameter
/// from another type is refused by name, never silently ignored.
bool modifier_apply_params(Modifier& m, const nlohmann::json& j, std::string& err);
/// Apply one modifier to `m` in place, on the caller's copy.
bool apply_modifier(Mesh& m, const Modifier& mod, std::string& err);
/// Evaluate the whole stack on a copy of `base`.
bool evaluate_modifiers(const Mesh& base, Mesh& out, std::string& err);
/// What an export-time modifier evaluation did, for the export
/// result: `applied` names each enabled modifier as
/// "mesh:modifier (type)"; `dropped` names the per-vertex data
/// evaluation strips on those meshes (skin, corner UVs/normals,
/// shape keys — the kernels do not remap them).
struct ExportModifierReport {
    std::vector<std::string> applied;
    std::vector<std::string> dropped;
};
/// Copy `in` to `out` with every mesh's enabled modifier stack
/// evaluated (v4.5): exporters write the evaluated geometry, not
/// the base mesh, and the live scene is never touched. A mesh with
/// no enabled modifiers is copied unchanged, so an unmodified
/// scene exports byte-identically to before. Evaluation failure
/// is an export failure with the modifier named, never a silent
/// fall back to base geometry.
bool scene_evaluated_for_export(const Scene& in, Scene& out,
                                ExportModifierReport& report,
                                std::string& err);
/// The report scene_evaluated_for_export would produce, without
/// evaluating: enabled modifier names and the data evaluation
/// would strip. For export ops that report before/after writing.
ExportModifierReport export_modifier_report(const Scene& scene);
/// One row of an evaluated-outcome report: the geometry after the base
/// (index -1, stage "base") or after one modifier (stage "modifier").
/// `volume` is |signed volume|; a disabled modifier reports the
/// geometry unchanged with applied=false.
struct ModifierStep {
    int index = -1;
    std::string stage = "base";
    std::string name;
    std::string type;
    bool enabled = true;
    bool applied = false;
    MeshStats stats;
    double volume = 0.0;
    bool have_bounds = false;
    float bmin[3] = {0, 0, 0};
    float bmax[3] = {0, 0, 0};
};
/// Evaluate the stack step by step, one row per modifier plus the base.
bool evaluate_modifier_steps(const Mesh& base, std::vector<ModifierStep>& steps,
                             std::string& err);
nlohmann::json modifier_step_json(const ModifierStep& st);
nlohmann::json modifiers_to_json(const std::vector<Modifier>& mods);
std::vector<uint32_t> verts_of_faces(const Mesh& m, const std::vector<int>& faces);
std::vector<uint32_t> verts_matching(const Mesh& m, const std::string& region);
bool translate_verts(Mesh& m, const std::vector<uint32_t>& verts, Vec3 delta);
bool subdivide_faces(Mesh& m, const std::vector<int>& faces, int cuts, std::vector<int>& new_sel);
bool merge_verts(Mesh& m, const std::vector<uint32_t>& verts, uint32_t& survivor);
bool fill_loops(Mesh& m, const std::vector<Edge>& edges, std::vector<int>& new_sel);
bool mirror_mesh(Mesh& m, int axis);
bool solidify_mesh(Mesh& m, float thickness);
bool array_mesh(Mesh& m, int count, Vec3 offset);
bool spin_mesh(Mesh& m, const std::vector<Edge>& profile, int steps, float angle_deg, Vec3 axis, Vec3 center);
bool bridge_loops(Mesh& m, const std::vector<int>& faces, const std::vector<Edge>& edges, std::vector<int>& new_sel);
void mesh_append_transformed(Mesh& dst, const Mesh& src, const Mat4& xform);
Vec3 mesh_centroid(const Mesh& m);
std::vector<Vec3> vertex_normals(const Mesh& m);
bool triangulate_faces(Mesh& m, const std::vector<int>& faces);
bool poke_faces(Mesh& m, const std::vector<int>& faces, std::vector<int>& new_sel);
bool flip_faces(Mesh& m, const std::vector<int>& faces);
bool dissolve_faces(Mesh& m, const std::vector<int>& faces, std::vector<int>& new_sel);
bool duplicate_faces_mesh(Mesh& m, const std::vector<int>& faces, float amount, std::vector<int>& new_sel);
bool split_region(Mesh& m, const std::vector<int>& faces);
bool weld_distance(Mesh& m, float dist);
bool smooth_verts(Mesh& m, const std::vector<uint32_t>& verts, float factor, int iters);
bool push_verts(Mesh& m, const std::vector<uint32_t>& verts, float amount);
bool to_sphere(Mesh& m, const std::vector<uint32_t>& verts, float factor);
bool flatten_verts(Mesh& m, const std::vector<uint32_t>& verts, Vec3 axis);
bool randomize_verts(Mesh& m, const std::vector<uint32_t>& verts, float amount);
bool snap_verts(Mesh& m, const std::vector<uint32_t>& verts, float grid);
bool bisect_mesh(Mesh& m, Vec3 plane_n, float plane_d);
bool connect_verts(Mesh& m, uint32_t a, uint32_t b);
std::vector<int> grow_faces(const Mesh& m, const std::vector<int>& faces);
std::vector<Edge> grow_edges(const Mesh& m, const std::vector<Edge>& edges);
std::vector<uint32_t> grow_verts(const Mesh& m, const std::vector<uint32_t>& verts);
std::vector<int> linked_faces(const Mesh& m, const std::vector<int>& seeds);

nlohmann::json scene_to_json(const Scene& s);
bool scene_from_json(const nlohmann::json& j, Scene& s);

int add_bone(Scene& s, const std::string& name, int parent, Vec3 local, Vec3 rest_rot, float length);
int rig_biped(Scene& s, bool apose);
int rig_quadruped(Scene& s);
int rig_avian(Scene& s);
int rig_insect(Scene& s);
int rig_serpent(Scene& s);
int rig_face(Scene& s);
bool bind_mesh(Scene& s, int mesh_node);
void deform_positions(const Scene& s, int mesh_node, std::vector<Vec3>& out);
/// Build `levels` reduced levels (LOD1..LOD3) for a mesh with the QEM
/// decimator, at the budgets.py fractions of the LOD0 triangle count
/// (0.60 / 0.30 / 0.15). Each level is built from the original mesh, not
/// chained from the previous level, so every level independently meets
/// its own ceiling. A level that cannot reach its ceiling, or whose UVs
/// or skin cannot be preserved, is not built: the function returns false
/// and `err` names the level, the count reached and the ceiling. The
/// two-argument form keeps the old call shape for callers that only
/// need success or failure.
bool build_lods(Mesh& m, int levels, std::string& err);
bool build_lods(Mesh& m, int levels);
nlohmann::json describe_scene(const Scene& s);
bool catmull_clark(Mesh& m, int levels);
bool extrude_individual(Mesh& m, const std::vector<int>& faces, float amount, std::vector<int>& new_sel);
bool symmetrize_mesh(Mesh& m, int axis);
bool shrinkwrap_mesh(Mesh& m, const Mesh& target, float weight);
bool recalc_normals(Mesh& m);
bool decimate_mesh(Mesh& m, float ratio);

/// Quadric error metric decimation. Returns false when no legal collapse
/// remains, which is a real answer: forcing the target is what cost the previous
/// implementation 20-79% of its volume.
bool decimate_qem(Mesh& m, float ratio, int max_collapses);
bool wireframe_mesh(Mesh& m, float thickness);
bool shear_verts(Mesh& m, const std::vector<uint32_t>& verts, Vec3 axis, float factor);
bool rotate_verts(Mesh& m, const std::vector<uint32_t>& verts, Vec3 euler_deg);
bool scale_verts(Mesh& m, const std::vector<uint32_t>& verts, Vec3 scl);
std::vector<int> boundary_faces(const Mesh& m);
std::vector<Mesh> separate_loose_meshes(Mesh& m);
bool ik_two_bone(Scene& s, int tip, Vec3 target_world);
/// Evaluate every stored constraint in order, writing the result onto the
/// bones' pose. Returns the number of constraints applied; a constraint
/// whose target or source is missing is skipped and counted in
/// `skipped_out` (when non-null) rather than failing the whole pass.
int apply_constraints(Scene& s, int* skipped_out);
/// Build the control rig for the bones in the scene: FK controls
/// (`CTRL_<bone>` for every bone) and/or IK controls (`CTRL_<end effector>`
/// for hands, feet, head and hips). `mode` is "fk", "ik" or "both".
/// Controls are Empty nodes parented to the scene root, placed at the
/// bone's world position with its world rotation, so driving one is a
/// world-space operation. Returns the number of controls created.
int build_control_rig(Scene& s, const std::string& mode);
/// Drive one control: set its world transform, then drive its bone — a
/// hand/foot control through two-bone IK to the control's position, a
/// hips/head control by copying its world transform onto the bone, an FK
/// control by copying its world transform onto its bone. Returns false
/// when the control does not exist or its bone has no usable chain.
bool drive_control(Scene& s, const std::string& control, Vec3 translation,
                   bool has_translation, Vec3 rotation_deg, bool has_rotation);
/// Plant one foot (or every foot when `target` is "feet") on the ground
/// plane: two-bone IK toward (foot.x, ground, foot.z). `residual_out`
/// (when non-null) is the distance the foot still sits from the plane
/// after the solve — 0 when the plant reached. Returns false when the
/// foot cannot be planted within 0.01 of the plane (leg too short) or
/// the target is not a foot with a two-bone chain.
bool foot_plant(Scene& s, const std::string& target, float ground, float* residual_out);

/// Weight report, before and after a cleanup pass.
struct WeightReport {
    int verts = 0;
    int zero_weight_before = 0;
    int zero_weight_after = 0;
    float max_sum_dev_before = 0.0f;  ///< worst |sum(weights) - 1| over verts
    float max_sum_dev_after = 0.0f;
    int pruned = 0;                   ///< weights dropped below threshold
    int changed = 0;                  ///< vertices whose weights moved
};
/// Clean the skin weights of one mesh: `mode` is "smooth", "normalise",
/// "prune" or "all". Smooth averages each vertex with its face neighbours
/// (one pass per `iterations`); normalise rescales every vertex so its
/// weights sum to 1 and binds an all-zero vertex fully to its nearest
/// joint; prune drops weights below `threshold` and renormalises.
/// `mesh_world` is the mesh node's world matrix: joint positions are
/// world-space, so the nearest-joint rebind must measure the vertex in
/// world space too.
/// Fills `report` and returns false when the mesh is not skinned, or
/// when any vertex still does not sum to 1 (within 1e-3) afterwards.
bool weight_cleanup(const Mat4& mesh_world, Mesh& m, const std::string& mode,
                    float threshold, int iterations, WeightReport* report);

/// Rig-gate report: the checks a skinned asset must pass to be shippable.
struct RigCheck {
    int meshes = 0;
    int verts = 0;
    int bad_sum = 0;       ///< vertices whose weights do not sum to 1 (within 1e-3)
    int zero_weight = 0;   ///< vertices with no weight at all
    int bad_joint = 0;     ///< weight slots naming a joint that does not exist
    int unbound_bones = 0; ///< bones in the scene bound to no skinned mesh
};
/// Check every skinned mesh in the scene. Returns false when any check
/// fails, with the counts in `report`.
bool rig_check(const Scene& s, RigCheck* report);
/// Evaluate the active clip at `frame` and write the result onto the nodes.
/// Returns the number of channels driven, or 0 when there is no active clip.
int apply_frame(Scene& s, int frame);

/// Evaluate `clip` at `frame` into a map of node name -> (loc, rot, scale).
/// Separated from apply_frame so a clip can be retargeted or inspected without
/// mutating the scene.
struct ClipSample {
    Vec3 location{0, 0, 0};
    Vec3 rotation_deg{0, 0, 0};
    Vec3 scale{1, 1, 1};
};
void sample_clip(const Clip& c, int frame, std::vector<std::pair<std::string, ClipSample>>& out);

/// A sampled pose with channel presence (v4.0 P6). `sample_clip`
/// loses which channels a clip actually drives; NLA blending and
/// baking need presence, because blending a default scale of 1 over
/// a real one would invent motion.
struct AnimSample {
    Vec3 location{0, 0, 0};
    Vec3 rotation_deg{0, 0, 0};
    Vec3 scale{1, 1, 1};
    bool has_location = false;
    bool has_rotation = false;
    bool has_scale = false;
};
void sample_clip_full(const Clip& c, int frame,
                      std::vector<std::pair<std::string, AnimSample>>& out);

/// Influence of an NLA strip at a timeline frame: 0 when disabled,
/// outside its placed range, or naming a missing clip; otherwise
/// weight ramped by the fades. Also reports the clip-local frame.
double nla_strip_influence(const Scene& s, const NlaStrip& strip, int frame,
                           int* local_frame_out);
/// Last timeline frame a strip covers, or start-1 when its clip is
/// missing/empty.
int nla_strip_end(const Scene& s, const NlaStrip& strip);
/// Sample the whole animation stack at `frame`: active clip first,
/// then each enabled NLA strip in order. Drivers are NOT applied
/// here (they read live node values); see apply_drivers.
void sample_animation(const Scene& s, int frame,
                      std::vector<std::pair<std::string, AnimSample>>& out);

/// Evaluate one driver's expression at source value x.
double driver_expression(const Driver& d, double x);
/// True when adding `candidate` would close a dependency cycle
/// among the scene's enabled drivers.
bool driver_creates_cycle(const Scene& s, const Driver& candidate);
/// Apply every enabled driver to the live nodes, in dependency
/// order. Returns how many applied; drivers naming a missing node
/// or caught in a loaded cycle are counted in `skipped_out`.
int apply_drivers(Scene& s, int* skipped_out);
/// Apply drivers onto a sampled pose instead of the live nodes
/// (for anim_bake): source values come from the sample when the
/// channel is present there, else from the live node.
int apply_drivers_to_samples(Scene& s,
                             std::vector<std::pair<std::string, AnimSample>>& samples,
                             int* skipped_out);

/// Point and tangent on a Catmull-Rom spline through `waypoints` at
/// arc-length parameter u in [0,1] (v4.0 P6 motion planning), so
/// equal u steps move equal distances. `closed` wraps the spline.
/// Returns false for fewer than 2 waypoints or a zero-length path;
/// `length_out` receives the measured arc length.
bool motion_path_sample(const std::vector<Vec3>& waypoints, bool closed, double u,
                        Vec3& pos_out, Vec3& tangent_out, double& length_out);

/// Re-map a clip's tracks onto the bones present in `target`, matching by bone
/// name. Tracks with no counterpart are dropped and counted in `dropped_out`
/// rather than being attached to a similar-looking bone. Returns false when the
/// target has no bones or no track survived.
bool retarget_clip(Clip& clip, const Scene& target, int* dropped_out);
bool export_obj(const Scene& scene, const std::string& path, std::string& err);
bool import_obj(Scene& scene, const std::string& path, std::string& err);

}  // namespace kiln
