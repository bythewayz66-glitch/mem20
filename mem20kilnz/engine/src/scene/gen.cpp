// Family E — Generation strategy (P13 slice 5, v3.0).
//
// Deterministic seeded variation of Family A intent plans, scored
// by a named weighted fitness over measured components. See gen.hpp
// for the limits of what this is and is not.

#include "gen.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>

#include "../ops/ops.hpp"
#include "intent.hpp"
#include "scene.hpp"
#include "verify.hpp"

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Determinism and small helpers
// ---------------------------------------------------------------------------

uint64_t splitmix64(uint64_t& x) {
    uint64_t z = (x += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

double rnd01(uint64_t& x) { return (splitmix64(x) >> 11) * (1.0 / 9007199254740992.0); }

double clamp01(double v) { return v < 0.0 ? 0.0 : (v > 1.0 ? 1.0 : v); }

std::string lower_copy(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> split_words(const std::string& s) {
    std::vector<std::string> words;
    std::string cur;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c))) {
            cur.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else if (!cur.empty()) {
            words.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.empty()) words.push_back(cur);
    return words;
}

bool json_bool(const nlohmann::json& j, const char* key, bool def = false) {
    return j.contains(key) && j[key].is_boolean() ? j[key].get<bool>() : def;
}

double json_num(const nlohmann::json& j, const char* key, double def) {
    return j.contains(key) && j[key].is_number() ? j[key].get<double>() : def;
}

std::string json_str(const nlohmann::json& j, const char* key, const std::string& def = "") {
    return j.contains(key) && j[key].is_string() ? j[key].get<std::string>() : def;
}

// ---------------------------------------------------------------------------
// Geometry measurement (local copies; the equivalents in proto.cpp and
// intent.cpp are file-local, so Family E measures for itself)
// ---------------------------------------------------------------------------

int mesh_triangle_count(const Mesh& m) {
    int tris = 0;
    for (const auto& f : m.faces) tris += static_cast<int>(f.v.size()) - 2;
    return tris;
}

int scene_triangle_count(const Scene& s) {
    int total = 0;
    for (const auto& m : s.meshes) total += mesh_triangle_count(m);
    return total;
}

double mesh_volume(const Mesh& m) {
    // Signed tetrahedron volume, absolute value.
    double vol = 0.0;
    for (const auto& f : m.faces) {
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            const Vec3& a = m.positions[f.v[0]];
            const Vec3& b = m.positions[f.v[i]];
            const Vec3& c = m.positions[f.v[i + 1]];
            vol += a.x * (b.y * c.z - b.z * c.y) - a.y * (b.x * c.z - b.z * c.x) +
                   a.z * (b.x * c.y - b.y * c.x);
        }
    }
    return std::abs(vol) / 6.0;
}

double scene_volume(const Scene& s) {
    double total = 0.0;
    for (const auto& m : s.meshes) total += mesh_volume(m);
    return total;
}

void mesh_bounds(const Mesh& m, double lo[3], double hi[3]) {
    lo[0] = lo[1] = lo[2] = 1e30;
    hi[0] = hi[1] = hi[2] = -1e30;
    for (const auto& v : m.positions) {
        lo[0] = std::min(lo[0], static_cast<double>(v.x));
        lo[1] = std::min(lo[1], static_cast<double>(v.y));
        lo[2] = std::min(lo[2], static_cast<double>(v.z));
        hi[0] = std::max(hi[0], static_cast<double>(v.x));
        hi[1] = std::max(hi[1], static_cast<double>(v.y));
        hi[2] = std::max(hi[2], static_cast<double>(v.z));
    }
    if (m.positions.empty()) lo[0] = lo[1] = lo[2] = hi[0] = hi[1] = hi[2] = 0.0;
}

void scene_bounds(const Scene& s, double lo[3], double hi[3]) {
    lo[0] = lo[1] = lo[2] = 1e30;
    hi[0] = hi[1] = hi[2] = -1e30;
    bool any = false;
    for (const auto& m : s.meshes) {
        if (m.positions.empty()) continue;
        any = true;
        double mlo[3], mhi[3];
        mesh_bounds(m, mlo, mhi);
        for (int a = 0; a < 3; ++a) {
            lo[a] = std::min(lo[a], mlo[a]);
            hi[a] = std::max(hi[a], mhi[a]);
        }
    }
    if (!any) lo[0] = lo[1] = lo[2] = hi[0] = hi[1] = hi[2] = 0.0;
}

/// Feature vector: [log10(triangles+1), cbrt(volume), bbox dx, dy,
/// dz, albedo r, g, b]. The bbox is the union over the scene's
/// meshes; albedo is the mean of the scene's material albedos.
nlohmann::json feature_vector(const Scene& s) {
    double lo[3], hi[3];
    scene_bounds(s, lo, hi);
    Vec3 albedo{0.72f, 0.73f, 0.76f};
    if (!s.materials.empty()) {
        double r = 0, g = 0, b = 0;
        for (const auto& m : s.materials) {
            r += m.albedo.x;
            g += m.albedo.y;
            b += m.albedo.z;
        }
        const double n = static_cast<double>(s.materials.size());
        albedo = {static_cast<float>(r / n), static_cast<float>(g / n),
                  static_cast<float>(b / n)};
    }
    const double vol = scene_volume(s);
    nlohmann::json v = nlohmann::json::array();
    v.push_back(std::log10(static_cast<double>(scene_triangle_count(s)) + 1.0));
    v.push_back(std::cbrt(vol));
    v.push_back(hi[0] - lo[0]);
    v.push_back(hi[1] - lo[1]);
    v.push_back(hi[2] - lo[2]);
    v.push_back(static_cast<double>(albedo.x));
    v.push_back(static_cast<double>(albedo.y));
    v.push_back(static_cast<double>(albedo.z));
    return v;
}

/// Min-max normalize a set of feature vectors, dimension by
/// dimension. A dimension whose range is 0 carries no signal and is
/// dropped (its normalized value is 0 for every vector).
std::vector<std::vector<double>> normalize_features(const std::vector<nlohmann::json>& vecs,
                                                    std::vector<int>& kept) {
    kept.clear();
    if (vecs.empty()) return {};
    const size_t dims = vecs[0].size();
    std::vector<double> mn(dims, 1e30), mx(dims, -1e30);
    for (const auto& v : vecs)
        for (size_t d = 0; d < dims; ++d) {
            mn[d] = std::min(mn[d], v[d].get<double>());
            mx[d] = std::max(mx[d], v[d].get<double>());
        }
    for (size_t d = 0; d < dims; ++d)
        if (mx[d] - mn[d] > 1e-12) kept.push_back(static_cast<int>(d));
    std::vector<std::vector<double>> out;
    for (const auto& v : vecs) {
        std::vector<double> row;
        for (int d : kept) row.push_back((v[d].get<double>() - mn[d]) / (mx[d] - mn[d]));
        out.push_back(row);
    }
    return out;
}

/// Euclidean distance over the kept (normalized) dimensions,
/// divided by sqrt(dims), so the distance is in [0, 1].
double feature_distance(const std::vector<double>& a, const std::vector<double>& b) {
    if (a.empty()) return 0.0;
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        const double d = a[i] - b[i];
        sum += d * d;
    }
    return std::sqrt(sum) / std::sqrt(static_cast<double>(a.size()));
}

// ---------------------------------------------------------------------------
// Atomic apply of a plan to the live scene (Family D's transaction
// pattern, re-implemented locally: snapshot scene JSON + undo/journal
// sizes, journal-suppressed inner applies, collapse the inner undo
// entries into the wrapper's on success, restore the snapshot and
// truncate journal/undo on failure)
// ---------------------------------------------------------------------------

struct ApplyOutcome {
    bool ok = false;
    std::string error;
    nlohmann::json journal = nlohmann::json::array();
};

/// RAII journal suppression (proto.cpp has its own file-local
/// guard; this is Family E's, same counter discipline: increment
/// on entry, decrement on exit, so an outer suppression is never
/// broken by an inner apply).
struct GenJournalSuppress {
    explicit GenJournalSuppress(Document& d) : doc(d) { ++doc.journal_suppress; }
    ~GenJournalSuppress() { --doc.journal_suppress; }
    Document& doc;
};

ApplyOutcome apply_plan_atomic(Document& doc, const nlohmann::json& steps) {
    ApplyOutcome out;
    const std::string snapshot = scene_to_json(doc.scene).dump();
    const size_t saved_undo = doc.undo.size();
    const size_t saved_journal = doc.journal.size();
    {
        GenJournalSuppress guard(doc);
        for (const auto& step : steps) {
            if (!step.is_object()) continue;
            nlohmann::json call = step;
            if (!call.contains("op")) continue;
            OpResult r = apply_op(doc, call);
            if (!r.ok) {
                nlohmann::json empty;
                scene_from_json(nlohmann::json::parse(snapshot), doc.scene);
                doc.undo.resize(saved_undo);
                doc.journal.resize(saved_journal);
                out.error = r.message;
                return out;
            }
            nlohmann::json entry;
            entry["op"] = call.value("op", "");
            entry["ok"] = true;
            out.journal.push_back(entry);
        }
    }
    // Collapse the inner undo entries into the wrapper's entry.
    if (doc.undo.size() > saved_undo) doc.undo.resize(saved_undo);
    out.ok = true;
    return out;
}

// ---------------------------------------------------------------------------
// Candidate building: compile the brief once, jitter per seed
// ---------------------------------------------------------------------------

/// The three candidate-build outcomes. "rejected" is a candidate
/// that violated a negative prompt (named), "failed" is one whose
/// plan could not apply on the clone (the reason is recorded so the
/// caller can quarantine it instead of silently retrying).
struct Candidate {
    bool built = false;
    std::string status = "rejected";  // built | rejected | failed
    std::string reason;
    int seed = 0;
    nlohmann::json plan = nlohmann::json::array();
    nlohmann::json journal = nlohmann::json::array();
    double critique = 0.0;
    double conformance = 0.0;
    double budget = 1.0;
    double novelty = 0.0;
    double style = 0.0;
    double fitness = 0.0;
    int triangles = 0;
    double volume = 0.0;
    nlohmann::json features = nlohmann::json::array();
    std::vector<std::string> meshes;
};

bool is_curved_prim(const std::string& p) {
    return p == "sphere" || p == "cylinder" || p == "cone" || p == "torus";
}

/// Deterministic jitter of a plan: size +/-5% per axis, translation
/// +/-0.1 per axis, albedo +/-0.05 per channel (clamped to [0,1]),
/// curved-primitive segments from {12, 24, 32, 48}. The Ground
/// plane step and non-create steps are never jittered.
nlohmann::json jitter_plan(const nlohmann::json& plan, uint64_t seed) {
    uint64_t rng = seed;
    nlohmann::json out = nlohmann::json::array();
    for (const auto& step : plan) {
        nlohmann::json s = step;
        if (step.value("op", "") == "create" && step.value("name", "") != "Ground") {
            if (s.contains("size") && s["size"].is_array() && s["size"].size() == 3) {
                for (int i = 0; i < 3; ++i) {
                    const double v = s["size"][i].get<double>();
                    s["size"][i] = v * (1.0 + (rnd01(rng) - 0.5) * 0.10);
                }
            }
            if (s.contains("translation") && s["translation"].is_array() &&
                s["translation"].size() == 3) {
                for (int i = 0; i < 3; ++i) {
                    const double v = s["translation"][i].get<double>();
                    s["translation"][i] = v + (rnd01(rng) - 0.5) * 0.20;
                }
            }
            if (s.contains("albedo") && s["albedo"].is_array() && s["albedo"].size() == 3) {
                for (int i = 0; i < 3; ++i) {
                    const double v = s["albedo"][i].get<double>();
                    s["albedo"][i] = clamp01(v + (rnd01(rng) - 0.5) * 0.10);
                }
            }
            const std::string prim = s.value("primitive", "");
            if (is_curved_prim(prim)) {
                static const int kSegments[] = {12, 24, 32, 48};
                s["segments"] = kSegments[splitmix64(rng) % 4];
            }
        }
        out.push_back(s);
    }
    return out;
}

