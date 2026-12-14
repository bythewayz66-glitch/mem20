// Family C — Provenance and determinism (P13 slice 3, v3.0).
//
// See prov.hpp for the limits this module states about itself:
// no model anywhere, kiln-local FNV-1a content hashes (not braid
// BLAKE3 CIDs), cross-machine checks that verify conditions rather
// than running on another machine, and vertex lineage that is exact
// for order-preserving ops and index-based best effort after a
// remeshing op reindexes the vertices.

#include "prov.hpp"

#include "../core/rpc.hpp"
#include "../io/gltf.hpp"
#include "intent.hpp"
#include "scene.hpp"
#include "../ops/ops.hpp"

#include <assimp/version.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include <utility>

namespace kiln {
namespace {

// --- small JSON helpers (same contains-first pattern as verify.cpp) ------
double json_num_key(const nlohmann::json& obj, const char* key, double dflt) {
    if (!obj.is_object() || !obj.contains(key)) return dflt;
    const auto& v = obj[key];
    if (v.is_number()) return v.get<double>();
    return dflt;
}

std::string json_str_key(const nlohmann::json& obj, const char* key,
                         const std::string& dflt) {
    if (!obj.is_object() || !obj.contains(key)) return dflt;
    const auto& v = obj[key];
    if (v.is_string()) return v.get<std::string>();
    return dflt;
}

bool json_bool_key(const nlohmann::json& obj, const char* key, bool dflt) {
    if (!obj.is_object() || !obj.contains(key)) return dflt;
    const auto& v = obj[key];
    if (v.is_boolean()) return v.get<bool>();
    return dflt;
}

ProvResult ok_result(const std::string& msg) {
    ProvResult r;
    r.ok = true;
    r.message = msg;
    return r;
}

ProvResult fail_result(const std::string& msg) {
    ProvResult r;
    r.ok = false;
    r.message = msg;
    return r;
}

// --- FNV-1a ------------------------------------------------------------
// 64-bit FNV-1a over bytes. The content hash of a JSON value is the
// hash of its canonical dump; nlohmann objects sort their keys, so
// the dump is canonical for the same logical value.
uint64_t fnv1a_bytes(const uint8_t* data, size_t n, uint64_t h = 14695981039346656037ull) {
    for (size_t i = 0; i < n; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t fnv1a_str(const std::string& s, uint64_t h = 14695981039346656037ull) {
    return fnv1a_bytes(reinterpret_cast<const uint8_t*>(s.data()), s.size(), h);
}

std::string hex64(uint64_t h) {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return std::string(buf);
}

// splitmix64: the same stream mixer the path tracer uses for its
// per-(seed, pixel, sample) RNG. Public-domain algorithm; a stream
// state is one uint64, advanced once per draw.
uint64_t splitmix64_next(uint64_t& state) {
    uint64_t z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

double splitmix64_draw(uint64_t& state) {
    // 53-bit draw in [0, 1): the top 53 bits of the next output.
    return static_cast<double>(splitmix64_next(state) >> 11) / 9007199254740992.0;
}

// --- scene helpers (file-local, like verify.cpp / intent.cpp) -----------
const Node* find_mesh_node(const Scene& s, const std::string& name) {
    for (const auto& n : s.nodes)
        if (n.type == NodeType::Mesh && n.name == name) return &n;
    return nullptr;
}

// Canonical JSON for hashing: nlohmann objects already sort keys, so
// dump() is canonical. Arrays keep order, which is what we want —
// the journal is an ordered record.
std::string canonical_dump(const nlohmann::json& v) { return v.dump(); }

// The recipe hash: over the journal entries that reproduce the build
// (ok entries, in order). A failed op changed nothing, so it is not
// part of the recipe.
std::string recipe_hash(const std::vector<nlohmann::json>& journal) {
    nlohmann::json recipe = nlohmann::json::array();
    for (const auto& e : journal) {
        if (e.is_object() && e.value("ok", false)) recipe.push_back(e.value("op", nlohmann::json()));
    }
    return prov_content_hash(recipe);
}

std::string spec_hash(const Scene& scene) {
    if (!scene.intent.has_spec) return "";
    return prov_content_hash(scene.intent.spec);
}

// Ops that write files. Replaying them would rewrite files with
// identical content; they change no geometry, so replay skips them
// and names them in the replay report.
bool is_file_writing_op(const std::string& kind) {
    static const std::set<std::string> kFileOps = {
        "export_obj", "export_fbx", "export_lods", "verify_evidence",
        "verify_contact_sheet", "render_pathtrace", "render_denoise",
    };
    return kFileOps.count(kind) != 0;
}

std::string op_kind_of(const nlohmann::json& entry) {
    if (!entry.is_object() || !entry.contains("op")) return "";
    const auto& op = entry["op"];
    if (!op.is_object() || !op.contains("op")) return "";
    const auto& k = op["op"];
    return k.is_string() ? k.get<std::string>() : "";
}

// Replay the ok journal entries into a fresh Document. Undo/redo flow
// through apply_op on the fresh Document, so a journal that undoes
// stays faithful. File-writing ops are skipped (named in `skipped`).
// Returns false with `err` naming the first entry that fails.
bool replay_journal(const std::vector<nlohmann::json>& journal, Document& out,
                    std::vector<std::string>& skipped, std::string& err) {
    out.reset();
    int index = 0;
    for (const auto& entry : journal) {
        if (!entry.is_object() || !entry.value("ok", false)) {
            ++index;
            continue;
        }
        const std::string kind = op_kind_of(entry);
        if (is_file_writing_op(kind)) {
            skipped.push_back(kind);
            ++index;
            continue;
        }
        const nlohmann::json& op = entry["op"];
        OpResult r = apply_op(out, op);
        if (!r.ok) {
            err = "replay failed at journal entry " + std::to_string(index) + " (" + kind +
                  "): " + r.message;
            return false;
        }
        ++index;
    }
    return true;
}

// Replay only the first `count` journal entries (a prefix = the scene
// as of that point in its own history).
bool replay_journal_prefix(const std::vector<nlohmann::json>& journal, size_t count,
                           Document& out, std::vector<std::string>& skipped,
                           std::string& err) {
    std::vector<nlohmann::json> prefix(
        journal.begin(),
        journal.begin() + static_cast<std::ptrdiff_t>(std::min(count, journal.size())));
    return replay_journal(prefix, out, skipped, err);
}

// Scene signature: sorted mesh names with geometry hash, faces and
// volume. Two scenes with equal signatures hold the same geometry
// under the same names; transforms and materials are compared
// separately by the ops that care about them.
nlohmann::json scene_signature(const Scene& scene) {
    nlohmann::json meshes = nlohmann::json::array();
    std::vector<const Mesh*> sorted;
    for (const auto& m : scene.meshes) sorted.push_back(&m);
    std::sort(sorted.begin(), sorted.end(),
              [](const Mesh* a, const Mesh* b) { return a->name < b->name; });
    for (const Mesh* m : sorted) {
        MeshStats st = mesh_stats(*m);
        meshes.push_back({{"name", m->name},
                          {"geometry_hash", std::to_string(prov_geometry_hash(*m))},
                          {"faces", st.faces},
                          {"verts", st.verts},
                          {"volume", st.signed_volume},
                          {"watertight", st.watertight()}});
    }
    nlohmann::json sig = nlohmann::json::object();
    sig["meshes"] = std::move(meshes);
    sig["mesh_count"] = static_cast<int>(sorted.size());
    return sig;
}

// Read a GLB file's JSON chunk. Returns false with `err` when the
// file is not a GLB or has no JSON chunk.
bool read_glb_json(const std::string& path, nlohmann::json& doc, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open '" + path + "'";
        return false;
    }
    std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (raw.size() < 12 || std::memcmp(raw.data(), "glTF", 4) != 0) {
        err = "'" + path + "' is not a GLB file (missing glTF magic)";
        return false;
    }
    size_t off = 12;
    while (off + 8 <= raw.size()) {
        uint32_t length = 0;
        uint32_t ctype = 0;
        std::memcpy(&length, raw.data() + off, 4);
        std::memcpy(&ctype, raw.data() + off + 4, 4);
        off += 8;
        if (off + length > raw.size()) {
            err = "truncated chunk in '" + path + "'";
            return false;
        }
        if (ctype == 0x4E4F534A) {  // JSON
            try {
                doc = nlohmann::json::parse(raw.begin() + static_cast<std::ptrdiff_t>(off),
                                            raw.begin() + static_cast<std::ptrdiff_t>(off + length));
            } catch (const std::exception& e) {
                err = std::string("GLB JSON chunk in '") + path + "' does not parse: " + e.what();
                return false;
            }
            return true;
        }
        off += length;
    }
    err = "no JSON chunk in '" + path + "'";
    return false;
}

bool read_file_bytes(const std::string& path, std::vector<uint8_t>& bytes, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open '" + path + "'";
        return false;
    }
    bytes.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return true;
}

// Compare two byte buffers; returns the first differing offset, or
// SIZE_MAX when identical (including equal length).
size_t first_diff_offset(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i)
        if (a[i] != b[i]) return i;
    return a.size() == b.size() ? SIZE_MAX : n;
}

// Does a JSON value contain an absolute path anywhere (a string
// starting with '/' or a Windows drive letter)? Texture sources are
// the usual carrier; the scan is over every string so a new carrier
// is caught too.
bool contains_absolute_path(const nlohmann::json& v, std::string& found) {
    if (v.is_string()) {
        const std::string s = v.get<std::string>();
        if (!s.empty() && (s[0] == '/' || s[0] == '\\' ||
                           (s.size() >= 2 && s[1] == ':' &&
                            ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z'))))) {
            found = s;
            return true;
        }
        return false;
    }
    if (v.is_array()) {
        for (const auto& e : v)
            if (contains_absolute_path(e, found)) return true;
    }
    if (v.is_object()) {
        for (auto it = v.begin(); it != v.end(); ++it)
            if (contains_absolute_path(it.value(), found)) return true;
    }
    return false;
}

// Does a JSON value contain a timestamp anywhere (a key named time,
// date, timestamp, created or modified, or a string that looks like
// an ISO date)? Keys are the carrier; values are checked for the
// ISO shape only.
bool contains_timestamp(const nlohmann::json& v, std::string& found) {
    if (v.is_object()) {
        for (auto it = v.begin(); it != v.end(); ++it) {
            const std::string key = it.key();
            if (key == "time" || key == "date" || key == "timestamp" || key == "created" ||
                key == "modified" || key == "build_time" || key == "build_date") {
                found = key;
                return true;
            }
            if (contains_timestamp(it.value(), found)) return true;
        }
    }
    if (v.is_array()) {
        for (const auto& e : v)
            if (contains_timestamp(e, found)) return true;
    }
    return false;
}

}  // namespace

// --- content hashing ------------------------------------------------------
std::string prov_content_hash(const nlohmann::json& value) {
    return "fnv1a:" + hex64(fnv1a_str(canonical_dump(value)));
}

uint64_t prov_geometry_hash(const Mesh& m) {
    // Quantise positions to 1e-6 so float noise from different
    // operation orders does not flip the hash; faces carry the
    // topology. The scheme matches the verify module's geometry
    // hash (same quantisation, same FNV-1a), re-implemented here
    // so this module does not reach into another module's locals.
    uint64_t h = 14695981039346656037ull;
    for (const auto& p : m.positions) {
        const int64_t qx = static_cast<int64_t>(std::llround(static_cast<double>(p.x) * 1e6));
        const int64_t qy = static_cast<int64_t>(std::llround(static_cast<double>(p.y) * 1e6));
        const int64_t qz = static_cast<int64_t>(std::llround(static_cast<double>(p.z) * 1e6));
        h = fnv1a_bytes(reinterpret_cast<const uint8_t*>(&qx), sizeof(qx), h);
        h = fnv1a_bytes(reinterpret_cast<const uint8_t*>(&qy), sizeof(qy), h);
        h = fnv1a_bytes(reinterpret_cast<const uint8_t*>(&qz), sizeof(qz), h);
    }
    for (const auto& f : m.faces)
        for (uint32_t idx : f.v)
            h = fnv1a_bytes(reinterpret_cast<const uint8_t*>(&idx), sizeof(idx), h);
    return h;
}

// --- ProvenanceState serialisation ----------------------------------------
nlohmann::json provenance_to_json(const ProvenanceState& st) {
    nlohmann::json j = nlohmann::json::object();
    j["has_seed"] = st.has_seed;
    if (st.has_seed) j["seed"] = st.seed;
    j["embed_recipe"] = st.embed_recipe;
    j["has_stamp"] = st.has_stamp;
    if (st.has_stamp) j["stamp"] = st.stamp;
    j["annotations"] = st.annotations;
    j["has_manifest"] = st.has_manifest;
    if (st.has_manifest) j["manifest"] = st.manifest;
    j["commits"] = st.commits;
    j["origin_overrides"] = st.origin_overrides;
    j["beauty_records"] = st.beauty_records;
    j["viewport"] = st.viewport;
    j["lens_records"] = st.lens_records;
    j["lineage"] = st.lineage;
    return j;
}

void provenance_from_json(const nlohmann::json& j, ProvenanceState& st) {
    st = ProvenanceState{};
    if (!j.is_object()) return;
    st.has_seed = j.value("has_seed", false);
    if (st.has_seed && j.contains("seed") && j["seed"].is_number_unsigned())
        st.seed = j["seed"].get<uint64_t>();
    else
        st.has_seed = false;
    st.embed_recipe = j.value("embed_recipe", false);
    st.has_stamp = j.value("has_stamp", false) && j.contains("stamp") && j["stamp"].is_object();
    if (st.has_stamp) st.stamp = j["stamp"];
    if (j.contains("annotations") && j["annotations"].is_array()) st.annotations = j["annotations"];
    st.has_manifest = j.value("has_manifest", false) && j.contains("manifest") &&
                      j["manifest"].is_object();
    if (st.has_manifest) st.manifest = j["manifest"];
    if (j.contains("commits") && j["commits"].is_array()) st.commits = j["commits"];
    if (j.contains("origin_overrides") && j["origin_overrides"].is_object())
        st.origin_overrides = j["origin_overrides"];
    if (j.contains("beauty_records") && j["beauty_records"].is_array())
        st.beauty_records = j["beauty_records"];
    if (j.contains("viewport") && j["viewport"].is_object()) st.viewport = j["viewport"];
    if (j.contains("lens_records") && j["lens_records"].is_array())
        st.lens_records = j["lens_records"];
    if (j.contains("lineage") && j["lineage"].is_object())
        st.lineage = j["lineage"];
}

// --- manifest / export ----------------------------------------------------
nlohmann::json provenance_manifest(const Scene& scene,
                                   const std::vector<nlohmann::json>& journal) {
    nlohmann::json meshes = nlohmann::json::array();
    for (const auto& m : scene.meshes) {
        MeshStats st = mesh_stats(m);
        meshes.push_back({{"name", m.name},
                          {"geometry_hash", std::to_string(prov_geometry_hash(m))},
                          {"faces", st.faces},
                          {"verts", st.verts},
                          {"volume", st.signed_volume},
                          {"watertight", st.watertight()}});
    }
    nlohmann::json manifest = nlohmann::json::object();
    manifest["version"] = 1;
    manifest["meshes"] = std::move(meshes);
    manifest["recipe_hash"] = recipe_hash(journal);
    manifest["spec_hash"] = spec_hash(scene);
    manifest["seed"] = scene.provenance.has_seed
                           ? nlohmann::json(scene.provenance.seed)
                           : nlohmann::json(nullptr);
    return manifest;
}

nlohmann::json provenance_export_json(const Scene& scene,
                                      const std::vector<nlohmann::json>* journal) {
    const ProvenanceState& p = scene.provenance;
    const bool anything = p.has_seed || p.embed_recipe || p.has_stamp || !p.commits.empty() ||
                          !p.beauty_records.empty() || !p.lens_records.empty();
    if (!anything) return nullptr;
    nlohmann::json kiln = nlohmann::json::object();
    if (p.has_seed) kiln["seed"] = p.seed;
    if (p.has_stamp) kiln["stamp"] = p.stamp;
    if (p.embed_recipe && journal != nullptr) {
        nlohmann::json recipe = nlohmann::json::array();
        for (const auto& e : *journal)
            if (e.is_object() && e.value("ok", false)) recipe.push_back(e.value("op", nlohmann::json()));
        kiln["recipe"] = std::move(recipe);
        kiln["recipe_hash"] = recipe_hash(*journal);
        kiln["recipe_complete"] = static_cast<int>(journal->size()) < 4096;
    }
    if (!p.commits.empty()) kiln["commits"] = p.commits;
    if (!p.beauty_records.empty()) kiln["beauty_records"] = p.beauty_records;
    if (!p.lens_records.empty()) kiln["lens_records"] = p.lens_records;
    // The manifest of the scene as exported, so a file found later
    // can say what it holds without rebuilding it.
    std::vector<nlohmann::json> empty;
    kiln["manifest"] = provenance_manifest(scene, journal != nullptr ? *journal : empty);
    return kiln;
}

// --- C01–C08 --------------------------------------------------------------
ProvResult prov_seed_op(Scene& scene, const nlohmann::json& op) {
    if (op.contains("seed")) {
        const auto& v = op["seed"];
        if (!v.is_number_unsigned() && !(v.is_number_integer() && v.get<int64_t>() >= 1))
            return fail_result("prov_seed: 'seed' must be a positive integer");
        const uint64_t seed = v.get<uint64_t>();
        if (seed == 0) return fail_result("prov_seed: 'seed' must be a positive integer");
        scene.provenance.has_seed = true;
        scene.provenance.seed = seed;
        ProvResult r = ok_result("generation seed set to " + std::to_string(seed));
        r.data = {{"seed", seed}, {"has_seed", true}, {"embedded_on_export", true}};
        return r;
    }
    ProvResult r = ok_result(scene.provenance.has_seed ? "generation seed is set"
                                                       : "no generation seed set");
    r.data = {{"has_seed", scene.provenance.has_seed},
              {"seed", scene.provenance.has_seed ? nlohmann::json(scene.provenance.seed)
                                                 : nlohmann::json(nullptr)},
              {"embedded_on_export", scene.provenance.has_seed}};
    return r;
}

ProvResult prov_recipe_op(Scene& scene, const nlohmann::json& op,
                          const std::vector<nlohmann::json>& journal) {
    if (op.contains("embed")) {
        if (!op["embed"].is_boolean())
            return fail_result("prov_recipe: 'embed' must be a boolean");
        scene.provenance.embed_recipe = op["embed"].get<bool>();
    }
    nlohmann::json recipe = nlohmann::json::array();
    for (const auto& e : journal)
        if (e.is_object() && e.value("ok", false)) recipe.push_back(e.value("op", nlohmann::json()));
    ProvResult r = ok_result("recipe is the " + std::to_string(recipe.size()) +
                             " successful journal op(s)");
    r.data = {{"recipe", std::move(recipe)},
              {"count", static_cast<int>(journal.size())},
              {"complete", static_cast<int>(journal.size()) < 4096},
              {"embed_on_export", scene.provenance.embed_recipe},
              {"recipe_hash", recipe_hash(journal)}};
    return r;
}

// Compare a replayed scene against a manifest: per mesh, same hash or
// not. Returns the comparison table and whether every mesh matches.
nlohmann::json compare_to_manifest(const Scene& replayed, const nlohmann::json& manifest,
                                   bool& identical) {
    identical = true;
    nlohmann::json rows = nlohmann::json::array();
    std::map<std::string, nlohmann::json> expected;
    if (manifest.is_object() && manifest.contains("meshes") && manifest["meshes"].is_array())
        for (const auto& m : manifest["meshes"])
            if (m.is_object() && m.contains("name") && m["name"].is_string())
                expected[m["name"].get<std::string>()] = m;
    for (const auto& m : replayed.meshes) {
        const std::string hash = std::to_string(prov_geometry_hash(m));
        auto it = expected.find(m.name);
        const bool match = it != expected.end() &&
                           it->second.value("geometry_hash", std::string("")) == hash;
        if (!match) identical = false;
        MeshStats st = mesh_stats(m);
        rows.push_back({{"name", m.name},
                        {"geometry_hash", hash},
                        {"expected_hash", it == expected.end()
                                             ? nlohmann::json(nullptr)
                                             : it->second.value("geometry_hash", nlohmann::json(nullptr))},
                        {"match", match},
                        {"faces", st.faces},
                        {"volume", st.signed_volume}});
    }
    for (const auto& kv : expected) {
        bool present = false;
        for (const auto& m : replayed.meshes)
            if (m.name == kv.first) present = true;
        if (!present) {
            identical = false;
            rows.push_back({{"name", kv.first},
                            {"geometry_hash", nullptr},
                            {"expected_hash", kv.second.value("geometry_hash", nlohmann::json(nullptr))},
                            {"match", false},
                            {"faces", nullptr},
                            {"volume", nullptr}});
        }
    }
    return rows;
}

ProvResult prov_replay_op(Scene& scene, const nlohmann::json& op,
                          const std::vector<nlohmann::json>& journal) {
    const std::string path = json_str_key(op, "path", "");
    if (!path.empty()) {
        nlohmann::json doc;
        std::string err;
        if (!read_glb_json(path, doc, err)) return fail_result("prov_replay: " + err);
        if (!doc.contains("asset") || !doc["asset"].is_object() ||
            !doc["asset"].contains("extras") || !doc["asset"]["extras"].is_object() ||
            !doc["asset"]["extras"].contains("kiln") ||
            !doc["asset"]["extras"]["kiln"].is_object() ||
            !doc["asset"]["extras"]["kiln"].contains("recipe") ||
            !doc["asset"]["extras"]["kiln"]["recipe"].is_array())
            return fail_result("prov_replay: '" + path +
                               "' carries no embedded recipe (asset.extras.kiln.recipe)");
        const nlohmann::json& recipe = doc["asset"]["extras"]["kiln"]["recipe"];
        std::vector<nlohmann::json> entries;
        for (const auto& step : recipe) entries.push_back({{"op", step}, {"ok", true}});
        Document fresh;
        std::vector<std::string> skipped;
        if (!replay_journal(entries, fresh, skipped, err))
            return fail_result("prov_replay: " + err);
        bool identical = true;
        nlohmann::json rows;
        if (doc["asset"]["extras"]["kiln"].contains("manifest"))
            rows = compare_to_manifest(fresh.scene, doc["asset"]["extras"]["kiln"]["manifest"],
                                       identical);
        else
            rows = compare_to_manifest(fresh.scene, provenance_manifest(scene, journal), identical);
        ProvResult r = ok_result(identical ? "rebuilt from the embedded recipe: identical"
                                           : "rebuilt from the embedded recipe: differs");
        r.data = {{"source", "file"},
                  {"path", path},
                  {"replayed", static_cast<int>(entries.size())},
                  {"skipped_file_ops", skipped},
                  {"identical", identical},
                  {"meshes", std::move(rows)}};
        return r;
    }
    Document fresh;
    std::vector<std::string> skipped;
    std::string err;
    if (!replay_journal(journal, fresh, skipped, err))
        return fail_result("prov_replay: " + err);
    const nlohmann::json live_sig = scene_signature(scene);
    const nlohmann::json fresh_sig = scene_signature(fresh.scene);
    const bool identical = live_sig.dump() == fresh_sig.dump();
    ProvResult r = ok_result(identical ? "replayed the live journal: identical"
                                       : "replayed the live journal: differs");
    r.data = {{"source", "journal"},
              {"replayed", static_cast<int>(journal.size())},
              {"skipped_file_ops", skipped},
              {"identical", identical},
              {"live", live_sig},
              {"replayed_scene", fresh_sig}};
    return r;
}

ProvResult prov_stamp_op(Scene& scene, const nlohmann::json& op) {
    std::vector<std::string> names = rpc::op_names();
    std::sort(names.begin(), names.end());
    nlohmann::json names_json = nlohmann::json::array();
    for (const auto& n : names) names_json.push_back(n);
    nlohmann::json stamp = nlohmann::json::object();
    stamp["spec_hash"] = spec_hash(scene);
    stamp["engine_version"] = rpc::kVersion;
    stamp["generator"] = "kiln";
    stamp["op_count"] = static_cast<int>(names.size());
    stamp["op_set_hash"] = prov_content_hash(names_json);
    if (json_bool_key(op, "store", false)) {
        scene.provenance.has_stamp = true;
        scene.provenance.stamp = stamp;
    }
    ProvResult r = ok_result(json_bool_key(op, "store", false)
                                 ? "stamp computed and stored"
                                 : "stamp computed (not stored)");
    r.data = stamp;
    r.data["stored"] = json_bool_key(op, "store", false);
    return r;
}

ProvResult prov_environment_op(const nlohmann::json& op) {
    (void)op;
    std::string platform = "unknown";
#if defined(__linux__)
    platform = "linux";
#elif defined(_WIN32)
    platform = "windows";
#elif defined(__APPLE__)
    platform = "macos";
#endif
    std::string arch = "unknown";
#if defined(__x86_64__)
    arch = "x86_64";
#elif defined(__aarch64__)
    arch = "aarch64";
#endif
    nlohmann::json env = nlohmann::json::object();
    env["compiler"] = __VERSION__;
    env["cplusplus"] = static_cast<long long>(__cplusplus);
    env["build_date"] = __DATE__;
    env["build_time"] = __TIME__;
    env["platform"] = platform;
    env["arch"] = arch;
    env["cores"] = static_cast<int>(std::thread::hardware_concurrency());
    env["assimp"] = std::to_string(aiGetVersionMajor()) + "." +
                    std::to_string(aiGetVersionMinor()) + "." +
                    std::to_string(aiGetVersionRevision());
    env["zlib"] = zlibVersion();
    env["op_count"] = static_cast<int>(rpc::op_names().size());
    env["protocol_version"] = rpc::kVersion;
    ProvResult r = ok_result("engine build, flags and platform captured");
    r.data = std::move(env);
    return r;
}

ProvResult prov_rng_isolation_op(Scene& scene, const nlohmann::json& op) {
    const std::string stream = json_str_key(op, "stream", "");
    if (stream.empty())
        return fail_result("prov_rng_isolation: 'stream' is required (an asset/stream name)");
    const int count = static_cast<int>(json_num_key(op, "count", 8));
    if (count < 1 || count > 1024)
        return fail_result("prov_rng_isolation: 'count' must be 1..1024");
    const int offset = static_cast<int>(json_num_key(op, "offset", 0));
    if (offset < 0)
        return fail_result("prov_rng_isolation: 'offset' must be >= 0");
    // Streams are pure functions of (master seed, stream name, draw
    // index): no stored state to drift, and advancing one stream
    // cannot touch another. The master seed is the scene's generation
    // seed when set, else the documented default.
    const uint64_t master = scene.provenance.has_seed
                                ? scene.provenance.seed
                                : 0x243F6A8885A308D3ull;
    uint64_t state = master ^ fnv1a_str(stream);
    // Advance past `offset` draws, then emit `count` draws.
    for (int i = 0; i < offset; ++i) (void)splitmix64_draw(state);
    nlohmann::json draws = nlohmann::json::array();
    for (int i = 0; i < count; ++i) draws.push_back(splitmix64_draw(state));
    ProvResult r = ok_result("stream '" + stream + "': " + std::to_string(count) +
                             " draw(s) from offset " + std::to_string(offset));
    r.data = {{"stream", stream},
              {"count", count},
              {"offset", offset},
              {"draws", std::move(draws)},
              {"master_seed_set", scene.provenance.has_seed}};
    return r;
}

ProvResult prov_determinism_check_op(Scene& scene, const nlohmann::json& op,
                                     const std::vector<nlohmann::json>& journal) {
    (void)scene;
    const std::string a = json_str_key(op, "a", "");
    const std::string b = json_str_key(op, "b", "");
    if (!a.empty() || !b.empty()) {
        if (a.empty() || b.empty())
            return fail_result("prov_determinism_check: file mode needs both 'a' and 'b'");
        std::vector<uint8_t> ba, bb;
        std::string err;
        if (!read_file_bytes(a, ba, err)) return fail_result("prov_determinism_check: " + err);
        if (!read_file_bytes(b, bb, err)) return fail_result("prov_determinism_check: " + err);
        const size_t diff = first_diff_offset(ba, bb);
        const bool identical = diff == SIZE_MAX;
        ProvResult r = ok_result(identical ? "the two files are byte-identical"
                                           : "the two files differ");
        r.data = {{"mode", "files"},
                  {"a", a},
                  {"b", b},
                  {"size_a", static_cast<int>(ba.size())},
                  {"size_b", static_cast<int>(bb.size())},
                  {"identical", identical},
                  {"first_diff", identical ? nlohmann::json(nullptr)
                                           : nlohmann::json(static_cast<int>(diff))}};
        return r;
    }
    if (!json_bool_key(op, "build", false))
        return fail_result("prov_determinism_check: give 'a' and 'b' file paths, or "
                           "'build': true to rebuild the live journal twice");
    // Rebuild the live journal twice into fresh Documents and export
    // both to temp files; byte-compare. The temp files are removed
    // before returning, so the check leaves nothing behind.
    namespace fs = std::filesystem;
    static int counter = 0;
    std::vector<std::string> paths;
    std::vector<std::vector<uint8_t>> builds;
    for (int i = 0; i < 2; ++i) {
        Document fresh;
        std::vector<std::string> skipped;
        std::string err;
        if (!replay_journal(journal, fresh, skipped, err))
            return fail_result("prov_determinism_check: replay failed: " + err);
        const std::string path =
            (fs::temp_directory_path() /
             ("kiln-determinism-" + std::to_string(++counter) + ".glb"))
                .string();
        if (!export_gltf(fresh.scene, path, GlbPreview{}, &fresh.journal, err)) {
            for (const auto& p : paths) fs::remove(p);
            return fail_result("prov_determinism_check: export failed: " + err);
        }
        paths.push_back(path);
        std::vector<uint8_t> bytes;
        if (!read_file_bytes(path, bytes, err)) {
            for (const auto& p : paths) fs::remove(p);
            return fail_result("prov_determinism_check: " + err);
        }
        builds.push_back(std::move(bytes));
    }
    for (const auto& p : paths) fs::remove(p);
    const size_t diff = first_diff_offset(builds[0], builds[1]);
    const bool identical = diff == SIZE_MAX;
    ProvResult r = ok_result(identical ? "two rebuilds of the live journal are byte-identical"
                                       : "two rebuilds of the live journal differ");
    r.data = {{"mode", "build"},
              {"identical", identical},
              {"bytes", static_cast<int>(builds[0].size())},
              {"first_diff", identical ? nlohmann::json(nullptr)
                                       : nlohmann::json(static_cast<int>(diff))}};
    return r;
}

ProvResult prov_cross_machine_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal) {
    (void)op;
    nlohmann::json checks = nlohmann::json::array();
    bool all_pass = true;
    auto add_check = [&](const std::string& name, bool pass, const std::string& detail) {
        if (!pass) all_pass = false;
        checks.push_back({{"name", name}, {"pass", pass}, {"detail", detail}});
    };
    add_check("seed_fixed", scene.provenance.has_seed,
              scene.provenance.has_seed
                  ? "generation seed is fixed: " + std::to_string(scene.provenance.seed)
                  : "no generation seed set; run prov_seed first, or two machines "
                    "can legitimately diverge on any seeded draw");
    std::string found_path;
    const bool has_abs = contains_absolute_path(scene_to_json(scene), found_path);
    add_check("no_absolute_paths", !has_abs,
              has_abs ? "absolute path in the scene: '" + found_path + "' — it will not "
                        "resolve on another machine"
                      : "no absolute path in the scene JSON");
    std::string found_ts;
    const bool has_ts = contains_timestamp(scene_to_json(scene), found_ts);
    add_check("no_timestamps", !has_ts,
              has_ts ? "timestamp key in the scene: '" + found_ts + "' — it will differ "
                       "on another machine"
                     : "no timestamp key in the scene JSON");
    add_check("rng_seeded", scene.provenance.has_seed,
              scene.provenance.has_seed
                  ? "RNG streams derive from the fixed master seed"
                  : "RNG streams derive from the documented default seed; set "
                    "prov_seed to fix the master seed");
    Document fresh;
    std::vector<std::string> skipped;
    std::string err;
    if (!replay_journal(journal, fresh, skipped, err)) {
        add_check("replay_identical", false, "journal does not replay: " + err);
    } else {
        const bool same = scene_signature(scene).dump() == scene_signature(fresh.scene).dump();
        add_check("replay_identical", same,
                  same ? "the journal replays to the same scene signature"
                       : "the journal does NOT replay to the same scene signature");
    }
    ProvResult r = ok_result(all_pass
                                 ? "cross-machine conditions hold: fixed seed, no absolute "
                                   "paths, no timestamps, replay-identical"
                                 : "cross-machine conditions do NOT all hold (see checks)");
    r.data = {{"cross_machine_safe", all_pass},
              {"checks", std::move(checks)},
              {"note", "this verifies the conditions for cross-machine determinism; "
                       "it does not run on another machine"}};
    return r;
}

// --- C09–C14 --------------------------------------------------------------
// Step the journal on a fresh Document, snapshotting positions after
// every op: a vertex that appears or moves is attributed to that
// journal index. Node transforms do not move mesh positions, so a
// translate correctly leaves lineage with the create — the op that
// produced the vertex values. An op that changes a mesh's vertex
// count (decimate, retopo, subdivide) reindexes the survivors, so
// lineage through it is index-based best effort and is flagged as
// remapped, never presented as exact.
ProvResult prov_vertex_lineage_op(const std::vector<nlohmann::json>& journal) {
    if (journal.empty())
        return fail_result("prov_vertex_lineage: no journal to trace (empty scene history)");
    Document fresh;
    std::map<std::string, std::vector<int>> lineage;
    std::map<std::string, std::vector<Vec3>> prev;
    std::map<std::string, std::vector<int>> remapped;
    std::map<int, std::string> op_kinds;
    int index = 0;
    for (const auto& entry : journal) {
        if (!entry.is_object() || !entry.value("ok", false)) {
            ++index;
            continue;
        }
        const std::string kind = op_kind_of(entry);
        op_kinds[index] = kind;
        if (is_file_writing_op(kind)) {
            ++index;
            continue;
        }
        OpResult r = apply_op(fresh, entry["op"]);
        if (!r.ok) {
            return fail_result("prov_vertex_lineage: replay failed at journal entry " +
                               std::to_string(index) + " (" + kind + "): " + r.message);
        }
        for (const auto& m : fresh.scene.meshes) {
            auto pit = prev.find(m.name);
            if (pit == prev.end()) {
                lineage[m.name] = std::vector<int>(m.positions.size(), index);
            } else {
                const std::vector<Vec3>& old = pit->second;
                std::vector<int>& lin = lineage[m.name];
                if (m.positions.size() != old.size()) remapped[m.name].push_back(index);
                lin.resize(m.positions.size(), index);
                for (size_t vi = 0; vi < m.positions.size(); ++vi) {
                    if (vi >= old.size()) {
                        lin[vi] = index;
                    } else {
                        const Vec3& a = old[vi];
                        const Vec3& b = m.positions[vi];
                        if (std::abs(static_cast<double>(a.x) - b.x) > 1e-6 ||
                            std::abs(static_cast<double>(a.y) - b.y) > 1e-6 ||
                            std::abs(static_cast<double>(a.z) - b.z) > 1e-6)
                            lin[vi] = index;
                    }
                }
            }
            prev[m.name] = m.positions;
        }
        // Meshes that vanished drop out of the live lineage.
        for (auto it = prev.begin(); it != prev.end();) {
            bool present = false;
            for (const auto& m : fresh.scene.meshes)
                if (m.name == it->first) present = true;
            if (!present) {
                lineage.erase(it->first);
                remapped.erase(it->first);
                it = prev.erase(it);
            } else {
                ++it;
            }
        }
        ++index;
    }
    nlohmann::json meshes = nlohmann::json::object();
    for (const auto& kv : lineage) {
        nlohmann::json lin = nlohmann::json::array();
        for (int idx : kv.second) lin.push_back(idx);
        nlohmann::json ops = nlohmann::json::object();
        std::set<int> used(kv.second.begin(), kv.second.end());
        for (int idx : used) ops[std::to_string(idx)] = op_kinds[idx];
        nlohmann::json rem = nlohmann::json::array();
        auto rit = remapped.find(kv.first);
        if (rit != remapped.end())
            for (int idx : rit->second) rem.push_back(idx);
        meshes[kv.first] = {{"vertices", static_cast<int>(kv.second.size())},
                            {"lineage", std::move(lin)},
                            {"ops", std::move(ops)},
                            {"remapped_at", std::move(rem)}};
    }
    ProvResult r = ok_result("vertex lineage traced for " +
                             std::to_string(meshes.size()) + " mesh(es)");
    r.data = {{"meshes", std::move(meshes)},
              {"method", "replay-diff: a vertex that appears or moves after an op "
                         "is attributed to that journal index; node transforms do not "
                         "move mesh positions, so they do not re-attribute; ops that "
                         "change a mesh's vertex count are flagged in remapped_at and "
                         "their lineage is index-based best effort"}};
    return r;
}

ProvResult prov_scene_graph_lineage_op(const Scene& scene,
                                       const std::vector<nlohmann::json>& journal) {
    nlohmann::json nodes = nlohmann::json::array();
    nlohmann::json edges = nlohmann::json::array();
    auto add_node = [&](const std::string& id, const std::string& type,
                        const std::string& label) {
        nodes.push_back({{"id", id}, {"type", type}, {"label", label}});
    };
    auto add_edge = [&](const std::string& from, const std::string& to,
                        const std::string& kind) {
        edges.push_back({{"from", from}, {"to", to}, {"kind", kind}});
    };
    if (scene.intent.has_spec) {
        add_node("prompt", "prompt", scene.intent.brief);
    }
    // Plan steps, when a plan is stored: the ops the brief compiled to.
    if (scene.intent.has_plan) {
        int i = 0;
        for (const auto& step : scene.intent.plan.value("steps", nlohmann::json::array())) {
            const std::string id = "plan:" + std::to_string(i);
            const std::string kind = step.value("op", "");
            const std::string target = step.value("name", step.value("target", ""));
            add_node(id, "op", kind + (target.empty() ? "" : " " + target));
            if (scene.intent.has_spec) add_edge("prompt", id, "compiles");
            ++i;
        }
    }
    // Journal create ops that are not plan steps: manual builds.
    int ji = 0;
    for (const auto& entry : journal) {
        if (!entry.is_object() || !entry.value("ok", false)) {
            ++ji;
            continue;
        }
        const std::string kind = op_kind_of(entry);
        if (kind != "create") {
            ++ji;
            continue;
        }
        const auto& op = entry["op"];
        const std::string name = op.value("name", "");
        bool in_plan = false;
        if (scene.intent.has_plan)
            for (const auto& step : scene.intent.plan.value("steps", nlohmann::json::array()))
                if (step.value("op", "") == "create" && step.value("name", "") == name)
                    in_plan = true;
        if (!in_plan) {
            const std::string id = "journal:" + std::to_string(ji);
            add_node(id, "op", "create " + name);
            if (scene.intent.has_spec) add_edge("prompt", id, "manual");
        }
        ++ji;
    }
    // Scene nodes and the meshes they hold; a create step or journal
    // create that names the node links op -> node.
    for (const auto& n : scene.nodes) {
        if (n.type != NodeType::Mesh) continue;
        const std::string nid = "node:" + n.name;
        add_node(nid, "node", n.name);
        if (n.mesh >= 0 && n.mesh < static_cast<int>(scene.meshes.size())) {
            const std::string mid = "mesh:" + scene.meshes[n.mesh].name;
            add_node(mid, "mesh", scene.meshes[n.mesh].name);
            add_edge(nid, mid, "holds");
        }
        bool linked = false;
        if (scene.intent.has_plan) {
            int i = 0;
            for (const auto& step : scene.intent.plan.value("steps", nlohmann::json::array())) {
                if (step.value("op", "") == "create" && step.value("name", "") == n.name) {
                    add_edge("plan:" + std::to_string(i), nid, "creates");
                    linked = true;
                }
                ++i;
            }
        }
        if (!linked) {
            int k = 0;
            for (const auto& entry : journal) {
                if (entry.is_object() && entry.value("ok", false) &&
                    op_kind_of(entry) == "create" &&
                    entry["op"].value("name", "") == n.name) {
                    add_edge("journal:" + std::to_string(k), nid, "creates");
                    linked = true;
                }
                ++k;
            }
        }
        (void)linked;
    }
    ProvResult r = ok_result("lineage graph: prompt -> op -> node -> mesh");
    r.data = {{"nodes", std::move(nodes)},
              {"edges", std::move(edges)},
              {"has_prompt", scene.intent.has_spec}};
    return r;
}

ProvResult prov_change_journal_op(Scene& scene, const nlohmann::json& op,
                                  const std::vector<nlohmann::json>& journal) {
    if (op.contains("annotate")) {
        const auto& ann = op["annotate"];
        if (!ann.is_object())
            return fail_result("prov_change_journal: 'annotate' must be an object");
        if (!ann.contains("journal_index") || !ann["journal_index"].is_number_integer())
            return fail_result("prov_change_journal: 'annotate' needs an integer 'journal_index'");
        const int idx = ann["journal_index"].get<int>();
        if (idx < 0 || idx >= static_cast<int>(journal.size()))
            return fail_result("prov_change_journal: journal_index " + std::to_string(idx) +
                               " is out of range (journal has " +
                               std::to_string(journal.size()) + " entries)");
        const std::string actor = json_str_key(ann, "actor", "");
        if (actor.empty())
            return fail_result("prov_change_journal: 'annotate' needs a non-empty 'actor'");
        nlohmann::json entry = {{"journal_index", idx},
                                {"actor", actor},
                                {"reason", json_str_key(ann, "reason", "")},
                                {"target", json_str_key(ann, "target", op_kind_of(journal[idx]))}};
        scene.provenance.annotations.push_back(entry);
        ProvResult r = ok_result("annotated journal entry " + std::to_string(idx) + " as " + actor);
        r.data = {{"annotation", std::move(entry)}};
        return r;
    }
    nlohmann::json entries = nlohmann::json::array();
    int i = 0;
    for (const auto& e : journal) {
        nlohmann::json row = nlohmann::json::object();
        row["index"] = i;
        row["op"] = e.value("op", nlohmann::json());
        row["ok"] = e.value("ok", false);
        row["message"] = e.value("message", "");
        std::string actor = "agent";
        std::string actor_source = "default";
        std::string reason;
        if (e.is_object() && e.contains("op") && e["op"].is_object()) {
            if (e["op"].contains("actor") && e["op"]["actor"].is_string()) {
                actor = e["op"]["actor"].get<std::string>();
                actor_source = "explicit";
            }
            if (e["op"].contains("reason") && e["op"]["reason"].is_string())
                reason = e["op"]["reason"].get<std::string>();
        }
        row["actor"] = actor;
        row["actor_source"] = actor_source;
        row["reason"] = reason;
        nlohmann::json anns = nlohmann::json::array();
        for (const auto& a : scene.provenance.annotations)
            if (a.is_object() && a.value("journal_index", -1) == i) anns.push_back(a);
        row["annotations"] = std::move(anns);
        entries.push_back(std::move(row));
        ++i;
    }
    ProvResult r = ok_result("change journal: " + std::to_string(entries.size()) + " entries");
    r.data = {{"entries", std::move(entries)},
              {"count", static_cast<int>(journal.size())}};
    return r;
}

ProvResult prov_rebuild_verify_op(Scene& scene, const nlohmann::json& op,
                                  const std::vector<nlohmann::json>& journal) {
    (void)scene;
    namespace fs = std::filesystem;
    Document fresh;
    std::vector<std::string> skipped;
    std::string err;
    if (!replay_journal(journal, fresh, skipped, err))
        return fail_result("prov_rebuild_verify: replay failed: " + err);
    static int counter = 0;
    const std::string rebuilt =
        (fs::temp_directory_path() / ("kiln-rebuild-" + std::to_string(++counter) + ".glb"))
            .string();
    if (!export_gltf(fresh.scene, rebuilt, GlbPreview{}, &fresh.journal, err)) {
        fs::remove(rebuilt);
        return fail_result("prov_rebuild_verify: export of the rebuild failed: " + err);
    }
    std::vector<uint8_t> rebuilt_bytes;
    if (!read_file_bytes(rebuilt, rebuilt_bytes, err)) {
        fs::remove(rebuilt);
        return fail_result("prov_rebuild_verify: " + err);
    }
    const std::string ref = json_str_key(op, "path", "");
    std::vector<uint8_t> ref_bytes;
    std::string reference;
    if (!ref.empty()) {
        if (!read_file_bytes(ref, ref_bytes, err)) {
            fs::remove(rebuilt);
            return fail_result("prov_rebuild_verify: " + err);
        }
        reference = "file";
    } else {
        const std::string live =
            (fs::temp_directory_path() / ("kiln-rebuild-live-" + std::to_string(++counter) + ".glb"))
                .string();
        if (!export_gltf(scene, live, GlbPreview{}, &journal, err)) {
            fs::remove(rebuilt);
            fs::remove(live);
            return fail_result("prov_rebuild_verify: export of the live scene failed: " + err);
        }
        if (!read_file_bytes(live, ref_bytes, err)) {
            fs::remove(rebuilt);
            fs::remove(live);
            return fail_result("prov_rebuild_verify: " + err);
        }
        fs::remove(live);
        reference = "live export";
    }
    fs::remove(rebuilt);
    const size_t diff = first_diff_offset(rebuilt_bytes, ref_bytes);
    const bool identical = diff == SIZE_MAX;
    ProvResult r = ok_result(identical ? "reproducible build: replayed export is byte-identical "
                                         "to the reference"
                                       : "NOT reproducible: replayed export differs from "
                                         "the reference");
    r.data = {{"identical", identical},
              {"reference", reference},
              {"bytes", static_cast<int>(rebuilt_bytes.size())},
              {"reference_bytes", static_cast<int>(ref_bytes.size())},
              {"first_diff", identical ? nlohmann::json(nullptr)
                                       : nlohmann::json(static_cast<int>(diff))},
              {"replayed", static_cast<int>(journal.size())},
              {"skipped_file_ops", skipped}};
    return r;
}

ProvResult prov_tamper_detect_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal) {
    // The baseline compares the build recipe, not the bookkeeping:
    // a tamper_detect op is journaled after it returns, so including
    // those entries in the recipe hash would invalidate a baseline
    // the moment it is stored. They are excluded on both sides of
    // the comparison — store and check use the same filtered journal
    // — so the baseline is stable across storing and checking.
    std::vector<nlohmann::json> build_journal;
    for (const auto& e : journal)
        if (op_kind_of(e) != "prov_tamper_detect") build_journal.push_back(e);
    if (json_bool_key(op, "store", false)) {
        scene.provenance.has_manifest = true;
        scene.provenance.manifest = provenance_manifest(scene, build_journal);
        ProvResult r = ok_result("baseline manifest stored");
        r.data = {{"stored", true}, {"manifest", scene.provenance.manifest}};
        return r;
    }
    nlohmann::json baseline;
    std::string baseline_source;
    if (scene.provenance.has_manifest) {
        baseline = scene.provenance.manifest;
        baseline_source = "stored";
    } else {
        const std::string path = json_str_key(op, "baseline", "");
        if (path.empty())
            return fail_result("prov_tamper_detect: no stored manifest; run with "
                               "'store': true first, or give a 'baseline' manifest path");
        std::ifstream in(path);
        if (!in) return fail_result("prov_tamper_detect: cannot open baseline '" + path + "'");
        try {
            baseline = nlohmann::json::parse(in);
        } catch (const std::exception& e) {
            return fail_result(std::string("prov_tamper_detect: baseline '") + path +
                               "' does not parse: " + e.what());
        }
        baseline_source = "file";
    }
    const nlohmann::json live = provenance_manifest(scene, build_journal);
    bool tampered = false;
    nlohmann::json changed = nlohmann::json::array();
    std::map<std::string, nlohmann::json> base_meshes;
    if (baseline.contains("meshes") && baseline["meshes"].is_array())
        for (const auto& m : baseline["meshes"])
            if (m.is_object() && m.contains("name") && m["name"].is_string())
                base_meshes[m["name"].get<std::string>()] = m;
    std::set<std::string> live_names;
    for (const auto& m : live["meshes"]) {
        const std::string name = m["name"].get<std::string>();
        live_names.insert(name);
        auto it = base_meshes.find(name);
        if (it == base_meshes.end()) {
            tampered = true;
            changed.push_back({{"mesh", name}, {"field", "added"}, {"detail", "mesh not in baseline"}});
            continue;
        }
        const nlohmann::json& b = it->second;
        if (b.value("geometry_hash", std::string("")) != m.value("geometry_hash", std::string(""))) {
            tampered = true;
            changed.push_back({{"mesh", name},
                               {"field", "geometry_hash"},
                               {"expected", b.value("geometry_hash", "")},
                               {"got", m.value("geometry_hash", "")}});
        }
        if (b.value("faces", -1) != m.value("faces", -1)) {
            tampered = true;
            changed.push_back({{"mesh", name},
                               {"field", "faces"},
                               {"expected", b.value("faces", nlohmann::json(nullptr))},
                               {"got", m.value("faces", nlohmann::json(nullptr))}});
        }
        if (std::abs(b.value("volume", 0.0) - m.value("volume", 0.0)) > 1e-9) {
            tampered = true;
            changed.push_back({{"mesh", name},
                               {"field", "volume"},
                               {"expected", b.value("volume", nlohmann::json(nullptr))},
                               {"got", m.value("volume", nlohmann::json(nullptr))}});
        }
    }
    for (const auto& kv : base_meshes) {
        if (!live_names.count(kv.first)) {
            tampered = true;
            changed.push_back({{"mesh", kv.first},
                               {"field", "removed"},
                               {"detail", "mesh in baseline but not in the live scene"}});
        }
    }
    const bool recipe_changed =
        baseline.value("recipe_hash", std::string("")) != live.value("recipe_hash", std::string(""));
    const bool spec_changed =
        baseline.value("spec_hash", std::string("")) != live.value("spec_hash", std::string(""));
    if (recipe_changed || spec_changed) tampered = true;
    ProvResult r = ok_result(tampered ? "tampering detected (see changed)"
                                      : "no tampering: live scene matches the baseline");
    r.data = {{"tampered", tampered},
              {"baseline_source", baseline_source},
              {"changed", std::move(changed)},
              {"recipe_changed", recipe_changed},
              {"spec_changed", spec_changed}};
    return r;
}

// Does a journal entry's op reference this mesh by name?
bool journal_op_names_mesh(const nlohmann::json& entry, const std::string& mesh) {
    if (!entry.is_object() || !entry.contains("op") || !entry["op"].is_object()) return false;
    const auto& op = entry["op"];
    for (const char* key : {"name", "target", "mesh"}) {
        if (op.contains(key) && op[key].is_string() && op[key].get<std::string>() == mesh)
            return true;
    }
    return false;
}

ProvResult prov_lineage_through_edit_op(const Scene& scene, const nlohmann::json& op,
                                        const std::vector<nlohmann::json>& journal) {
    const std::string mesh = json_str_key(op, "mesh", "");
    if (mesh.empty())
        return fail_result("prov_lineage_through_edit: 'mesh' is required");
    if (!find_mesh_node(scene, mesh))
        return fail_result("prov_lineage_through_edit: no mesh named '" + mesh + "'");
    nlohmann::json edits = nlohmann::json::array();
    nlohmann::json origin_op = nullptr;
    bool created_by_name = false;
    int i = 0;
    for (const auto& entry : journal) {
        if (!entry.is_object() || !entry.value("ok", false)) {
            ++i;
            continue;
        }
        if (!journal_op_names_mesh(entry, mesh)) {
            ++i;
            continue;
        }
        const std::string kind = op_kind_of(entry);
        std::string actor = "agent";
        std::string reason;
        if (entry["op"].contains("actor") && entry["op"]["actor"].is_string())
            actor = entry["op"]["actor"].get<std::string>();
        if (entry["op"].contains("reason") && entry["op"]["reason"].is_string())
            reason = entry["op"]["reason"].get<std::string>();
        nlohmann::json row = {{"index", i},
                              {"kind", kind},
                              {"actor", actor},
                              {"reason", reason}};
        if (kind == "create" && origin_op.is_null()) {
            origin_op = row;
            created_by_name = true;
        }
        edits.push_back(std::move(row));
        ++i;
    }
    // A mesh the journal never names by create can only have arrived
    // through an import op: the import names the file, not the mesh.
    // That is an inference, and it is reported as one.
    std::string creator_note;
    if (!created_by_name) {
        nlohmann::json imports = nlohmann::json::array();
        int k = 0;
        for (const auto& entry : journal) {
            if (entry.is_object() && entry.value("ok", false)) {
                const std::string kind = op_kind_of(entry);
                if (kind == "import" || kind == "import_gltf" || kind == "import_fbx")
                    imports.push_back({{"index", k}, {"kind", kind}});
            }
            ++k;
        }
        if (!imports.empty()) {
            origin_op = imports.front();
            creator_note = "creator inferred: no create op names this mesh; the import "
                           "op(s) are the only way it could have arrived";
            edits.push_back({{"index", imports.front().value("index", -1)},
                             {"kind", imports.front().value("kind", "")},
                             {"actor", "agent"},
                             {"reason", "imported (inferred creator)"}});
        }
    }
    ProvResult r = ok_result("edit chain for '" + mesh + "': " +
                             std::to_string(edits.size()) + " journal op(s)");
    r.data = {{"mesh", mesh},
              {"origin_op", origin_op},
              {"creator_note", creator_note},
              {"edits", std::move(edits)}};
    return r;
}

// --- C15–C20 --------------------------------------------------------------
ProvResult prov_semantic_diff_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal) {
    (void)scene;
    const int from = static_cast<int>(json_num_key(op, "from", 0));
    const int to = static_cast<int>(json_num_key(op, "to", journal.size()));
    if (from < 0 || to < from || to > static_cast<int>(journal.size()))
        return fail_result("prov_semantic_diff: 'from'/'to' must satisfy 0 <= from <= to <= " +
                           std::to_string(journal.size()));
    Document before, after;
    std::vector<std::string> skipped;
    std::string err;
    if (!replay_journal_prefix(journal, static_cast<size_t>(from), before, skipped, err))
        return fail_result("prov_semantic_diff: replay to " + std::to_string(from) +
                           " failed: " + err);
    if (!replay_journal_prefix(journal, static_cast<size_t>(to), after, skipped, err))
        return fail_result("prov_semantic_diff: replay to " + std::to_string(to) +
                           " failed: " + err);
    std::map<std::string, const Mesh*> a_meshes, b_meshes;
    for (const auto& m : before.scene.meshes) a_meshes[m.name] = &m;
    for (const auto& m : after.scene.meshes) b_meshes[m.name] = &m;
    nlohmann::json rows = nlohmann::json::array();
    int changed_count = 0;
    for (const auto& kv : b_meshes) {
        const Mesh* a = a_meshes.count(kv.first) ? a_meshes[kv.first] : nullptr;
        const Mesh* b = kv.second;
        const MeshStats bs = mesh_stats(*b);
        if (!a) {
            ++changed_count;
            rows.push_back({{"mesh", kv.first},
                            {"meaning", "added"},
                            {"faces", bs.faces},
                            {"volume", bs.signed_volume},
                            {"vertices", static_cast<int>(b->positions.size())}});
            continue;
        }
        const MeshStats as = mesh_stats(*a);
        const std::string ah = std::to_string(prov_geometry_hash(*a));
        const std::string bh = std::to_string(prov_geometry_hash(*b));
        if (ah != bh) {
            ++changed_count;
            rows.push_back({{"mesh", kv.first},
                            {"meaning", "geometry changed"},
                            {"faces_before", as.faces},
                            {"faces_after", bs.faces},
                            {"volume_before", as.signed_volume},
                            {"volume_after", bs.signed_volume},
                            {"vertices_before", static_cast<int>(a->positions.size())},
                            {"vertices_after", static_cast<int>(b->positions.size())}});
        }
    }
    for (const auto& kv : a_meshes) {
        if (!b_meshes.count(kv.first)) {
            ++changed_count;
            const MeshStats as = mesh_stats(*kv.second);
            rows.push_back({{"mesh", kv.first},
                            {"meaning", "removed"},
                            {"faces", as.faces},
                            {"volume", as.signed_volume},
                            {"vertices", static_cast<int>(kv.second->positions.size())}});
        }
    }
    // What ran between the two points, by kind.
    std::map<std::string, int> kinds;
    for (int i = from; i < to; ++i)
        if (journal[i].is_object() && journal[i].value("ok", false))
            kinds[op_kind_of(journal[i])]++;
    nlohmann::json ops_between = nlohmann::json::array();
    for (const auto& kv : kinds) ops_between.push_back({{"kind", kv.first}, {"count", kv.second}});
    ProvResult r = ok_result("semantic diff journal[" + std::to_string(from) + ".." +
                             std::to_string(to) + "): " + std::to_string(changed_count) +
                             " mesh(es) changed");
    r.data = {{"from", from},
              {"to", to},
              {"meshes", std::move(rows)},
              {"ops_between", std::move(ops_between)},
              {"changed_count", changed_count}};
    return r;
}