/// A candidate plan is negative-compliant when no create step
/// builds a forbidden shape or wears a forbidden colour. The
/// violation is named, never silently dropped: a forbidden shape is
/// reported as the shape word, a forbidden colour as the colour
/// word.
bool negative_violation(const nlohmann::json& plan, const std::vector<std::string>& negatives,
                        std::string& which) {
    static const std::map<std::string, std::vector<std::string>> kShapeWords = {
        {"cube", {"cube", "box"}}, {"sphere", {"sphere", "ball", "orb"}},
        {"cylinder", {"cylinder", "pillar", "column", "tube"}},
        {"cone", {"cone"}},        {"torus", {"torus", "donut", "ring"}},
        {"plane", {"plane", "floor", "ground"}},
    };
    static const std::map<std::string, std::vector<float>> kColorWords = {
        {"red", {0.82f, 0.18f, 0.14f}}, {"orange", {0.90f, 0.45f, 0.16f}},
        {"yellow", {0.93f, 0.80f, 0.22f}}, {"green", {0.28f, 0.62f, 0.32f}},
        {"blue", {0.22f, 0.42f, 0.82f}}, {"cyan", {0.22f, 0.72f, 0.78f}},
        {"purple", {0.52f, 0.28f, 0.72f}}, {"magenta", {0.78f, 0.22f, 0.58f}},
        {"pink", {0.90f, 0.48f, 0.62f}}, {"white", {0.92f, 0.92f, 0.94f}},
        {"black", {0.08f, 0.08f, 0.09f}}, {"gray", {0.55f, 0.56f, 0.58f}},
        {"grey", {0.55f, 0.56f, 0.58f}}, {"gold", {0.83f, 0.65f, 0.22f}},
        {"silver", {0.75f, 0.76f, 0.80f}}, {"brown", {0.45f, 0.28f, 0.16f}},
        {"beige", {0.85f, 0.78f, 0.62f}}, {"kiln", {0.88f, 0.42f, 0.18f}},
        {"ember", {0.85f, 0.28f, 0.12f}},
    };
    for (const auto& step : plan) {
        if (step.value("op", "") != "create") continue;
        const std::string prim = lower_copy(step.value("primitive", ""));
        for (const auto& neg : negatives) {
            const std::string n = lower_copy(neg);
            auto sit = kShapeWords.find(n);
            if (sit != kShapeWords.end()) {
                for (const auto& word : sit->second)
                    if (word == prim) {
                        which = "shape " + n;
                        return true;
                    }
            }
            auto cit = kColorWords.find(n);
            if (cit != kColorWords.end() && step.contains("albedo") &&
                step["albedo"].is_array() && step["albedo"].size() == 3) {
                const double r = step["albedo"][0].get<double>();
                const double g = step["albedo"][1].get<double>();
                const double b = step["albedo"][2].get<double>();
                const double dr = r - cit->second[0];
                const double dg = g - cit->second[1];
                const double db = b - cit->second[2];
                if (std::sqrt(dr * dr + dg * dg + db * db) < 0.15) {
                    which = "colour " + n;
                    return true;
                }
            }
        }
    }
    return false;
}

/// Build one candidate on a fresh Document. The critique mutates
/// only the disposable clone; the returned record carries the
/// jittered plan so the winner can be materialized later.
Candidate build_candidate(const std::string& brief, int seed, double max_tris,
                          const std::vector<std::string>& negatives) {
    Candidate cand;
    cand.seed = seed;
    Document base;
    nlohmann::json spec = intent_parse_brief(brief);
    if (!spec.contains("clauses") || spec["clauses"].empty()) {
        cand.status = "failed";
        cand.reason = "brief produced no object clauses";
        return cand;
    }
    // intent_plan_from_spec returns an object {"steps": [...],
    // "objects": [...], ...}; the jittered candidate plan is the
    // steps array, while the checks take the whole plan object.
    nlohmann::json plan_obj = intent_plan_from_spec(base.scene, spec);
    nlohmann::json steps = plan_obj.value("steps", nlohmann::json::array());
    if (steps.empty()) {
        cand.status = "failed";
        cand.reason = "intent plan is empty";
        return cand;
    }
    nlohmann::json checks =
        intent_checks_from_spec(base.scene, spec, plan_obj, nlohmann::json::object());
    cand.plan = jitter_plan(steps, static_cast<uint64_t>(seed));
    std::string which;
    if (!negatives.empty() && negative_violation(cand.plan, negatives, which)) {
        cand.status = "rejected";
        cand.reason = "negative prompt violation: " + which;
        return cand;
    }
    Document doc;
    for (const auto& step : cand.plan) {
        nlohmann::json call = step;
        if (!call.contains("op")) continue;
        OpResult r = apply_op(doc, call);
        if (!r.ok) {
            cand.status = "failed";
            cand.reason = "plan step failed: " + r.message;
            return cand;
        }
        nlohmann::json entry;
        entry["op"] = call.value("op", "");
        entry["ok"] = true;
        cand.journal.push_back(entry);
    }
    cand.built = true;
    cand.status = "kept";
    cand.triangles = scene_triangle_count(doc.scene);
    cand.volume = scene_volume(doc.scene);
    cand.features = feature_vector(doc.scene);
    for (const auto& node : doc.scene.nodes) cand.meshes.push_back(node.name);
    if (max_tris > 0 && cand.triangles > static_cast<int>(max_tris)) {
        cand.budget = std::max(0.0, 1.0 - (static_cast<double>(cand.triangles) - max_tris) /
                                          max_tris);
    } else {
        cand.budget = 1.0;
    }
    // Conformance against the ORIGINAL unjittered spec and checks,
    // so jitter away from the brief lowers the score.
    nlohmann::json ev = intent_evaluate_checks(doc.scene, cand.journal, checks);
    cand.conformance = ev.value("overall", 0.0);
    // Critique on the disposable clone. Its post-score correction
    // mutates only this clone.
    if (!doc.scene.meshes.empty()) {
        VerifyResult c = verify_render_critique_op(doc.scene, {{"max_rounds", 1}});
        if (c.ok && c.data.contains("rounds") && !c.data["rounds"].empty())
            cand.critique = c.data["rounds"][0].value("score", 0.0);
    }
    return cand;
}

/// Fitness = weighted sum of the components that apply. Weights
/// are renormalized over the components present, so the default
/// critique 0.5 / conformance 0.3 / budget 0.2 is exact only when
/// all three apply. Novelty applies inside a population; style
/// applies only when a reference lock is active and asked for.
double fitness_of(const Candidate& c, bool has_budget, bool has_novelty, bool has_style,
                  const nlohmann::json& weights) {
    double wc = weights.value("critique", 0.5);
    double wf = weights.value("conformance", 0.3);
    double wb = weights.value("budget", 0.2);
    double wn = weights.value("novelty", 0.0);
    double ws = weights.value("style", 0.0);
    if (!has_budget) wb = 0.0;
    if (!has_novelty) wn = 0.0;
    if (!has_style) ws = 0.0;
    const double total = wc + wf + wb + wn + ws;
    if (total <= 0.0) return 0.0;
    return (wc * c.critique + wf * c.conformance + wb * c.budget + wn * c.novelty +
            ws * c.style) /
           total;
}

nlohmann::json candidate_json(const Candidate& c, bool has_budget, bool has_novelty,
                              bool has_style, const nlohmann::json& weights) {
    nlohmann::json j;
    j["seed"] = c.seed;
    j["status"] = c.status;
    if (!c.reason.empty()) j["reason"] = c.reason;
    j["plan"] = c.plan;
    j["triangles"] = c.triangles;
    j["volume"] = c.volume;
    j["features"] = c.features;
    j["meshes"] = c.meshes;
    j["critique"] = c.critique;
    j["conformance"] = c.conformance;
    j["budget"] = c.budget;
    j["novelty"] = c.novelty;
    j["style"] = c.style;
    j["fitness"] = fitness_of(c, has_budget, has_novelty, has_style, weights);
    return j;
}

/// Novelty of each candidate = minimum normalized feature distance
/// to any other candidate in the set (1.0 when alone).
void assign_novelty(std::vector<Candidate>& cands) {
    std::vector<nlohmann::json> vecs;
    for (const auto& c : cands) vecs.push_back(c.features);
    std::vector<int> kept;
    std::vector<std::vector<double>> norm = normalize_features(vecs, kept);
    for (size_t i = 0; i < cands.size(); ++i) {
        if (cands.size() < 2 || norm[i].empty()) {
            cands[i].novelty = 1.0;
            continue;
        }
        double best = 1.0;
        for (size_t k = 0; k < cands.size(); ++k) {
            if (k == i) continue;
            best = std::min(best, feature_distance(norm[i], norm[k]));
        }
        cands[i].novelty = best;
    }
}

/// Style deviation of a candidate's scene from a reference style
/// record (0 = identical). Palette deviation is the mean distance
/// from each palette colour to its nearest locked colour,
/// normalized by sqrt(3); roughness/metallic deviation is the
/// absolute difference; proportion deviation is the relative
/// difference of the longest bbox dimension.
double style_deviation(const Scene& s, const nlohmann::json& style) {
    if (!style.is_object() || !style.contains("palette")) return 0.0;
    double lo[3], hi[3];
    scene_bounds(s, lo, hi);
    const double longest = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    const double ref_long = style.value("longest", 0.0);
    double prop_dev = ref_long > 0 ? std::abs(longest - ref_long) / ref_long : 0.0;
    double pal_dev = 0.0;
    const auto& palette = style["palette"];
    if (!s.materials.empty() && palette.is_array() && !palette.empty()) {
        double sum = 0.0;
        for (const auto& m : s.materials) {
            double best = 1e30;
            for (const auto& pc : palette) {
                const double dr = m.albedo.x - pc[0].get<double>();
                const double dg = m.albedo.y - pc[1].get<double>();
                const double db = m.albedo.z - pc[2].get<double>();
                best = std::min(best, std::sqrt(dr * dr + dg * dg + db * db) / std::sqrt(3.0));
            }
            sum += best;
        }
        pal_dev = sum / static_cast<double>(s.materials.size());
    }
    double rough_dev = 0.0, metal_dev = 0.0;
    if (!s.materials.empty()) {
        double rsum = 0.0, msum = 0.0;
        for (const auto& m : s.materials) {
            rsum += std::abs(m.roughness - style.value("roughness", 0.0));
            msum += std::abs(m.metallic - style.value("metallic", 0.0));
        }
        rough_dev = rsum / static_cast<double>(s.materials.size());
        metal_dev = msum / static_cast<double>(s.materials.size());
    }
    return clamp01(0.4 * pal_dev + 0.2 * prop_dev + 0.2 * rough_dev + 0.2 * metal_dev);
}

}  // namespace

// ---------------------------------------------------------------------------
// State codec
// ---------------------------------------------------------------------------

nlohmann::json gen_state_to_json(const GenState& st) {
    nlohmann::json j;
    j["populations"] = st.populations;
    j["quarantine"] = st.quarantine;
    j["templates"] = st.templates;
    j["reference"] = st.reference;
    j["schedules"] = st.schedules;
    j["retry_log"] = st.retry_log;
    j["learned"] = st.learned;
    j["coverage"] = st.coverage;
    j["curricula"] = st.curricula;
    j["negatives"] = st.negatives;
    j["next_quarantine"] = st.next_quarantine;
    return j;
}

void gen_state_from_json(const nlohmann::json& j, GenState& st) {
    if (!j.is_object()) return;
    if (j.contains("populations") && j["populations"].is_object()) st.populations = j["populations"];
    if (j.contains("quarantine") && j["quarantine"].is_array()) st.quarantine = j["quarantine"];
    if (j.contains("templates") && j["templates"].is_object()) st.templates = j["templates"];
    if (j.contains("reference") && j["reference"].is_object()) st.reference = j["reference"];
    if (j.contains("schedules") && j["schedules"].is_object()) st.schedules = j["schedules"];
    if (j.contains("retry_log") && j["retry_log"].is_array()) st.retry_log = j["retry_log"];
    if (j.contains("learned") && j["learned"].is_object()) st.learned = j["learned"];
    if (j.contains("coverage") && j["coverage"].is_object()) st.coverage = j["coverage"];
    if (j.contains("curricula") && j["curricula"].is_object()) st.curricula = j["curricula"];
    if (j.contains("negatives") && j["negatives"].is_object()) st.negatives = j["negatives"];
    if (j.contains("next_quarantine") && j["next_quarantine"].is_number_integer())
        st.next_quarantine = j["next_quarantine"].get<int>();
}