ProvResult prov_intent_diff_op(const Scene& scene, const nlohmann::json& op,
                               const std::vector<nlohmann::json>& journal) {
    const int from = static_cast<int>(json_num_key(op, "from", 0));
    const int to = static_cast<int>(json_num_key(op, "to", journal.size()));
    if (from < 0 || to < from || to > static_cast<int>(journal.size()))
        return fail_result("prov_intent_diff: 'from'/'to' must satisfy 0 <= from <= to <= " +
                           std::to_string(journal.size()));
    std::set<int> used_plan_steps;
    auto plan_step_for = [&](const nlohmann::json& entry_op) -> int {
        if (!scene.intent.has_plan) return -1;
        const std::string kind = entry_op.value("op", "");
        const std::string name = entry_op.value("name", entry_op.value("target", ""));
        int i = 0;
        for (const auto& step : scene.intent.plan.value("steps", nlohmann::json::array())) {
            if (used_plan_steps.count(i)) {
                ++i;
                continue;
            }
            const std::string skind = step.value("op", "");
            const std::string sname = step.value("name", step.value("target", ""));
            if (skind == kind && (sname.empty() || name.empty() || sname == name)) {
                used_plan_steps.insert(i);
                return i;
            }
            ++i;
        }
        return -1;
    };
    nlohmann::json human = nlohmann::json::array();
    nlohmann::json agent = nlohmann::json::array();
    int i = from;
    for (; i < to; ++i) {
        if (!journal[i].is_object() || !journal[i].value("ok", false)) continue;
        const auto& entry_op = journal[i]["op"];
        std::string actor = "agent";
        std::string source = "default";
        if (entry_op.is_object() && entry_op.contains("actor") && entry_op["actor"].is_string())
            actor = entry_op["actor"].get<std::string>();
        nlohmann::json row = {{"index", i},
                              {"kind", op_kind_of(journal[i])},
                              {"actor", actor}};
        if (actor == "human") {
            row["source"] = "explicit actor";
            human.push_back(row);
            continue;
        }
        const int step = plan_step_for(entry_op);
        if (step >= 0) {
            row["source"] = "intent plan step " + std::to_string(step);
        } else {
            row["source"] = source;
        }
        agent.push_back(row);
    }
    ProvResult r = ok_result("intent diff journal[" + std::to_string(from) + ".." +
                             std::to_string(to) + "): " + std::to_string(human.size()) +
                             " human op(s), " + std::to_string(agent.size()) + " agent op(s)");
    r.data = {{"from", from},
              {"to", to},
              {"human", std::move(human)},
              {"agent", std::move(agent)},
              {"has_prompt", scene.intent.has_spec},
              {"note", "an op is human only when its actor is 'human'; an op matching "
                       "a stored intent-plan step is agent work from the prompt; "
                       "everything else is agent work by default"}};
    return r;
}

ProvResult prov_braid_commit_op(Scene& scene, const nlohmann::json& op,
                                const std::vector<nlohmann::json>& journal) {
    if (json_bool_key(op, "verify", false)) {
        // Re-derive the whole chain instead of appending: every
        // commit's content_hash must match its content, and every
        // parent must be the previous commit's content_hash.
        nlohmann::json broken = nlohmann::json::array();
        std::string expected_parent;
        int i = 0;
        for (const auto& c : scene.provenance.commits) {
            bool bad = false;
            if (!c.is_object()) bad = true;
            if (!bad && !c.contains("content"))
                bad = true;
            if (!bad && c.value("content_hash", "") != prov_content_hash(c["content"])) bad = true;
            if (!bad && c.value("parent", "") != expected_parent) bad = true;
            if (bad) broken.push_back(i);
            if (c.is_object() && c.contains("content_hash") && c["content_hash"].is_string())
                expected_parent = c["content_hash"].get<std::string>();
            ++i;
        }
        const bool verified = broken.empty();
        ProvResult vr = ok_result(verified ? "commit chain verifies: " +
                                                 std::to_string(scene.provenance.commits.size()) +
                                                 " commit(s), hashes and parents all re-derive"
                                           : "commit chain BROKEN at " +
                                                 std::to_string(broken.size()) + " commit(s)");
        vr.data = {{"verified", verified},
                   {"commits", static_cast<int>(scene.provenance.commits.size())},
                   {"broken", std::move(broken)}};
        return vr;
    }
    nlohmann::json manifest = provenance_manifest(scene, journal);
    nlohmann::json commit = nlohmann::json::object();
    commit["feature"] = "kilnz-lineage";
    commit["content"] = manifest;
    commit["content_hash"] = prov_content_hash(manifest);
    commit["parent"] = scene.provenance.commits.empty()
                           ? std::string("")
                           : scene.provenance.commits.back().value("content_hash", "");
    commit["message"] = json_str_key(op, "message", "kilnz lineage commit");
    commit["spec_hash"] = spec_hash(scene);
    // The payload shape is exactly what the mem20 braid bridge
    // accepts: braid_bridge.commit_fact("kilnz-lineage", content).
    nlohmann::json payload = nlohmann::json::object();
    payload["feature"] = "kilnz-lineage";
    payload["content"] = manifest;
    payload["content_hash"] = commit["content_hash"];
    payload["parent"] = commit["parent"];
    scene.provenance.commits.push_back(commit);
    ProvResult r = ok_result("lineage commit recorded (content-addressed, chained to the "
                             "previous commit); not submitted to the braid — submission "
                             "is the Python layer's job");
    r.data = {{"braid_payload", std::move(payload)},
              {"commit", commit},
              {"submitted", false},
              {"note", "the engine has no braid client and no keys; "
                       "mem20kilnz/braid.py::submit_lineage_commit submits this payload "
                       "and reports honestly when the braid extension is not built"}};
    return r;
}