nlohmann::json gen_describe_state(const GenState& st) {
    nlohmann::json j;
    j["populations"] = static_cast<int>(st.populations.size());
    j["quarantine"] = static_cast<int>(st.quarantine.size());
    j["templates"] = static_cast<int>(st.templates.size());
    j["schedules"] = static_cast<int>(st.schedules.size());
    j["coverage_plans"] = static_cast<int>(st.coverage.size());
    j["curricula"] = static_cast<int>(st.curricula.size());
    j["retry_records"] = static_cast<int>(st.retry_log.size());
    j["reference_locked"] =
        st.reference.value("active", false) && !st.reference.value("mesh", "").empty();
    return j;
}


// ---------------------------------------------------------------------------
// Shared search plumbing
// ---------------------------------------------------------------------------

struct SearchParams {
    std::string brief;
    std::vector<int> seeds;
    double max_tris = 0.0;
    int keep = 0;
    double quarantine_below = -1.0;
    bool use_novelty = false;
    bool use_style = false;
    nlohmann::json weights = nlohmann::json::object();
    std::vector<std::string> negatives;
};

bool parse_search_params(const nlohmann::json& op, SearchParams& p, std::string& err) {
    p.brief = json_str(op, "brief");
    if (p.brief.empty()) {
        err = "brief is required";
        return false;
    }
    if (op.contains("seeds") && op["seeds"].is_array()) {
        for (const auto& s : op["seeds"])
            if (s.is_number_integer()) p.seeds.push_back(s.get<int>());
    }
    if (p.seeds.empty()) {
        const int count = std::max(1, static_cast<int>(json_num(op, "count", 8)));
        for (int i = 0; i < count; ++i) p.seeds.push_back(i);
    }
    p.max_tris = json_num(op, "max_tris", 0.0);
    p.keep = static_cast<int>(json_num(op, "keep", 0.0));
    p.quarantine_below = json_num(op, "quarantine_below", -1.0);
    p.use_novelty = json_bool(op, "novelty");
    p.use_style = json_bool(op, "reference");
    if (op.contains("weights") && op["weights"].is_object()) p.weights = op["weights"];
    if (op.contains("negatives") && op["negatives"].is_array())
        for (const auto& n : op["negatives"])
            if (n.is_string()) p.negatives.push_back(n.get<std::string>());
    return true;
}

/// Build every seed, score them, assign novelty when asked, and
/// auto-quarantine build failures and below-threshold candidates
/// when the caller asked for it. Quarantined candidates are recorded
/// in the returned list with their status changed; the quarantine
/// entries are also appended to Scene::gen.quarantine.
std::vector<Candidate> run_search(Scene& scene, const SearchParams& p,
                                  std::vector<nlohmann::json>& quarantined) {
    std::vector<Candidate> cands;
    for (int seed : p.seeds) cands.push_back(build_candidate(p.brief, seed, p.max_tris, p.negatives));
    if (p.use_novelty) assign_novelty(cands);
    // Style needs a candidate scene; rebuild each candidate's plan
    // on a throwaway Document and measure against the lock.
    if (p.use_style && scene.gen.reference.value("active", false) &&
        scene.gen.reference.contains("style")) {
        const nlohmann::json& style = scene.gen.reference["style"];
        for (auto& c : cands) {
            if (!c.built) continue;
            Document tmp;
            bool ok = true;
            for (const auto& step : c.plan) {
                nlohmann::json call = step;
                if (!call.contains("op")) continue;
                if (!apply_op(tmp, call).ok) {
                    ok = false;
                    break;
                }
            }
            c.style = ok ? 1.0 - style_deviation(tmp.scene, style) : 0.0;
        }
    }
    const bool has_budget = p.max_tris > 0;
    for (auto& c : cands)
        c.fitness = fitness_of(c, has_budget, p.use_novelty, p.use_style, p.weights);
    if (p.quarantine_below >= 0) {
        for (auto& c : cands) {
            if (c.status == "failed") {
                nlohmann::json q;
                q["id"] = scene.gen.next_quarantine++;
                q["kind"] = "build_failure";
                q["brief"] = p.brief;
                q["seed"] = c.seed;
                q["reason"] = c.reason;
                q["plan"] = c.plan;
                q["fitness"] = c.fitness;
                scene.gen.quarantine.push_back(q);
                quarantined.push_back(q);
                c.status = "quarantined";
            } else if (c.built && c.fitness < p.quarantine_below) {
                nlohmann::json q;
                q["id"] = scene.gen.next_quarantine++;
                q["kind"] = "below_threshold";
                q["brief"] = p.brief;
                q["seed"] = c.seed;
                q["reason"] = "fitness " + std::to_string(c.fitness) + " below " +
                              std::to_string(p.quarantine_below);
                q["fitness"] = c.fitness;
                q["plan"] = c.plan;
                q["triangles"] = c.triangles;
                scene.gen.quarantine.push_back(q);
                quarantined.push_back(q);
                c.status = "quarantined";
            }
        }
    }
    return cands;
}

nlohmann::json candidates_json(const std::vector<Candidate>& cands, bool has_budget,
                               bool has_novelty, bool has_style,
                               const nlohmann::json& weights) {
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& c : cands) arr.push_back(candidate_json(c, has_budget, has_novelty, has_style, weights));
    return arr;
}

// ---------------------------------------------------------------------------
// E01 — gen_seed_search
// ---------------------------------------------------------------------------

GenResult gen_seed_search_op(Document& doc, const nlohmann::json& op) {
    SearchParams p;
    std::string err;
    if (!parse_search_params(op, p, err)) return {false, err, {}};
    std::vector<nlohmann::json> quarantined;
    std::vector<Candidate> cands = run_search(doc.scene, p, quarantined);
    const bool has_budget = p.max_tris > 0;
    // Rank built candidates by fitness, highest first; failed and
    // rejected candidates sort last by their recorded order.
    std::vector<const Candidate*> ranked;
    for (const auto& c : cands)
        if (c.built && c.status == "kept") ranked.push_back(&c);
    std::sort(ranked.begin(), ranked.end(),
              [](const Candidate* a, const Candidate* b) { return a->fitness > b->fitness; });
    GenResult r;
    r.data["brief"] = p.brief;
    r.data["candidates"] = candidates_json(cands, has_budget, p.use_novelty, p.use_style, p.weights);
    r.data["quarantined"] = quarantined;
    if (!ranked.empty()) {
        r.data["best_seed"] = ranked[0]->seed;
        r.data["best_fitness"] = ranked[0]->fitness;
        r.data["best"] = candidate_json(*ranked[0], has_budget, p.use_novelty, p.use_style, p.weights);
    }
    if (json_bool(op, "apply") && !ranked.empty()) {
        ApplyOutcome applied = apply_plan_atomic(doc, ranked[0]->plan);
        if (!applied.ok) return {false, "best candidate could not be applied: " + applied.error, {}};
        r.data["applied"] = true;
        r.data["applied_seed"] = ranked[0]->seed;
        r.data["mutated"] = true;
        r.message = "seed search: best seed " + std::to_string(ranked[0]->seed) + " applied";
    } else {
        r.data["mutated"] = false;
        r.message = ranked.empty() ? "seed search: no candidate built"
                                   : "seed search: best seed " + std::to_string(ranked[0]->seed);
    }
    return r;
}

// ---------------------------------------------------------------------------
// E02 — gen_population
// ---------------------------------------------------------------------------

GenResult gen_population_op(Document& doc, const nlohmann::json& op) {
    SearchParams p;
    std::string err;
    if (!parse_search_params(op, p, err)) return {false, err, {}};
    const std::string name = json_str(op, "name", "pop1");
    std::vector<nlohmann::json> quarantined;
    std::vector<Candidate> cands = run_search(doc.scene, p, quarantined);
    const bool has_budget = p.max_tris > 0;
    // Rank built candidates; keep the top-k (default all), the rest
    // are recorded rejected, never deleted.
    std::vector<const Candidate*> ranked;
    for (const auto& c : cands)
        if (c.built && c.status == "kept") ranked.push_back(&c);
    std::sort(ranked.begin(), ranked.end(),
              [](const Candidate* a, const Candidate* b) { return a->fitness > b->fitness; });
    const int keep = p.keep > 0 ? std::min(p.keep, static_cast<int>(ranked.size()))
                                : static_cast<int>(ranked.size());
    std::set<int> kept_seeds;
    for (int i = 0; i < keep; ++i) kept_seeds.insert(ranked[i]->seed);
    nlohmann::json record;
    record["brief"] = p.brief;
    record["seeds"] = p.seeds;
    record["candidates"] = candidates_json(cands, has_budget, p.use_novelty, p.use_style, p.weights);
    record["kept"] = nlohmann::json::array();
    for (int s : kept_seeds) record["kept"].push_back(s);
    if (!ranked.empty()) record["best_seed"] = ranked[0]->seed;
    // Optional materialization: "apply": true applies the kept
    // candidates' plans to the live scene, one atomic apply each.
    // A failed apply reports the seed and leaves the record with
    // what actually materialized.
    nlohmann::json materialized = nlohmann::json::array();
    if (json_bool(op, "apply")) {
        for (int i = 0; i < keep; ++i) {
            ApplyOutcome applied = apply_plan_atomic(doc, ranked[i]->plan);
            if (!applied.ok)
                return {false, "population apply failed at seed " + std::to_string(ranked[i]->seed) +
                                   ": " + applied.error,
                        {}};
            materialized.push_back(ranked[i]->seed);
        }
    }
    record["materialized"] = materialized;
    doc.scene.gen.populations[name] = record;
    GenResult r;
    r.data["population"] = name;
    r.data["brief"] = p.brief;
    r.data["candidates"] = record["candidates"];
    r.data["kept"] = record["kept"];
    if (!ranked.empty()) r.data["best_seed"] = ranked[0]->seed;
    r.data["quarantined"] = quarantined;
    r.data["mutated"] = true;
    r.message = "population '" + name + "': " + std::to_string(cands.size()) + " candidates, " +
                std::to_string(kept_seeds.size()) + " kept";
    return r;
}

// ---------------------------------------------------------------------------
// E03 — gen_novelty
// ---------------------------------------------------------------------------

GenResult gen_novelty_op(const Scene& scene, const nlohmann::json& op) {
    const std::string population = json_str(op, "population");
    std::vector<Candidate> cands;
    std::vector<nlohmann::json> vecs;
    if (!population.empty()) {
        if (!scene.gen.populations.contains(population))
            return {false, "no population named '" + population + "'", {}};
        const auto& rec = scene.gen.populations[population];
        if (!rec.contains("candidates")) return {false, "population '" + population + "' has no candidates", {}};
        for (const auto& cj : rec["candidates"]) {
            if (!cj.contains("features") || !cj["features"].is_array() || cj["features"].empty())
                continue;  // failed or rejected candidates have no feature vector
            Candidate c;
            c.seed = cj.value("seed", 0);
            c.features = cj.value("features", nlohmann::json::array());
            c.built = cj.value("status", "") == "kept";
            c.status = cj.value("status", "");
            cands.push_back(c);
        }
    } else {
        // No population: the live scene's meshes are the population.
        // A scene with fewer than two meshes has nothing to compare.
        if (scene.meshes.size() < 2)
            return {false, "novelty needs a population or at least two meshes in the scene", {}};
        for (const auto& m : scene.meshes) {
            Scene single;
            single.meshes.push_back(m);
            single.materials = scene.materials;
            Candidate c;
            c.built = true;
            c.status = "kept";
            c.seed = static_cast<int>(cands.size());
            c.features = feature_vector(single);
            cands.push_back(c);
        }
    }
    assign_novelty(cands);
    const int count = std::max(1, static_cast<int>(json_num(op, "count", 3)));
    std::vector<int> order(cands.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::sort(order.begin(), order.end(),
              [&](int a, int b) { return cands[a].novelty > cands[b].novelty; });
    // Greedy max-min diverse subset: start from the most novel,
    // then repeatedly add the candidate whose minimum distance to
    // the chosen set is largest.
    std::vector<int> chosen;
    if (!order.empty()) chosen.push_back(order[0]);
    while (static_cast<int>(chosen.size()) < count && chosen.size() < cands.size()) {
        std::vector<nlohmann::json> fvecs;
        for (const auto& c : cands) fvecs.push_back(c.features);
        std::vector<int> kept;
        std::vector<std::vector<double>> norm = normalize_features(fvecs, kept);
        double best_min = -1.0;
        int best_idx = -1;
        for (size_t i = 0; i < cands.size(); ++i) {
            if (std::find(chosen.begin(), chosen.end(), static_cast<int>(i)) != chosen.end()) continue;
            double min_d = 1.0;
            for (int ch : chosen) min_d = std::min(min_d, feature_distance(norm[i], norm[ch]));
            if (min_d > best_min) {
                best_min = min_d;
                best_idx = static_cast<int>(i);
            }
        }
        if (best_idx < 0) break;
        chosen.push_back(best_idx);
    }
    GenResult r;
    nlohmann::json arr = nlohmann::json::array();
    for (const auto& c : cands) {
        nlohmann::json j;
        j["seed"] = c.seed;
        j["novelty"] = c.novelty;
        arr.push_back(j);
    }
    r.data["novelty"] = arr;
    nlohmann::json sel = nlohmann::json::array();
    for (int i : chosen) sel.push_back(cands[i].seed);
    r.data["diverse_subset"] = sel;
    r.data["mutated"] = false;
    r.message = "novelty: most novel seed " + std::to_string(cands[order[0]].seed) +
                " at " + std::to_string(cands[order[0]].novelty);
    return r;
}

// ---------------------------------------------------------------------------
// E04 — gen_quarantine
// ---------------------------------------------------------------------------

GenResult gen_quarantine_op(Document& doc, const nlohmann::json& op) {
    const std::string action = json_str(op, "action", "list");
    GenResult r;
    if (action == "list") {
        r.data["quarantine"] = doc.scene.gen.quarantine;
        r.data["count"] = static_cast<int>(doc.scene.gen.quarantine.size());
        r.data["mutated"] = false;
        r.message = std::to_string(doc.scene.gen.quarantine.size()) + " quarantined entries";
        return r;
    }
    if (action == "clear") {
        const int n = static_cast<int>(doc.scene.gen.quarantine.size());
        doc.scene.gen.quarantine = nlohmann::json::array();
        r.data["cleared"] = n;
        r.data["mutated"] = n > 0;
        r.message = "quarantine cleared (" + std::to_string(n) + " entries)";
        return r;
    }
    if (action == "add") {
        const std::string mesh = json_str(op, "mesh");
        const std::string reason = json_str(op, "reason", "manual quarantine");
        if (mesh.empty()) return {false, "mesh is required for quarantine add", {}};
        const int ni = doc.scene.find_node(mesh);
        if (ni < 0) return {false, "no mesh named '" + mesh + "'", {}};
        nlohmann::json q;
        q["id"] = doc.scene.gen.next_quarantine++;
        q["kind"] = "manual";
        q["mesh"] = mesh;
        q["reason"] = reason;
        q["triangles"] = mesh_triangle_count(doc.scene.meshes[doc.scene.nodes[ni].mesh]);
        doc.scene.gen.quarantine.push_back(q);
        r.data["entry"] = q;
        r.data["mutated"] = true;
        r.message = "quarantined '" + mesh + "': " + reason;
        return r;
    }
    if (action == "restore") {
        const int id = static_cast<int>(json_num(op, "id", -1));
        for (size_t i = 0; i < doc.scene.gen.quarantine.size(); ++i) {
            if (doc.scene.gen.quarantine[i].value("id", -1) != id) continue;
            nlohmann::json entry = doc.scene.gen.quarantine[i];
            doc.scene.gen.quarantine.erase(doc.scene.gen.quarantine.begin() + static_cast<long>(i));
            if (entry.contains("plan")) {
                ApplyOutcome applied = apply_plan_atomic(doc, entry["plan"]);
                if (!applied.ok)
                    return {false, "quarantined plan could not be restored: " + applied.error, {}};
                r.data["restored"] = id;
                r.data["mutated"] = true;
                r.message = "restored quarantined entry " + std::to_string(id);
                return r;
            }
            r.data["restored"] = id;
            r.data["mutated"] = true;
            r.message = "removed quarantined entry " + std::to_string(id) +
                        " (no plan stored; mesh was never materialized)";
            return r;
        }
        return {false, "no quarantined entry with id " + std::to_string(id), {}};
    }
    return {false, "unknown quarantine action '" + action + "' (list/add/restore/clear)", {}};
}

// ---------------------------------------------------------------------------
// E05 — gen_budget_first
// ---------------------------------------------------------------------------

GenResult gen_budget_first_op(Document& doc, const nlohmann::json& op) {
    const double max_tris = json_num(op, "max_tris", 0.0);
    if (max_tris <= 0) return {false, "max_tris is required and must be positive", {}};
    SearchParams p;
    std::string err;
    if (!parse_search_params(op, p, err)) return {false, err, {}};
    p.max_tris = max_tris;
    std::vector<nlohmann::json> quarantined;
    std::vector<Candidate> cands = run_search(doc.scene, p, quarantined);
    const bool has_budget = true;
    std::vector<const Candidate*> ranked;
    for (const auto& c : cands)
        if (c.built && c.status == "kept") ranked.push_back(&c);
    std::sort(ranked.begin(), ranked.end(),
              [](const Candidate* a, const Candidate* b) { return a->fitness > b->fitness; });
    GenResult r;
    r.data["max_tris"] = max_tris;
    r.data["candidates"] = candidates_json(cands, has_budget, p.use_novelty, p.use_style, p.weights);
    r.data["quarantined"] = quarantined;
    int over = 0;
    for (const auto& c : cands)
        if (c.built && c.triangles > static_cast<int>(max_tris)) ++over;
    r.data["over_budget"] = over;
    if (!ranked.empty()) {
        r.data["best_seed"] = ranked[0]->seed;
        r.data["best_fitness"] = ranked[0]->fitness;
        r.data["best"] = candidate_json(*ranked[0], has_budget, p.use_novelty, p.use_style, p.weights);
    }
    if (json_bool(op, "apply") && !ranked.empty()) {
        ApplyOutcome applied = apply_plan_atomic(doc, ranked[0]->plan);
        if (!applied.ok) return {false, "best candidate could not be applied: " + applied.error, {}};
        r.data["applied"] = true;
        r.data["applied_seed"] = ranked[0]->seed;
        r.data["mutated"] = true;
        r.message = "budget-first: best seed " + std::to_string(ranked[0]->seed) +
                    " applied inside " + std::to_string(static_cast<int>(max_tris)) + " triangles";
    } else {
        r.data["mutated"] = false;
        r.message = ranked.empty() ? "budget-first: no candidate built"
                                   : "budget-first: best seed " + std::to_string(ranked[0]->seed) +
                                         ", " + std::to_string(over) + " over budget";
    }
    return r;
}

// ---------------------------------------------------------------------------
// E06 — gen_family
// ---------------------------------------------------------------------------

GenResult gen_family_op(Document& doc, const nlohmann::json& op) {
    const std::string mesh = json_str(op, "mesh");
    if (mesh.empty()) return {false, "mesh is required", {}};
    const int ni = doc.scene.find_node(mesh);
    if (ni < 0) return {false, "no mesh named '" + mesh + "'", {}};
    const int count = std::max(1, static_cast<int>(json_num(op, "count", 3)));
    const std::string base_name = doc.scene.nodes[ni].name;
    const int src_mesh = doc.scene.nodes[ni].mesh;
    // Copy, not a reference: pushing clones into scene.meshes
    // reallocates the vector and would dangle a reference.
    const Mesh src = doc.scene.meshes[src_mesh];
    double lo[3], hi[3];
    mesh_bounds(src, lo, hi);
    const double longest = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    // Variants are clones of the source mesh on fresh nodes, moved
    // apart so they do not overlap, with per-variant scale and a
    // fresh material for colour jitter (materials are shared by
    // index, so a variant that recoloured the shared material would
    // recolour the original too). Each variant is scored by Family
    // B's render critique on a fresh scene containing only that
    // variant, plus fidelity: 1 minus the relative change of the
    // longest bbox dimension, so a variant that wanders away from
    // the approved design scores lower.
    std::vector<std::string> names;
    nlohmann::json variants = nlohmann::json::array();
    for (int v = 0; v < count; ++v) {
        uint64_t rng = static_cast<uint64_t>(v + 1) * 0x9e3779b97f4a7c15ULL;
        const double sx = 0.8 + rnd01(rng) * 0.4;
        const double sy = 0.8 + rnd01(rng) * 0.4;
        const double sz = 0.8 + rnd01(rng) * 0.4;
        const std::string vname = doc.scene.unique_name(base_name + "_var" + std::to_string(v + 1));
        Mesh clone = src;
        clone.name = vname;
        for (auto& vert : clone.positions) {
            vert.x = static_cast<float>(vert.x * sx);
            vert.y = static_cast<float>(vert.y * sy);
            vert.z = static_cast<float>(vert.z * sz);
        }
        doc.scene.meshes.push_back(clone);
        const int mesh_idx = static_cast<int>(doc.scene.meshes.size()) - 1;
        Material mat;
        mat.name = vname + "_mat";
        const int old_mat = doc.scene.nodes[ni].material;
        if (old_mat >= 0) {
            mat = doc.scene.materials[old_mat];
            mat.name = vname + "_mat";
            mat.albedo.x = static_cast<float>(clamp01(mat.albedo.x + (rnd01(rng) - 0.5) * 0.10));
            mat.albedo.y = static_cast<float>(clamp01(mat.albedo.y + (rnd01(rng) - 0.5) * 0.10));
            mat.albedo.z = static_cast<float>(clamp01(mat.albedo.z + (rnd01(rng) - 0.5) * 0.10));
        } else {
            mat.albedo = {0.72f, 0.73f, 0.76f};
        }
        doc.scene.materials.push_back(mat);
        const int mat_idx = static_cast<int>(doc.scene.materials.size()) - 1;
        Node node;
        node.name = vname;
        node.mesh = mesh_idx;
        node.material = mat_idx;
        node.translation = {static_cast<float>(lo[0] + (v + 1) * (longest + 0.5)), 0.0f, 0.0f};
        doc.scene.nodes.push_back(node);
        names.push_back(vname);
        // Score the variant alone: fresh scene, critique + fidelity.
        Scene single;
        single.meshes.push_back(doc.scene.meshes[mesh_idx]);
        single.materials.push_back(doc.scene.materials[mat_idx]);
        Node sn;
        sn.name = vname;
        sn.mesh = 0;
        sn.material = 0;
        single.nodes.push_back(sn);
        double critique = 0.0;
        VerifyResult c = verify_render_critique_op(single, {{"max_rounds", 1}});
        if (c.ok && c.data.contains("rounds") && !c.data["rounds"].empty())
            critique = c.data["rounds"][0].value("score", 0.0);
        double vlo[3], vhi[3];
        mesh_bounds(doc.scene.meshes[mesh_idx], vlo, vhi);
        const double vlong = std::max({vhi[0] - vlo[0], vhi[1] - vlo[1], vhi[2] - vlo[2]});
        const double fidelity = longest > 0 ? 1.0 - std::abs(vlong - longest) / longest : 1.0;
        nlohmann::json vj;
        vj["mesh"] = vname;
        vj["scale"] = {sx, sy, sz};
        vj["critique"] = critique;
        vj["fidelity"] = fidelity;
        vj["score"] = 0.5 * critique + 0.5 * fidelity;
        variants.push_back(vj);
    }
    GenResult r;
    r.data["source"] = mesh;
    r.data["variants"] = variants;
    r.data["meshes"] = names;
    r.data["mutated"] = true;
    r.message = "family of '" + mesh + "': " + std::to_string(names.size()) + " variants";
    return r;
}

// ---------------------------------------------------------------------------
// E07 — gen_style_transfer
// ---------------------------------------------------------------------------

GenResult gen_style_transfer_op(Scene& scene, const nlohmann::json& op) {
    const std::string source = json_str(op, "source");
    const std::string target = json_str(op, "target");
    if (source.empty() || target.empty())
        return {false, "source and target meshes are required", {}};
    const int si = scene.find_node(source);
    const int ti = scene.find_node(target);
    if (si < 0) return {false, "no mesh named '" + source + "'", {}};
    if (ti < 0) return {false, "no mesh named '" + target + "'", {}};
    const int sm = scene.nodes[si].material;
    const int tm = scene.nodes[ti].material;
    if (sm < 0) return {false, "source mesh '" + source + "' has no material to learn from", {}};
    if (tm < 0) return {false, "target mesh '" + target + "' has no material to apply to", {}};
    const Material& src = scene.materials[sm];
    // Style is material parameters only: albedo, roughness,
    // metallic, emission and subsurface scattering. Geometry is
    // untouched — this op does not reshape the target to look like
    // the source, and the docs say so.
    Material& dst = scene.materials[tm];
    dst.albedo = src.albedo;
    dst.roughness = src.roughness;
    dst.metallic = src.metallic;
    dst.emission = src.emission;
    dst.sss = src.sss;
    dst.sss_scale = src.sss_scale;
    GenResult r;
    r.data["source"] = source;
    r.data["target"] = target;
    r.data["style"] = {{"albedo", {src.albedo.x, src.albedo.y, src.albedo.z}},
                       {"roughness", src.roughness},
                       {"metallic", src.metallic},
                       {"emission", src.emission},
                       {"sss", src.sss}};
    r.data["mutated"] = true;
    r.message = "style transferred from '" + source + "' to '" + target + "'";
    return r;
}

// ---------------------------------------------------------------------------
// E08 — gen_set_coherence
// ---------------------------------------------------------------------------

GenResult gen_set_coherence_op(Scene& scene, const nlohmann::json& op) {
    std::vector<int> nodes;
    if (op.contains("meshes") && op["meshes"].is_array()) {
        for (const auto& m : op["meshes"]) {
            if (!m.is_string()) continue;
            const int ni = scene.find_node(m.get<std::string>());
            if (ni < 0) return {false, "no mesh named '" + m.get<std::string>() + "'", {}};
            nodes.push_back(ni);
        }
    } else {
        for (size_t i = 0; i < scene.nodes.size(); ++i)
            if (scene.nodes[i].mesh >= 0) nodes.push_back(static_cast<int>(i));
    }
    if (nodes.empty()) return {false, "no meshes to make coherent", {}};
    // Reference: the named mesh, or the median of the set.
    double ref_long = 0.0;
    Vec3 ref_albedo{0.0f, 0.0f, 0.0f};
    double ref_rough = 0.0, ref_metal = 0.0;
    const std::string ref_mesh = json_str(op, "reference");
    if (!ref_mesh.empty()) {
        const int ri = scene.find_node(ref_mesh);
        if (ri < 0) return {false, "no mesh named '" + ref_mesh + "'", {}};
        const int rm = scene.nodes[ri].mesh;
        double lo[3], hi[3];
        mesh_bounds(scene.meshes[rm], lo, hi);
        ref_long = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
        const int rmat = scene.nodes[ri].material;
        if (rmat >= 0) {
            ref_albedo = scene.materials[rmat].albedo;
            ref_rough = scene.materials[rmat].roughness;
            ref_metal = scene.materials[rmat].metallic;
        }
    } else {
        std::vector<double> longs;
        std::vector<double> roughs, metals;
        std::vector<Vec3> albedos;
        for (int ni : nodes) {
            double lo[3], hi[3];
            mesh_bounds(scene.meshes[scene.nodes[ni].mesh], lo, hi);
            longs.push_back(std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}));
            const int mat = scene.nodes[ni].material;
            if (mat >= 0) {
                albedos.push_back(scene.materials[mat].albedo);
                roughs.push_back(scene.materials[mat].roughness);
                metals.push_back(scene.materials[mat].metallic);
            }
        }
        std::sort(longs.begin(), longs.end());
        ref_long = longs[longs.size() / 2];
        std::sort(roughs.begin(), roughs.end());
        std::sort(metals.begin(), metals.end());
        if (!roughs.empty()) ref_rough = roughs[roughs.size() / 2];
        if (!metals.empty()) ref_metal = metals[metals.size() / 2];
        if (!albedos.empty()) {
            double r = 0, g = 0, b = 0;
            for (const auto& a : albedos) {
                r += a.x;
                g += a.y;
                b += a.z;
            }
            ref_albedo = {static_cast<float>(r / albedos.size()),
                          static_cast<float>(g / albedos.size()),
                          static_cast<float>(b / albedos.size())};
        }
    }
    // Palette: the set of colours the set is allowed to use.
    std::vector<Vec3> palette;
    if (op.contains("palette") && op["palette"].is_array()) {
        for (const auto& c : op["palette"]) {
            if (c.is_array() && c.size() == 3)
                palette.push_back({static_cast<float>(c[0].get<double>()),
                                   static_cast<float>(c[1].get<double>()),
                                   static_cast<float>(c[2].get<double>())});
        }
    }
    if (palette.empty()) palette.push_back(ref_albedo);
    nlohmann::json report = nlohmann::json::array();
    for (int ni : nodes) {
        Node& node = scene.nodes[ni];
        Mesh& mesh = scene.meshes[node.mesh];
        double lo[3], hi[3];
        mesh_bounds(mesh, lo, hi);
        const double longest = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
        nlohmann::json entry;
        entry["mesh"] = node.name;
        entry["scale_before"] = longest;
        if (longest > 0 && ref_long > 0) {
            const double f = ref_long / longest;
            node.scale.x = static_cast<float>(node.scale.x * f);
            node.scale.y = static_cast<float>(node.scale.y * f);
            node.scale.z = static_cast<float>(node.scale.z * f);
            entry["scale_factor"] = f;
        }
        const int mat = node.material;
        if (mat >= 0) {
            Material& m = scene.materials[mat];
            // Remap albedo to the nearest palette colour, unify
            // roughness and metallic to the reference/median.
            Vec3 best = palette[0];
            double best_d = 1e30;
            for (const auto& pc : palette) {
                const double dr = m.albedo.x - pc.x;
                const double dg = m.albedo.y - pc.y;
                const double db = m.albedo.z - pc.z;
                const double d = dr * dr + dg * dg + db * db;
                if (d < best_d) {
                    best_d = d;
                    best = pc;
                }
            }
            entry["albedo_before"] = {m.albedo.x, m.albedo.y, m.albedo.z};
            m.albedo = best;
            m.roughness = static_cast<float>(ref_rough);
            m.metallic = static_cast<float>(ref_metal);
            entry["albedo_after"] = {best.x, best.y, best.z};
        }
        report.push_back(entry);
    }
    GenResult r;
    r.data["meshes"] = report;
    r.data["reference_longest"] = ref_long;
    r.data["mutated"] = true;
    r.message = "set coherence applied to " + std::to_string(nodes.size()) + " meshes";
    return r;
}