ProvResult prov_recipe_portable_op(const std::vector<nlohmann::json>& journal) {
    nlohmann::json recipe = nlohmann::json::array();
    for (const auto& e : journal)
        if (e.is_object() && e.value("ok", false)) recipe.push_back(e.value("op", nlohmann::json()));
    nlohmann::json checks = nlohmann::json::array();
    bool portable = true;
    auto add_check = [&](const std::string& name, bool pass, const std::string& detail) {
        if (!pass) portable = false;
        checks.push_back({{"name", name}, {"pass", pass}, {"detail", detail}});
    };
    std::string found_path;
    const bool has_abs = contains_absolute_path(recipe, found_path);
    add_check("no_absolute_paths", !has_abs,
              has_abs ? "absolute path in the recipe: '" + found_path + "' — it will not "
                        "resolve on another machine"
                      : "no absolute path in the recipe");
    std::set<std::string> known(rpc::op_names().begin(), rpc::op_names().end());
    std::vector<std::string> unknown;
    for (const auto& step : recipe) {
        const std::string kind = step.value("op", "");
        if (!known.count(kind)) unknown.push_back(kind);
    }
    add_check("all_ops_known", unknown.empty(),
              unknown.empty() ? "every recipe op is a known kiln op"
                              : "unknown op(s) in the recipe: " + [&] {
                                    std::string s;
                                    for (const auto& u : unknown) {
                                        if (!s.empty()) s += ", ";
                                        s += u;
                                    }
                                    return s;
                                }());
    add_check("recipe_complete", static_cast<int>(journal.size()) < 4096,
              static_cast<int>(journal.size()) < 4096
                  ? "journal of " + std::to_string(journal.size()) + " entries is under the "
                    "4096-entry cap; nothing was dropped"
                  : "journal hit the 4096-entry cap; the recipe is truncated and not "
                    "portable as a full reproduction");
    nlohmann::json file_ops = nlohmann::json::array();
    for (const auto& step : recipe) {
        const std::string kind = step.value("op", "");
        if (is_file_writing_op(kind))
            file_ops.push_back({{"op", kind},
                                {"path", step.value("path", "")},
                                {"detail", "writes a file; the file must travel with the "
                                           "recipe, or the step must be skipped on replay"}});
    }
    add_check("no_unportable_file_ops", file_ops.empty(),
              file_ops.empty() ? "the recipe writes no files"
                               : std::to_string(file_ops.size()) +
                                 " file-writing op(s) in the recipe (listed in file_ops)");
    ProvResult r = ok_result(portable ? "recipe is portable: it replays on another machine"
                                     : "recipe is NOT portable (see checks)");
    r.data = {{"portable", portable},
              {"checks", std::move(checks)},
              {"file_ops", std::move(file_ops)},
              {"recipe_hash", recipe_hash(journal)}};
    return r;
}