// ---------------------------------------------------------------------------
// E09 — gen_diversity
// ---------------------------------------------------------------------------

GenResult gen_diversity_op(Document& doc, const nlohmann::json& op) {
    const double threshold = json_num(op, "threshold", 0.1);
    const std::string population = json_str(op, "population");
    std::vector<Candidate> cands;
    std::vector<std::string> names;
    std::vector<int> orig_idx;
    if (!population.empty()) {
        if (!doc.scene.gen.populations.contains(population))
            return {false, "no population named '" + population + "'", {}};
        const auto& rec = doc.scene.gen.populations[population];
        if (!rec.contains("candidates")) return {false, "population '" + population + "' has no candidates", {}};
        for (size_t ci = 0; ci < rec["candidates"].size(); ++ci) {
            const auto& cj = rec["candidates"][ci];
            if (!cj.contains("features") || !cj["features"].is_array() || cj["features"].empty()) continue;
            Candidate c;
            c.seed = cj.value("seed", 0);
            c.features = cj["features"];
            c.built = true;
            c.status = cj.value("status", "");
            c.fitness = cj.value("fitness", 0.0);
            cands.push_back(c);
            orig_idx.push_back(static_cast<int>(ci));
        }
    } else {
        if (doc.scene.meshes.size() < 2)
            return {false, "diversity needs a population or at least two meshes in the scene", {}};
        for (const auto& node : doc.scene.nodes) {
            if (node.mesh < 0) continue;
            Scene single;
            single.meshes.push_back(doc.scene.meshes[node.mesh]);
            single.materials = doc.scene.materials;
            Candidate c;
            c.built = true;
            c.status = "kept";
            c.seed = static_cast<int>(cands.size());
            c.features = feature_vector(single);
            c.fitness = 0.0;
            cands.push_back(c);
            names.push_back(node.name);
        }
    }
    std::vector<nlohmann::json> vecs;
    for (const auto& c : cands) vecs.push_back(c.features);
    std::vector<int> kept;
    std::vector<std::vector<double>> norm = normalize_features(vecs, kept);
    nlohmann::json pairs = nlohmann::json::array();
    nlohmann::json duplicates = nlohmann::json::array();
    std::set<int> dup_idx;
    for (size_t i = 0; i < cands.size(); ++i) {
        for (size_t k = i + 1; k < cands.size(); ++k) {
            const double d = feature_distance(norm[i], norm[k]);
            nlohmann::json pair;
            pair["a"] = cands[i].seed;
            pair["b"] = cands[k].seed;
            if (names.size() == cands.size()) {
                pair["a_name"] = names[i];
                pair["b_name"] = names[k];
            }
            pair["distance"] = d;
            pair["duplicate"] = d < threshold;
            pairs.push_back(pair);
            if (d < threshold) {
                // The lower-fitness of the pair is the duplicate.
                const int dup = cands[i].fitness <= cands[k].fitness ? static_cast<int>(i)
                                                                     : static_cast<int>(k);
                if (dup_idx.insert(dup).second) duplicates.push_back(cands[dup].seed);
            }
        }
    }
    GenResult r;
    r.data["pairs"] = pairs;
    r.data["duplicates"] = duplicates;
    r.data["threshold"] = threshold;
    if (json_bool(op, "cull") && !population.empty()) {
        // Cull quarantines the lower-fitness duplicate, recording
        // its plan so it can be restored.
        for (int idx : dup_idx) {
            const auto& rec = doc.scene.gen.populations[population];
            nlohmann::json q;
            q["id"] = doc.scene.gen.next_quarantine++;
            q["kind"] = "duplicate";
            q["seed"] = cands[idx].seed;
            q["reason"] = "near-duplicate below threshold " + std::to_string(threshold);
            if (idx < static_cast<int>(orig_idx.size()))
                q["plan"] = rec["candidates"][orig_idx[idx]]["plan"];
            q["fitness"] = cands[idx].fitness;
            doc.scene.gen.quarantine.push_back(q);
        }
        r.data["culled"] = static_cast<int>(dup_idx.size());
        r.data["mutated"] = !dup_idx.empty();
    } else {
        r.data["mutated"] = false;
    }
    r.message = "diversity: " + std::to_string(duplicates.size()) + " duplicates below " +
                std::to_string(threshold);
    return r;
}

// ---------------------------------------------------------------------------
// E10 — gen_coverage
// ---------------------------------------------------------------------------

GenResult gen_coverage_op(Scene& scene, const nlohmann::json& op) {
    std::vector<std::string> wanted;
    if (op.contains("types") && op["types"].is_array())
        for (const auto& t : op["types"])
            if (t.is_string()) wanted.push_back(lower_copy(t.get<std::string>()));
    if (wanted.empty())
        return {false, "types is required (asset types to cover, e.g. [\"cube\", \"sphere\"])", {}};
    // Present types: live mesh names lowercased up to the first '_'
    // or digit, plus intent spec shape words from the brief when
    // one is given, or an explicit "have" list.
    std::set<std::string> present;
    for (const auto& node : scene.nodes) {
        std::string name = lower_copy(node.name);
        size_t cut = name.find_first_of("_0123456789");
        if (cut != std::string::npos) name = name.substr(0, cut);
        if (!name.empty()) present.insert(name);
    }
    if (op.contains("have") && op["have"].is_array())
        for (const auto& t : op["have"])
            if (t.is_string()) present.insert(lower_copy(t.get<std::string>()));
    nlohmann::json missing = nlohmann::json::array();
    nlohmann::json have_j = nlohmann::json::array();
    for (const auto& t : wanted) {
        if (present.count(t))
            have_j.push_back(t);
        else
            missing.push_back(t);
    }
    const double coverage =
        wanted.empty() ? 1.0 : static_cast<double>(have_j.size()) / static_cast<double>(wanted.size());
    const std::string name = json_str(op, "name");
    if (!name.empty()) {
        nlohmann::json plan;
        plan["types"] = wanted;
        plan["present"] = have_j;
        plan["missing"] = missing;
        plan["coverage"] = coverage;
        scene.gen.coverage[name] = plan;
    }
    GenResult r;
    r.data["types"] = wanted;
    r.data["present"] = have_j;
    r.data["missing"] = missing;
    r.data["coverage"] = coverage;
    r.data["mutated"] = !name.empty();
    r.message = "coverage " + std::to_string(have_j.size()) + "/" + std::to_string(wanted.size()) +
                " types present";
    return r;
}

// ---------------------------------------------------------------------------
// E11 — gen_gap_drive
// ---------------------------------------------------------------------------

GenResult gen_gap_drive_op(Document& doc, const nlohmann::json& op) {
    const std::string plan_name = json_str(op, "plan");
    if (plan_name.empty()) return {false, "plan is required (a coverage plan name from gen_coverage)", {}};
    if (!doc.scene.gen.coverage.contains(plan_name))
        return {false, "no coverage plan named '" + plan_name + "'", {}};
    const auto& plan = doc.scene.gen.coverage[plan_name];
    if (!plan.contains("missing") || plan["missing"].empty()) {
        GenResult r;
        r.data["missing"] = nlohmann::json::array();
        r.data["filled"] = nlohmann::json::array();
        r.data["mutated"] = false;
        r.message = "gap-drive: no gaps in plan '" + plan_name + "'";
        return r;
    }
    // One brief "a {type}" per missing type, using an E15 template
    // when one exists for that type. Three seeds per brief, keep the
    // best, materialize it. The coverage plan is refreshed from the
    // live scene afterwards so a second call reports the new state.
    nlohmann::json filled = nlohmann::json::array();
    for (const auto& missing : plan["missing"]) {
        const std::string type = missing.get<std::string>();
        std::string brief = "a " + type;
        if (doc.scene.gen.templates.contains(type) &&
            doc.scene.gen.templates[type].contains("brief"))
            brief = doc.scene.gen.templates[type]["brief"].get<std::string>();
        SearchParams p;
        p.brief = brief;
        p.seeds = {0, 1, 2};
        p.max_tris = json_num(op, "max_tris", 0.0);
        std::vector<nlohmann::json> quarantined;
        std::vector<Candidate> cands = run_search(doc.scene, p, quarantined);
        std::vector<const Candidate*> ranked;
        for (const auto& c : cands)
            if (c.built && c.status == "kept") ranked.push_back(&c);
        std::sort(ranked.begin(), ranked.end(),
                  [](const Candidate* a, const Candidate* b) { return a->fitness > b->fitness; });
        if (ranked.empty()) {
            nlohmann::json f;
            f["type"] = type;
            f["brief"] = brief;
            f["status"] = "failed";
            f["reason"] = "no candidate built";
            filled.push_back(f);
            continue;
        }
        ApplyOutcome applied = apply_plan_atomic(doc, ranked[0]->plan);
        if (!applied.ok) {
            nlohmann::json f;
            f["type"] = type;
            f["brief"] = brief;
            f["status"] = "failed";
            f["reason"] = applied.error;
            filled.push_back(f);
            continue;
        }
        nlohmann::json f;
        f["type"] = type;
        f["brief"] = brief;
        f["seed"] = ranked[0]->seed;
        f["fitness"] = ranked[0]->fitness;
        f["status"] = "filled";
        filled.push_back(f);
    }
    // Refresh the coverage plan from the live scene.
    nlohmann::json cov;
    cov["types"] = plan["types"];
    std::set<std::string> present;
    for (const auto& node : doc.scene.nodes) {
        std::string name = lower_copy(node.name);
        size_t cut = name.find_first_of("_0123456789");
        if (cut != std::string::npos) name = name.substr(0, cut);
        if (!name.empty()) present.insert(name);
    }
    nlohmann::json have_j = nlohmann::json::array();
    nlohmann::json missing_j = nlohmann::json::array();
    for (const auto& t : plan["types"]) {
        if (present.count(t.get<std::string>()))
            have_j.push_back(t);
        else
            missing_j.push_back(t);
    }
    cov["present"] = have_j;
    cov["missing"] = missing_j;
    cov["coverage"] = plan["types"].empty()
                          ? 1.0
                          : static_cast<double>(have_j.size()) / static_cast<double>(plan["types"].size());
    doc.scene.gen.coverage[plan_name] = cov;
    GenResult r;
    r.data["plan"] = plan_name;
    r.data["filled"] = filled;
    r.data["coverage"] = cov;
    r.data["mutated"] = true;
    r.message = "gap-drive: filled " + std::to_string(filled.size()) + " gaps from plan '" + plan_name + "'";
    return r;
}

// ---------------------------------------------------------------------------
// E12 — gen_cluster_prompts
// ---------------------------------------------------------------------------

GenResult gen_cluster_prompts_op(const nlohmann::json& op) {
    std::vector<std::string> prompts;
    if (op.contains("prompts") && op["prompts"].is_array())
        for (const auto& p : op["prompts"])
            if (p.is_string()) prompts.push_back(p.get<std::string>());
    if (prompts.empty()) return {false, "prompts is required (array of prompt strings)", {}};
    const double threshold = json_num(op, "threshold", 0.6);
    // Token Jaccard similarity between prompts, union-find merge at
    // the threshold. The representative is the prompt with the most
    // content tokens (ties go to the first).
    std::vector<std::set<std::string>> tokens;
    for (const auto& p : prompts) {
        std::set<std::string> t;
        for (const auto& w : split_words(p)) t.insert(w);
        tokens.push_back(t);
    }
    std::vector<int> parent(prompts.size());
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    for (size_t i = 0; i < prompts.size(); ++i) {
        for (size_t k = i + 1; k < prompts.size(); ++k) {
            const auto& a = tokens[i];
            const auto& b = tokens[k];
            size_t inter = 0;
            for (const auto& w : a)
                if (b.count(w)) ++inter;
            const size_t uni = a.size() + b.size() - inter;
            const double jaccard = uni == 0 ? 1.0 : static_cast<double>(inter) / static_cast<double>(uni);
            if (jaccard >= threshold) {
                const int ra = find(static_cast<int>(i));
                const int rb = find(static_cast<int>(k));
                if (ra != rb) parent[rb] = ra;
            }
        }
    }
    std::map<int, std::vector<int>> groups;
    for (size_t i = 0; i < prompts.size(); ++i) groups[find(static_cast<int>(i))].push_back(static_cast<int>(i));
    nlohmann::json clusters = nlohmann::json::array();
    for (const auto& [root, members] : groups) {
        (void)root;
        int best = members[0];
        for (int m : members)
            if (tokens[m].size() > tokens[best].size()) best = m;
        nlohmann::json cl;
        cl["representative"] = prompts[best];
        nlohmann::json mem = nlohmann::json::array();
        for (int m : members) mem.push_back(prompts[m]);
        cl["members"] = mem;
        clusters.push_back(cl);
    }
    GenResult r;
    r.data["clusters"] = clusters;
    r.data["cluster_count"] = static_cast<int>(clusters.size());
    r.data["prompt_count"] = static_cast<int>(prompts.size());
    r.data["mutated"] = false;
    r.message = "clustered " + std::to_string(prompts.size()) + " prompts into " +
                std::to_string(clusters.size()) + " clusters";
    return r;
}

// ---------------------------------------------------------------------------
// E13 — gen_retry_strategy
// ---------------------------------------------------------------------------

/// The retry strategy table: failure-cause words -> a different
/// strategy and the parameters it needs. A cause that matches no
/// row is reported unhandled with no strategy, never guessed. A
/// strategy already in "tried" is never repeated: the table is
/// walked in order until an untried strategy is found.
struct RetryRow {
    const char* cause;
    const char* strategy;
    const char* reason;
    const char* params;
};

const RetryRow kRetryTable[] = {
    {"triangles", "budget_first", "the build was over budget, so retry inside a smaller budget",
     "{\"max_tris\": 500}"},
    {"budget", "budget_first", "the build was over budget, so retry inside a smaller budget",
     "{\"max_tris\": 500}"},
    {"colour", "reference_lock", "the colour was wrong, so retry against the locked reference",
     "{}"},
    {"color", "reference_lock", "the colour was wrong, so retry against the locked reference",
     "{}"},
    {"placement", "re_layout", "the placement was wrong, so retry with a fresh layout seed",
     "{\"seed\": 1}"},
    {"unbuildable", "clarify", "the brief could not build, so ask for a clearer brief",
     "{}"},
    {"style", "style_transfer", "the style was wrong, so retry with style transfer from the reference",
     "{}"},
    {"diversity", "novelty_search", "the set was too similar, so retry with novelty search",
     "{\"novelty\": true}"},
};

GenResult gen_retry_strategy_op(Scene& scene, const nlohmann::json& op) {
    const std::string brief = json_str(op, "brief");
    const std::string failure = json_str(op, "failure");
    if (brief.empty() || failure.empty())
        return {false, "brief and failure are required", {}};
    std::set<std::string> tried;
    if (op.contains("tried") && op["tried"].is_array())
        for (const auto& t : op["tried"])
            if (t.is_string()) tried.insert(t.get<std::string>());
    const std::string cause = lower_copy(failure);
    const RetryRow* row = nullptr;
    for (const auto& r : kRetryTable) {
        if (cause.find(r.cause) == std::string::npos) continue;
        if (tried.count(r.strategy)) continue;
        row = &r;
        break;
    }
    if (!row) {
        // No untried strategy for this cause: record the attempt
        // and say so, rather than repeating a failed strategy.
        nlohmann::json rec;
        rec["brief"] = brief;
        rec["failure"] = failure;
        rec["strategy"] = "";
        rec["reason"] = "no untried strategy for this failure cause";
        scene.gen.retry_log.push_back(rec);
        GenResult r;
        r.data["brief"] = brief;
        r.data["failure"] = failure;
        r.data["strategy"] = "";
        r.data["unhandled"] = true;
        r.data["mutated"] = true;
        r.message = "retry: no untried strategy for '" + failure + "'";
        return r;
    }
    nlohmann::json rec;
    rec["brief"] = brief;
    rec["failure"] = failure;
    rec["strategy"] = row->strategy;
    rec["params"] = nlohmann::json::parse(row->params);
    rec["reason"] = row->reason;
    scene.gen.retry_log.push_back(rec);
    GenResult r;
    r.data["brief"] = brief;
    r.data["failure"] = failure;
    r.data["strategy"] = row->strategy;
    r.data["params"] = rec["params"];
    r.data["reason"] = row->reason;
    r.data["mutated"] = true;
    r.message = "retry: " + std::string(row->strategy) + " for '" + failure + "'";
    return r;
}

// ---------------------------------------------------------------------------
// E14 — gen_learn_prompt
// ---------------------------------------------------------------------------

/// The prompt rewrite table: failure-cause words -> a rewrite rule
/// (what to remove from the brief, what to add). A cause with no
/// row is recorded with no rewrite, never guessed.
struct LearnRow {
    const char* cause;
    const char* remove_word;
    const char* add_text;
};

const LearnRow kLearnTable[] = {
    {"triangles", "detailed", "simple low-poly"},
    {"budget", "detailed", "simple low-poly"},
    {"colour", "", "exact colour match"},
    {"color", "", "exact colour match"},
    {"placement", "next to", "centred"},
    {"style", "", "in the reference style"},
    {"unbuildable", "", "one simple object"},
};

GenResult gen_learn_prompt_op(Scene& scene, const nlohmann::json& op) {
    const std::string brief = json_str(op, "brief");
    const std::string failure = json_str(op, "failure");
    if (brief.empty() || failure.empty())
        return {false, "brief and failure are required", {}};
    const std::string cause = lower_copy(failure);
    const LearnRow* row = nullptr;
    for (const auto& r : kLearnTable) {
        if (cause.find(r.cause) != std::string::npos) {
            row = &r;
            break;
        }
    }
    std::string adjusted = brief;
    nlohmann::json rules = nlohmann::json::array();
    bool unhandled = row == nullptr;
    if (row) {
        if (row->remove_word[0] != '\0') {
            const std::string word = row->remove_word;
            size_t pos = lower_copy(adjusted).find(word);
            if (pos != std::string::npos) {
                adjusted.erase(pos, word.size());
                // Collapse the space left behind.
                while (pos > 0 && pos < adjusted.size() && adjusted[pos] == ' ' && adjusted[pos - 1] == ' ')
                    adjusted.erase(pos, 1);
                rules.push_back(std::string("removed '") + word + "'");
            }
        }
        if (row->add_text[0] != '\0') {
            if (!adjusted.empty() && adjusted.back() != ' ') adjusted += " ";
            adjusted += row->add_text;
            rules.push_back(std::string("added '") + row->add_text + "'");
        }
    }
    nlohmann::json& entry = scene.gen.learned[brief];
    if (!entry.is_object()) entry = nlohmann::json::object();
    entry["adjusted"] = adjusted;
    entry["rules"] = rules;
    entry["unhandled"] = unhandled;
    nlohmann::json failures = entry.value("failures", nlohmann::json::array());
    failures.push_back(failure);
    entry["failures"] = failures;
    GenResult r;
    r.data["brief"] = brief;
    r.data["failure"] = failure;
    r.data["adjusted"] = adjusted;
    r.data["rules"] = rules;
    r.data["unhandled"] = unhandled;
    r.data["mutated"] = true;
    r.message = unhandled ? "learn: no rewrite rule for '" + failure + "' (recorded unhandled)"
                          : "learn: adjusted brief to '" + adjusted + "'";
    return r;
}