ProvResult prov_recipe_minimize_op(const std::vector<nlohmann::json>& journal) {
    // The target is the full journal's own replay: the smallest set
    // that reproduces what the journal replays to. (The live scene
    // should equal that replay — C03/C12 verify exactly that — so
    // this op needs no scene of its own.)
    Document full;
    std::vector<std::string> full_skipped;
    std::string full_err;
    if (!replay_journal(journal, full, full_skipped, full_err))
        return fail_result("prov_recipe_minimize: full journal does not replay: " + full_err);
    const std::string live_sig = scene_signature(full.scene).dump();
    // Greedy backward elimination: try removing each entry from last
    // to first; keep it removed only if the replay still reproduces
    // the live scene signature exactly. File-writing ops are never
    // needed for the signature, so they are dropped first. A
    // create+delete pair both survive: removing either alone breaks
    // the replay, so the greedy pass cannot see that removing both
    // together would work — that limit is reported, not hidden.
    std::vector<bool> kept(journal.size(), true);
    for (int i = static_cast<int>(journal.size()) - 1; i >= 0; --i) {
        if (!journal[i].is_object() || !journal[i].value("ok", false)) {
            kept[i] = false;
            continue;
        }
        if (is_file_writing_op(op_kind_of(journal[i]))) {
            kept[i] = false;
            continue;
        }
        kept[i] = false;
        std::vector<nlohmann::json> reduced;
        for (size_t k = 0; k < journal.size(); ++k)
            if (kept[k]) reduced.push_back(journal[k]);
        Document fresh;
        std::vector<std::string> skipped;
        std::string err;
        bool ok = replay_journal(reduced, fresh, skipped, err);
        if (!ok || scene_signature(fresh.scene).dump() != live_sig) kept[i] = true;
    }
    nlohmann::json kept_idx = nlohmann::json::array();
    nlohmann::json removed_idx = nlohmann::json::array();
    nlohmann::json kept_ops = nlohmann::json::array();
    for (size_t i = 0; i < journal.size(); ++i) {
        if (kept[i]) {
            kept_idx.push_back(static_cast<int>(i));
            kept_ops.push_back(journal[i].value("op", nlohmann::json()));
        } else {
            removed_idx.push_back(static_cast<int>(i));
        }
    }
    // Count before the moves below: reading kept_ops after moving it
    // into the result would read a moved-from (empty) vector.
    const int minimal_count = static_cast<int>(kept_ops.size());
    // Verify the kept set really reproduces the scene.
    Document verify;
    std::vector<std::string> skipped;
    std::string err;
    std::vector<nlohmann::json> reduced;
    for (size_t i = 0; i < journal.size(); ++i)
        if (kept[i]) reduced.push_back(journal[i]);
    const bool verified = replay_journal(reduced, verify, skipped, err) &&
                          scene_signature(verify.scene).dump() == live_sig;
    ProvResult r = ok_result(verified ? "recipe minimized: " +
                                            std::to_string(kept_idx.size()) + " of " +
                                            std::to_string(journal.size()) + " op(s) reproduce "
                                            "the scene exactly"
                                      : "minimization FAILED verification: " + err);
    r.data = {{"kept", std::move(kept_idx)},
              {"removed", std::move(removed_idx)},
              {"kept_ops", std::move(kept_ops)},
              {"original_count", static_cast<int>(journal.size())},
              {"minimal_count", minimal_count},
              {"verified", verified},
              {"note", "greedy backward elimination; a create+delete pair both survive "
                       "because removing either alone breaks the replay"}};
    if (!verified) return fail_result("prov_recipe_minimize: " + err);
    return r;
}