// ---------------------------------------------------------------------------
// E15 — gen_category_templates
// ---------------------------------------------------------------------------

/// Built-in templates use only grammar shape words (cube, sphere,
/// ball, box, cylinder, cone, torus, plane) so they always compile
/// through Family A. User templates added by "add" are stored in
/// Scene::gen.templates and survive save/load.
nlohmann::json gen_builtin_templates() {
    nlohmann::json t = nlohmann::json::object();
    t["chair"] = {{"brief", "a cube seat on a cube base"}, {"params", {{"parts", 2}}}};
    t["table"] = {{"brief", "a cube top on a cylinder leg"}, {"params", {{"parts", 2}}}};
    t["lamp"] = {{"brief", "a cone shade on a cylinder stand"}, {"params", {{"parts", 2}}}};
    t["tree"] = {{"brief", "a cone on a cylinder trunk"}, {"params", {{"parts", 2}}}};
    t["house"] = {{"brief", "a cube with a cone roof on the ground"}, {"params", {{"parts", 2}}}};
    t["car"] = {{"brief", "a cube body with a smaller cube cabin"}, {"params", {{"parts", 2}}}};
    t["cup"] = {{"brief", "a cylinder cup"}, {"params", {{"parts", 1}}}};
    t["ball"] = {{"brief", "a red sphere"}, {"params", {{"parts", 1}}}};
    t["pillar"] = {{"brief", "a tall cylinder pillar"}, {"params", {{"parts", 1}}}};
    t["donut"] = {{"brief", "a torus donut"}, {"params", {{"parts", 1}}}};
    return t;
}

GenResult gen_category_templates_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = json_str(op, "action", "list");
    nlohmann::json all = gen_builtin_templates();
    for (auto it = scene.gen.templates.begin(); it != scene.gen.templates.end(); ++it)
        all[it.key()] = it.value();
    GenResult r;
    if (action == "list") {
        nlohmann::json names = nlohmann::json::array();
        for (auto it = all.begin(); it != all.end(); ++it) names.push_back(it.key());
        r.data["templates"] = names;
        r.data["count"] = static_cast<int>(names.size());
        r.data["mutated"] = false;
        r.message = std::to_string(names.size()) + " category templates";
        return r;
    }
    if (action == "add") {
        const std::string category = json_str(op, "category");
        const std::string brief = json_str(op, "brief");
        if (category.empty() || brief.empty())
            return {false, "category and brief are required for template add", {}};
        nlohmann::json t;
        t["brief"] = brief;
        t["params"] = op.contains("params") ? op["params"] : nlohmann::json::object();
        scene.gen.templates[category] = t;
        r.data["category"] = category;
        r.data["template"] = t;
        r.data["mutated"] = true;
        r.message = "template '" + category + "' added";
        return r;
    }
    const std::string category = json_str(op, "category");
    if (category.empty()) return {false, "category is required", {}};
    if (!all.contains(category)) return {false, "no template for category '" + category + "'", {}};
    if (action == "get") {
        r.data["category"] = category;
        r.data["template"] = all[category];
        r.data["mutated"] = false;
        r.message = "template '" + category + "': " + all[category]["brief"].get<std::string>();
        return r;
    }
    if (action == "instantiate") {
        const std::string brief = all[category]["brief"].get<std::string>();
        nlohmann::json spec = intent_parse_brief(brief);
        r.data["category"] = category;
        r.data["brief"] = brief;
        r.data["spec"] = spec;
        r.data["mutated"] = false;
        r.message = "template '" + category + "' instantiates to '" + brief + "'";
        return r;
    }
    return {false, "unknown template action '" + action + "' (list/get/add/instantiate)", {}};
}

// ---------------------------------------------------------------------------
// E16 — gen_negative_prompt
// ---------------------------------------------------------------------------

GenResult gen_negative_prompt_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = json_str(op, "action", "add");
    const std::string brief = json_str(op, "brief");
    if (action == "list") {
        nlohmann::json out = nlohmann::json::object();
        if (!brief.empty()) {
            out[brief] = scene.gen.negatives.value(brief, nlohmann::json::array());
        } else {
            out = scene.gen.negatives;
        }
        GenResult r;
        r.data["negatives"] = out;
        r.data["mutated"] = false;
        r.message = "stored negatives listed";
        return r;
    }
    if (brief.empty()) return {false, "brief is required", {}};
    if (action == "clear") {
        const int n = scene.gen.negatives.contains(brief)
                          ? static_cast<int>(scene.gen.negatives[brief].size())
                          : 0;
        scene.gen.negatives.erase(brief);
        GenResult r;
        r.data["brief"] = brief;
        r.data["cleared"] = n;
        r.data["mutated"] = n > 0;
        r.message = "negatives cleared for '" + brief + "'";
        return r;
    }
    if (action == "add") {
        std::vector<std::string> negs;
        if (op.contains("negatives") && op["negatives"].is_array())
            for (const auto& n : op["negatives"])
                if (n.is_string()) negs.push_back(lower_copy(n.get<std::string>()));
        if (negs.empty()) return {false, "negatives is required (array of words)", {}};
        nlohmann::json stored = scene.gen.negatives.value(brief, nlohmann::json::array());
        for (const auto& n : negs) {
            bool exists = false;
            for (const auto& s : stored)
                if (s.is_string() && s.get<std::string>() == n) exists = true;
            if (!exists) stored.push_back(n);
        }
        scene.gen.negatives[brief] = stored;
        // Report which compiled-plan steps the negatives would
        // affect, by compiling the brief and checking the plan.
        nlohmann::json spec = intent_parse_brief(brief);
        Document base;
        nlohmann::json plan_obj = intent_plan_from_spec(base.scene, spec);
        nlohmann::json plan = plan_obj.value("steps", nlohmann::json::array());
        nlohmann::json affected = nlohmann::json::array();
        for (const auto& step : plan) {
            if (step.value("op", "") != "create") continue;
            std::string which;
            nlohmann::json one = nlohmann::json::array();
            one.push_back(step);
            if (negative_violation(one, negs, which)) {
                nlohmann::json a;
                a["step"] = step.value("name", "");
                a["primitive"] = step.value("primitive", "");
                a["violation"] = which;
                affected.push_back(a);
            }
        }
        GenResult r;
        r.data["brief"] = brief;
        r.data["negatives"] = stored;
        r.data["affected_steps"] = affected;
        r.data["mutated"] = true;
        r.message = "negatives stored for '" + brief + "': " + std::to_string(negs.size()) +
                    " word(s), " + std::to_string(affected.size()) + " plan step(s) affected";
        return r;
    }
    return {false, "unknown negative action '" + action + "' (add/list/clear)", {}};
}

// ---------------------------------------------------------------------------
// E17 — gen_weight_schedule
// ---------------------------------------------------------------------------

/// Named presets. "balanced" is the documented default
/// (critique 0.5 / conformance 0.3 / budget 0.2). A schedule is a
/// step function over generations: the weights in force at a
/// generation are those of the latest step at or before it.
nlohmann::json gen_preset_schedule(const std::string& preset) {
    nlohmann::json steps = nlohmann::json::array();
    auto add = [&](int gen, double critique, double conformance, double budget, double novelty,
                   double style) {
        nlohmann::json s;
        s["generation"] = gen;
        s["weights"] = {{"critique", critique},
                        {"conformance", conformance},
                        {"budget", budget},
                        {"novelty", novelty},
                        {"style", style}};
        steps.push_back(s);
    };
    if (preset == "conformance_first") {
        add(0, 0.2, 0.6, 0.2, 0.0, 0.0);
        add(3, 0.4, 0.4, 0.2, 0.0, 0.0);
        add(6, 0.5, 0.3, 0.2, 0.0, 0.0);
    } else if (preset == "diversity_first") {
        add(0, 0.3, 0.2, 0.1, 0.4, 0.0);
        add(3, 0.4, 0.3, 0.1, 0.2, 0.0);
        add(6, 0.5, 0.3, 0.2, 0.0, 0.0);
    } else if (preset == "budget_first") {
        add(0, 0.2, 0.2, 0.6, 0.0, 0.0);
        add(3, 0.3, 0.3, 0.4, 0.0, 0.0);
        add(6, 0.5, 0.3, 0.2, 0.0, 0.0);
    } else {
        add(0, 0.5, 0.3, 0.2, 0.0, 0.0);
    }
    return steps;
}

GenResult gen_weight_schedule_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = json_str(op, "action", "list");
    GenResult r;
    if (action == "list") {
        nlohmann::json names = nlohmann::json::array();
        for (auto it = scene.gen.schedules.begin(); it != scene.gen.schedules.end(); ++it)
            names.push_back(it.key());
        r.data["schedules"] = names;
        r.data["presets"] = nlohmann::json::array({"balanced", "conformance_first", "diversity_first", "budget_first"});
        r.data["mutated"] = false;
        r.message = std::to_string(names.size()) + " weight schedules stored";
        return r;
    }
    if (action == "create") {
        const std::string name = json_str(op, "name");
        const std::string preset = json_str(op, "preset", "balanced");
        if (name.empty()) return {false, "name is required for weight schedule create", {}};
        nlohmann::json steps;
        if (op.contains("steps") && op["steps"].is_array()) {
            steps = op["steps"];
        } else {
            steps = gen_preset_schedule(preset);
        }
        nlohmann::json sched;
        sched["steps"] = steps;
        sched["preset"] = preset;
        scene.gen.schedules[name] = sched;
        r.data["name"] = name;
        r.data["schedule"] = sched;
        r.data["mutated"] = true;
        r.message = "weight schedule '" + name + "' created from preset '" + preset + "'";
        return r;
    }
    const std::string name = json_str(op, "name");
    if (name.empty()) return {false, "name is required", {}};
    if (!scene.gen.schedules.contains(name))
        return {false, "no weight schedule named '" + name + "'", {}};
    if (action == "get") {
        r.data["name"] = name;
        r.data["schedule"] = scene.gen.schedules[name];
        r.data["mutated"] = false;
        r.message = "weight schedule '" + name + "'";
        return r;
    }
    if (action == "apply") {
        const int generation = static_cast<int>(json_num(op, "generation", 0));
        const auto& steps = scene.gen.schedules[name]["steps"];
        nlohmann::json weights = nlohmann::json::object();
        int applied_gen = -1;
        for (const auto& s : steps) {
            const int g = s.value("generation", 0);
            if (g <= generation && g > applied_gen) {
                applied_gen = g;
                weights = s["weights"];
            }
        }
        if (applied_gen < 0) return {false, "schedule '" + name + "' has no step at or before generation " + std::to_string(generation), {}};
        r.data["name"] = name;
        r.data["generation"] = generation;
        r.data["applied_generation"] = applied_gen;
        r.data["weights"] = weights;
        r.data["mutated"] = false;
        r.message = "weight schedule '" + name + "' at generation " + std::to_string(generation) +
                    " uses step " + std::to_string(applied_gen);
        return r;
    }
    return {false, "unknown weight schedule action '" + action + "' (list/create/get/apply)", {}};
}

// ---------------------------------------------------------------------------
// E18 — gen_curriculum
// ---------------------------------------------------------------------------

/// Complexity of a brief: 2 per object clause + 1 per non-default
/// placement + 1 per distinct shape, measured by parsing the brief.
/// Placement is a field on an object clause, not a clause of its
/// own: the parser records the default placement as type "row", so
/// only a placement whose type is neither empty nor "row" counts.
int brief_complexity(const std::string& brief) {
    nlohmann::json spec = intent_parse_brief(brief);
    int objects = 0, placements = 0;
    std::set<std::string> shapes;
    if (spec.contains("clauses")) {
        for (const auto& c : spec["clauses"]) {
            const std::string kind = c.value("kind", "");
            if (kind == "object") {
                ++objects;
                shapes.insert(c.value("shape", ""));
                if (c.contains("placement") && c["placement"].is_object()) {
                    const std::string ptype = c["placement"].value("type", "");
                    if (!ptype.empty() && ptype != "row") ++placements;
                }
            }
        }
    }
    return 2 * objects + placements + static_cast<int>(shapes.size());
}