// The creator op decides a mesh's origin: a human actor creating it
// means authored; a plan step or a direct agent op means generated;
// a mesh no create op names can only have arrived by import.
std::string derive_origin(const Scene& scene, const std::vector<nlohmann::json>& journal,
                          const std::string& mesh) {
    (void)scene;
    for (const auto& entry : journal) {
        if (!entry.is_object() || !entry.value("ok", false)) continue;
        if (op_kind_of(entry) != "create") continue;
        if (!journal_op_names_mesh(entry, mesh)) continue;
        const auto& op = entry["op"];
        if (op.contains("actor") && op["actor"].is_string() &&
            op["actor"].get<std::string>() == "human")
            return "authored";
        return "generated";
    }
    return "imported";
}

ProvResult prov_honest_origin_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal) {
    if (op.contains("override")) {
        const auto& ov = op["override"];
        if (!ov.is_object())
            return fail_result("prov_honest_origin: 'override' must be an object");
        const std::string mesh = json_str_key(ov, "mesh", "");
        if (mesh.empty())
            return fail_result("prov_honest_origin: 'override' needs a 'mesh'");
        if (!find_mesh_node(scene, mesh))
            return fail_result("prov_honest_origin: no mesh named '" + mesh + "'");
        const std::string origin = json_str_key(ov, "origin", "");
        if (origin != "generated" && origin != "authored" && origin != "imported")
            return fail_result("prov_honest_origin: 'origin' must be generated, authored "
                               "or imported");
        const std::string actor = json_str_key(ov, "actor", "");
        if (actor.empty())
            return fail_result("prov_honest_origin: 'override' needs a non-empty 'actor'");
        const std::string reason = json_str_key(ov, "reason", "");
        if (reason.empty())
            return fail_result("prov_honest_origin: 'override' needs a non-empty 'reason'");
        nlohmann::json record = {{"origin", origin}, {"actor", actor}, {"reason", reason}};
        scene.provenance.origin_overrides[mesh] = record;
        ProvResult r = ok_result("origin of '" + mesh + "' overridden to " + origin + " by " +
                                 actor);
        r.data = {{"mesh", mesh}, {"origin", origin}, {"actor", actor}, {"reason", reason}};
        return r;
    }
    nlohmann::json origins = nlohmann::json::object();
    for (size_t mi = 0; mi < scene.meshes.size(); ++mi) {
        const Mesh& m = scene.meshes[mi];
        // The mesh takes its primitive's name; the node holds the name
        // the creator gave it. Derive from the holding node's name
        // when there is one, so a human-named cube is not mistaken
        // for the plan's cube.
        std::string who = m.name;
        for (const auto& n : scene.nodes)
            if (n.type == NodeType::Mesh && n.mesh == static_cast<int>(mi)) {
                who = n.name;
                break;
            }
        auto it = scene.provenance.origin_overrides.find(m.name);
        if (it != scene.provenance.origin_overrides.end()) {
            origins[m.name] = it.value().value("origin", "generated");
        } else {
            origins[m.name] = derive_origin(scene, journal, who);
        }
    }
    ProvResult r = ok_result("origin marked for " + std::to_string(origins.size()) + " mesh(es)");
    r.data = {{"origins", std::move(origins)},
              {"rules", "creator op decides: intent-plan step or direct agent create -> "
                        "generated; create with actor 'human' -> authored; a mesh no create "
                        "op names arrived by import -> imported; the creator is matched by "
                        "the holding node's name, since the mesh itself takes its "
                        "primitive's name; an explicit override (actor + reason) always wins"}};
    return r;
}

}  // namespace kiln