GenResult gen_curriculum_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = json_str(op, "action", "order");
    GenResult r;
    if (action == "order") {
        std::vector<std::string> briefs;
        if (op.contains("briefs") && op["briefs"].is_array())
            for (const auto& b : op["briefs"])
                if (b.is_string()) briefs.push_back(b.get<std::string>());
        if (briefs.empty()) return {false, "briefs is required (array of brief strings)", {}};
        std::vector<int> idx(briefs.size());
        for (size_t i = 0; i < idx.size(); ++i) idx[i] = static_cast<int>(i);
        std::vector<int> complexity(briefs.size());
        for (size_t i = 0; i < briefs.size(); ++i) complexity[i] = brief_complexity(briefs[i]);
        std::stable_sort(idx.begin(), idx.end(),
                         [&](int a, int b) { return complexity[a] < complexity[b]; });
        const std::string name = json_str(op, "name");
        if (!name.empty()) {
            nlohmann::json cur;
            nlohmann::json blist = nlohmann::json::array();
            for (const auto& b : briefs) {
                nlohmann::json e;
                e["brief"] = b;
                e["complexity"] = brief_complexity(b);
                blist.push_back(e);
            }
            cur["briefs"] = blist;
            nlohmann::json order = nlohmann::json::array();
            for (int i : idx) order.push_back(i);
            cur["order"] = order;
            scene.gen.curricula[name] = cur;
            r.data["stored"] = name;
        }
        nlohmann::json ordered = nlohmann::json::array();
        for (int i : idx) {
            nlohmann::json e;
            e["brief"] = briefs[i];
            e["complexity"] = complexity[i];
            ordered.push_back(e);
        }
        r.data["order"] = ordered;
        r.data["mutated"] = !name.empty();
        r.message = "curriculum: " + std::to_string(briefs.size()) + " briefs ordered simple to complex";
        return r;
    }
    if (action == "next") {
        const std::string name = json_str(op, "name");
        if (name.empty() || !scene.gen.curricula.contains(name))
            return {false, "name is required and must be a stored curriculum (use action order first)", {}};
        const auto& cur = scene.gen.curricula[name];
        const int done = static_cast<int>(json_num(op, "done", 0));
        if (done >= static_cast<int>(cur["order"].size())) {
            r.data["name"] = name;
            r.data["done"] = true;
            r.data["mutated"] = false;
            r.message = "curriculum '" + name + "' is complete";
            return r;
        }
        const int next_idx = cur["order"][done].get<int>();
        r.data["name"] = name;
        r.data["done"] = false;
        r.data["next"] = cur["briefs"][next_idx];
        r.data["position"] = done;
        r.data["total"] = static_cast<int>(cur["order"].size());
        r.data["mutated"] = false;
        r.message = "curriculum '" + name + "': next is '" +
                    cur["briefs"][next_idx]["brief"].get<std::string>() + "'";
        return r;
    }
    return {false, "unknown curriculum action '" + action + "' (order/next)", {}};
}

// ---------------------------------------------------------------------------
// E19 — gen_reference_lock
// ---------------------------------------------------------------------------

GenResult gen_reference_lock_op(Scene& scene, const nlohmann::json& op) {
    const std::string action = json_str(op, "action", "status");
    GenResult r;
    if (action == "status") {
        r.data["active"] = scene.gen.reference.value("active", false);
        r.data["mesh"] = scene.gen.reference.value("mesh", "");
        if (scene.gen.reference.contains("style")) r.data["style"] = scene.gen.reference["style"];
        r.data["mutated"] = false;
        r.message = scene.gen.reference.value("active", false)
                        ? "reference locked to '" + scene.gen.reference.value("mesh", "") + "'"
                        : "no reference locked";
        return r;
    }
    if (action == "unlock") {
        scene.gen.reference["active"] = false;
        r.data["active"] = false;
        r.data["mutated"] = true;
        r.message = "reference lock released";
        return r;
    }
    if (action == "lock") {
        const std::string mesh = json_str(op, "mesh");
        if (mesh.empty()) return {false, "mesh is required for reference lock", {}};
        const int ni = scene.find_node(mesh);
        if (ni < 0) return {false, "no mesh named '" + mesh + "'", {}};
        const int mi = scene.nodes[ni].mesh;
        double lo[3], hi[3];
        mesh_bounds(scene.meshes[mi], lo, hi);
        nlohmann::json style;
        nlohmann::json palette = nlohmann::json::array();
        std::set<std::string> seen;
        for (const auto& m : scene.materials) {
            const std::string key = std::to_string(m.albedo.x) + "," + std::to_string(m.albedo.y) +
                                    "," + std::to_string(m.albedo.z);
            if (seen.insert(key).second)
                palette.push_back({m.albedo.x, m.albedo.y, m.albedo.z});
        }
        style["palette"] = palette;
        const int mat = scene.nodes[ni].material;
        style["roughness"] = mat >= 0 ? scene.materials[mat].roughness : 0.0;
        style["metallic"] = mat >= 0 ? scene.materials[mat].metallic : 0.0;
        style["longest"] = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
        style["triangles"] = mesh_triangle_count(scene.meshes[mi]);
        style["volume"] = mesh_volume(scene.meshes[mi]);
        scene.gen.reference["mesh"] = mesh;
        scene.gen.reference["style"] = style;
        scene.gen.reference["active"] = true;
        r.data["mesh"] = mesh;
        r.data["style"] = style;
        r.data["mutated"] = true;
        r.message = "reference locked to '" + mesh + "'";
        return r;
    }
    if (action == "check") {
        const std::string mesh = json_str(op, "mesh");
        if (!scene.gen.reference.value("active", false) || !scene.gen.reference.contains("style"))
            return {false, "no reference locked (use action lock first)", {}};
        const std::string target = mesh.empty() ? scene.gen.reference.value("mesh", "") : mesh;
        const int ni = scene.find_node(target);
        if (ni < 0) return {false, "no mesh named '" + target + "'", {}};
        Scene single;
        single.meshes.push_back(scene.meshes[scene.nodes[ni].mesh]);
        single.materials = scene.materials;
        const double dev = style_deviation(single, scene.gen.reference["style"]);
        r.data["mesh"] = target;
        r.data["deviation"] = dev;
        r.data["score"] = 1.0 - dev;
        r.data["mutated"] = false;
        r.message = "reference check: '" + target + "' scores " + std::to_string(1.0 - dev);
        return r;
    }
    return {false, "unknown reference action '" + action + "' (lock/unlock/status/check)", {}};
}

// ---------------------------------------------------------------------------
// E20 — gen_batch_scoring
// ---------------------------------------------------------------------------

GenResult gen_batch_scoring_op(const Scene& scene, const nlohmann::json& op) {
    // Source: a stored population's records, or the live scene's
    // meshes scored by critique on fresh single-mesh scenes.
    std::vector<double> fitnesses;
    std::vector<nlohmann::json> items;
    const std::string population = json_str(op, "population");
    if (!population.empty()) {
        if (!scene.gen.populations.contains(population))
            return {false, "no population named '" + population + "'", {}};
        const auto& rec = scene.gen.populations[population];
        if (!rec.contains("candidates")) return {false, "population '" + population + "' has no candidates", {}};
        std::vector<nlohmann::json> vecs;
        std::vector<const nlohmann::json*> kept;
        for (const auto& cj : rec["candidates"]) {
            if (!cj.contains("features") || !cj["features"].is_array() || cj["features"].empty()) continue;
            kept.push_back(&cj);
            vecs.push_back(cj["features"]);
        }
        if (kept.empty()) return {false, "population '" + population + "' has no scored candidates", {}};
        std::vector<int> kept_dims;
        std::vector<std::vector<double>> norm = normalize_features(vecs, kept_dims);
        double diversity = 1.0;
        if (norm.size() > 1 && !norm[0].empty()) {
            double sum = 0.0;
            int pairs = 0;
            for (size_t i = 0; i < norm.size(); ++i)
                for (size_t k = i + 1; k < norm.size(); ++k) {
                    sum += feature_distance(norm[i], norm[k]);
                    ++pairs;
                }
            diversity = pairs > 0 ? sum / pairs : 1.0;
        }
        for (const auto* cj : kept) {
            fitnesses.push_back(cj->value("fitness", 0.0));
            items.push_back(*cj);
        }
        GenResult r;
        r.data["population"] = population;
        r.data["items"] = items;
        r.data["count"] = static_cast<int>(items.size());
        double mean_fitness = 0.0;
        for (double f : fitnesses) mean_fitness += f;
        mean_fitness /= static_cast<double>(fitnesses.size());
        r.data["mean_fitness"] = mean_fitness;
        r.data["diversity"] = diversity;
        r.data["coherence"] = 1.0 - diversity;
        r.data["overall"] = 0.5 * mean_fitness + 0.3 * diversity + 0.2 * (1.0 - diversity);
        r.data["mutated"] = false;
        r.message = "batch score for population '" + population + "': overall " +
                    std::to_string(r.data["overall"].get<double>());
        return r;
    }
    if (scene.meshes.empty()) return {false, "no meshes in the scene to score", {}};
    // Live meshes: critique each alone, coherence from palette
    // spread, diversity from pairwise feature distance.
    std::vector<nlohmann::json> vecs;
    for (const auto& node : scene.nodes) {
        if (node.mesh < 0) continue;
        Scene single;
        single.meshes.push_back(scene.meshes[node.mesh]);
        single.materials = scene.materials;
        Node sn;
        sn.name = node.name;
        sn.mesh = 0;
        sn.material = node.material;
        single.nodes.push_back(sn);
        double critique = 0.0;
        VerifyResult c = verify_render_critique_op(single, {{"max_rounds", 1}});
        if (c.ok && c.data.contains("rounds") && !c.data["rounds"].empty())
            critique = c.data["rounds"][0].value("score", 0.0);
        nlohmann::json item;
        item["mesh"] = node.name;
        item["critique"] = critique;
        items.push_back(item);
        fitnesses.push_back(critique);
        vecs.push_back(feature_vector(single));
    }
    if (items.empty()) return {false, "no meshes in the scene to score", {}};
    std::vector<int> kept_dims;
    std::vector<std::vector<double>> norm = normalize_features(vecs, kept_dims);
    double diversity = 1.0;
    if (norm.size() > 1 && !norm[0].empty()) {
        double sum = 0.0;
        int pairs = 0;
        for (size_t i = 0; i < norm.size(); ++i)
            for (size_t k = i + 1; k < norm.size(); ++k) {
                sum += feature_distance(norm[i], norm[k]);
                ++pairs;
            }
        diversity = pairs > 0 ? sum / pairs : 1.0;
    }
    double mean_fitness = 0.0;
    for (double f : fitnesses) mean_fitness += f;
    mean_fitness /= static_cast<double>(fitnesses.size());
    // Coherence: 1 minus the mean palette distance to the set's
    // mean albedo, so a set that shares one palette scores near 1.
    double coherence = 1.0;
    if (!scene.materials.empty()) {
        double r = 0, g = 0, b = 0;
        for (const auto& m : scene.materials) {
            r += m.albedo.x;
            g += m.albedo.y;
            b += m.albedo.z;
        }
        const double n = static_cast<double>(scene.materials.size());
        const Vec3 mean{static_cast<float>(r / n), static_cast<float>(g / n), static_cast<float>(b / n)};
        double sum = 0.0;
        for (const auto& m : scene.materials) {
            const double dr = m.albedo.x - mean.x;
            const double dg = m.albedo.y - mean.y;
            const double db = m.albedo.z - mean.z;
            sum += std::sqrt(dr * dr + dg * dg + db * db) / std::sqrt(3.0);
        }
        coherence = clamp01(1.0 - sum / n);
    }
    GenResult r;
    r.data["items"] = items;
    r.data["count"] = static_cast<int>(items.size());
    r.data["mean_fitness"] = mean_fitness;
    r.data["diversity"] = diversity;
    r.data["coherence"] = coherence;
    r.data["overall"] = 0.5 * mean_fitness + 0.3 * diversity + 0.2 * coherence;
    r.data["mutated"] = false;
    r.message = "batch score: " + std::to_string(items.size()) + " meshes, overall " +
                std::to_string(r.data["overall"].get<double>());
    return r;
}

}  // namespace kiln
