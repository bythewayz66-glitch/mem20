#include "audio.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

AudioResult fail(const std::string& m) {
    AudioResult r;
    r.ok = false;
    r.message = m;
    return r;
}
AudioResult ok(json data, const std::string& m = "") {
    AudioResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
    return r;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}
std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
bool ranged(const char* k, double lo, double hi, double v, std::string& err) {
    if (!(v >= lo && v <= hi)) {
        err = std::string(k) + " must be in [" + std::to_string(lo) + "," +
              std::to_string(hi) + "]";
        return false;
    }
    return true;
}
double mean_of(const std::vector<double>& v) {
    if (v.empty()) return 0;
    double s = 0;
    for (double x : v) s += x;
    return s / static_cast<double>(v.size());
}
double pearson(const std::vector<double>& a, const std::vector<double>& b) {
    const size_t n = std::min(a.size(), b.size());
    if (n < 3) return 0;
    double ma = 0, mb = 0;
    for (size_t i = 0; i < n; ++i) { ma += a[i]; mb += b[i]; }
    ma /= static_cast<double>(n); mb /= static_cast<double>(n);
    double sab = 0, saa = 0, sbb = 0;
    for (size_t i = 0; i < n; ++i) {
        sab += (a[i] - ma) * (b[i] - mb);
        saa += (a[i] - ma) * (a[i] - ma);
        sbb += (b[i] - mb) * (b[i] - mb);
    }
    if (saa <= 1e-12 || sbb <= 1e-12) return 0;
    return sab / std::sqrt(saa * sbb);
}

// --- viseme model ----------------------------------------------------------

struct VisemeDef { const char* name; double aperture; };
const VisemeDef kVisemes[] = {
    {"rest", 0.05}, {"bilabial", 0.0}, {"labiodental", 0.15},
    {"dental", 0.25}, {"alveolar", 0.30}, {"sibilant", 0.20},
    {"postalveolar", 0.35}, {"velar", 0.40}, {"lateral", 0.35},
    {"rhotic", 0.30}, {"rounded", 0.25}, {"open", 0.90},
    {"spread", 0.45}, {"round_open", 0.60},
};
constexpr int kVisemeCount = 14;

int viseme_index(const std::string& name) {
    const std::string n = lower(name);
    for (int i = 0; i < kVisemeCount; ++i)
        if (n == kVisemes[i].name) return i;
    return -1;
}

/// Phoneme (ARPAbet-ish, stress digits stripped) or viseme name ->
/// viseme index, -1 unknown. Stated mapping; unknown labels are
/// named by callers, never guessed.
int phoneme_viseme(const std::string& label) {
    std::string p = lower(label);
    while (!p.empty() && p.back() >= '0' && p.back() <= '9') p.pop_back();
    const int direct = viseme_index(p);
    if (direct >= 0) return direct;
    static const std::map<std::string, const char*> kMap = {
        {"sil", "rest"}, {"sp", "rest"}, {"pause", "rest"},
        {"m", "bilabial"}, {"b", "bilabial"}, {"p", "bilabial"},
        {"f", "labiodental"}, {"v", "labiodental"},
        {"th", "dental"}, {"dh", "dental"},
        {"t", "alveolar"}, {"d", "alveolar"}, {"n", "alveolar"},
        {"s", "sibilant"}, {"z", "sibilant"},
        {"ch", "postalveolar"}, {"jh", "postalveolar"},
        {"sh", "postalveolar"}, {"zh", "postalveolar"},
        {"k", "velar"}, {"g", "velar"}, {"ng", "velar"},
        {"l", "lateral"}, {"r", "rhotic"}, {"er", "rhotic"},
        {"w", "rounded"}, {"uw", "rounded"}, {"uh", "round_open"},
        {"aa", "open"}, {"ae", "open"}, {"ah", "open"}, {"aw", "open"},
        {"ay", "open"}, {"eh", "spread"}, {"ey", "spread"},
        {"ih", "spread"}, {"iy", "spread"}, {"ao", "round_open"},
        {"ow", "round_open"}, {"oy", "round_open"}, {"y", "spread"},
        {"hh", "open"},
    };
    const auto it = kMap.find(p);
    return it == kMap.end() ? -1 : viseme_index(it->second);
}

// --- scene resolution ------------------------------------------------------

const AudioTrack* find_track(const Scene& s, const json& op,
                             const std::string& kind, std::string& err) {
    const std::string name =
        str(op, "track", str(op, (kind + "_track").c_str(), ""));
    for (const auto& t : s.audio_tracks)
        if (!name.empty() && t.name == name) {
            if (!kind.empty() && t.kind != kind) {
                err = "audio track '" + name + "' is kind " + t.kind +
                      ", not " + kind;
                return nullptr;
            }
            return &t;
        }
    if (!name.empty()) {
        err = "audio track '" + name + "' not found";
        return nullptr;
    }
    for (const auto& t : s.audio_tracks)
        if (kind.empty() || t.kind == kind) return &t;
    err = "no " + (kind.empty() ? std::string("audio") : kind) +
          " track declared (audio_track_declare first)";
    return nullptr;
}
AudioTrack* find_track_mut(Scene& s, const std::string& name) {
    for (auto& t : s.audio_tracks)
        if (t.name == name) return &t;
    return nullptr;
}
const Clip* resolve_clip(const Scene& s, const json& op, std::string& err) {
    const std::string name = str(op, "clip", "");
    if (!name.empty()) {
        const Clip* c = s.clip_named(name);
        if (!c) err = "clip '" + name + "' not found";
        return c;
    }
    const Clip* c = s.active();
    if (!c) err = "no active clip (clip_create first, or pass clip)";
    return c;
}
Clip* resolve_clip_mut(Scene& s, const json& op, std::string& err) {
    const std::string name = str(op, "clip", "");
    if (!name.empty()) {
        Clip* c = s.clip_named(name);
        if (!c) err = "clip '" + name + "' not found";
        return c;
    }
    Clip* c = s.active();
    if (!c) err = "no active clip (clip_create first, or pass clip)";
    return c;
}
/// Node + mesh for a target name; falls back to first mesh node with
/// shape keys, then first mesh node.
bool resolve_mesh_node(Scene& s, const json& op, int& node_out,
                       Mesh*& mesh_out, std::string& err) {
    const std::string name = str(op, "target", str(op, "node", ""));
    auto usable = [&](int i) {
        return s.nodes[static_cast<size_t>(i)].mesh >= 0 &&
               s.nodes[static_cast<size_t>(i)].mesh <
                   static_cast<int>(s.meshes.size());
    };
    int ni = name.empty() ? -1 : s.find_node(name);
    if (!name.empty() && (ni < 0 || !usable(ni))) {
        err = "target node '" + name + "' not found or has no mesh";
        return false;
    }
    if (ni < 0) {
        for (size_t i = 0; i < s.nodes.size() && ni < 0; ++i)
            if (usable(static_cast<int>(i)) &&
                !s.meshes[static_cast<size_t>(
                              s.nodes[i].mesh)]
                     .shapes.empty())
                ni = static_cast<int>(i);
        for (size_t i = 0; i < s.nodes.size() && ni < 0; ++i)
            if (usable(static_cast<int>(i))) ni = static_cast<int>(i);
    }
    if (ni < 0) { err = "no mesh node in scene"; return false; }
    node_out = ni;
    mesh_out = &s.meshes[static_cast<size_t>(
        s.nodes[static_cast<size_t>(ni)].mesh)];
    return true;
}
int frame_of(double time, double fps) {
    return 1 + static_cast<int>(std::llround(time * fps));
}

/// Expected aperture per frame from a phoneme track, frames
/// [1, end_frame]. Unknown phonemes contribute rest and are counted.
std::vector<double> expected_aperture(const AudioTrack& t, double fps,
                                      int end_frame, int& unknown_out) {
    std::vector<double> out(static_cast<size_t>(std::max(0, end_frame)) + 1,
                            kVisemes[0].aperture);
    unknown_out = 0;
    for (const auto& e : t.events) {
        const int v = phoneme_viseme(e.label);
        if (v < 0) { ++unknown_out; continue; }
        const int f0 = frame_of(e.time, fps);
        const int f1 = frame_of(e.time + std::max(0.0, e.duration), fps);
        for (int f = std::max(1, f0); f <= std::min(end_frame, f1); ++f)
            out[static_cast<size_t>(f)] = kVisemes[v].aperture;
    }
    return out;
}

/// Shape-key index for a viseme on a mesh: "viseme_<name>" or bare
/// "<name>", -1 absent.
int shape_for_viseme(const Mesh& m, int viseme) {
    const std::string want = kVisemes[viseme].name;
    for (size_t i = 0; i < m.shapes.size(); ++i) {
        const std::string n = lower(m.shapes[i].name);
        if (n == want || n == "viseme_" + want) return static_cast<int>(i);
    }
    return -1;
}

/// Sampled mouth aperture per frame from the clip's morph-weights
/// track on `node`: sum of shape weight x viseme aperture (shapes
/// that are not visemes contribute 0). Linear/step interp stated;
/// bezier weights keys sample linearly (named in report model).
bool sampled_aperture(const Clip& clip, const std::string& node,
                      const Mesh& mesh, int end_frame,
                      std::vector<double>& out, std::string& err) {
    const Track* tr = clip.track_for(node, Channel::Weights);
    if (!tr || tr->keys.empty()) {
        err = "clip '" + clip.name + "' has no morph-weights track on '" +
              node + "' (lip_sync_bake first)";
        return false;
    }
    std::vector<double> shape_ap(mesh.shapes.size(), 0.0);
    for (size_t i = 0; i < mesh.shapes.size(); ++i) {
        std::string n = lower(mesh.shapes[i].name);
        if (n.rfind("viseme_", 0) == 0) n = n.substr(7);
        const int v = viseme_index(n);
        if (v >= 0) shape_ap[i] = kVisemes[v].aperture;
    }
    out.assign(static_cast<size_t>(std::max(0, end_frame)) + 1, 0.0);
    for (int f = 1; f <= end_frame; ++f) {
        const Keyframe* a = &tr->keys.front();
        const Keyframe* b = &tr->keys.back();
        for (const auto& k : tr->keys) {
            if (k.frame <= f) a = &k;
            if (k.frame >= f) { b = &k; break; }
        }
        double u = 0;
        if (b->frame > a->frame && a->interp != Interp::Step)
            u = clampd(static_cast<double>(f - a->frame) /
                           static_cast<double>(b->frame - a->frame),
                       0, 1);
        double ap = 0, total_w = 0;
        for (size_t i = 0; i < shape_ap.size(); ++i) {
            const double wa = i < a->weights.size() ? a->weights[i] : 0;
            const double wb = i < b->weights.size() ? b->weights[i] : 0;
            const double w = wa + (wb - wa) * u;
            ap += w * shape_ap[i];
            if (shape_ap[i] > 0 || w > 0) total_w += w;
        }
        // Weighted-average aperture when coarticulation stacks
        // weights past 1; a lone partial weight stays partial.
        if (total_w > 1) ap /= total_w;
        out[static_cast<size_t>(f)] = ap;
    }
    return true;
}

struct LipSyncMeasure {
    double mae = 0, correlation = 0, score = 0;
    int offset_frames = 0, frames = 0, unknown_phonemes = 0;
};
bool measure_lip_sync(Scene& s, const json& op, LipSyncMeasure& m,
                      json& ctx, std::string& err) {
    const AudioTrack* t = find_track(s, op, "phoneme", err);
    if (!t) return false;
    const Clip* clip = resolve_clip(s, op, err);
    if (!clip) return false;
    int ni = -1; Mesh* mesh = nullptr;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return false;
    const std::string node = s.nodes[static_cast<size_t>(ni)].name;
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    double last = 0;
    for (const auto& e : t->events) last = std::max(last, e.time + e.duration);
    const int end_frame =
        std::max(clip->end(), frame_of(last, fps));
    if (end_frame > 200000) { err = "lip-sync span past 200000 frames"; return false; }
    int unknown = 0;
    const auto expected = expected_aperture(*t, fps, end_frame, unknown);
    std::vector<double> actual;
    if (!sampled_aperture(*clip, node, *mesh, end_frame, actual, err))
        return false;
    auto mae_at = [&](int shift) {
        double sum = 0; int n = 0;
        for (int f = 1; f <= end_frame; ++f) {
            const int g = f + shift;
            if (g < 1 || g > end_frame) continue;
            sum += std::abs(actual[static_cast<size_t>(g)] -
                            expected[static_cast<size_t>(f)]);
            ++n;
        }
        return n ? sum / n : 1.0;
    };
    m.mae = mae_at(0);
    m.offset_frames = 0;
    double best = m.mae;
    for (int shift = -12; shift <= 12; ++shift) {
        const double v = mae_at(shift);
        if (v < best - 1e-9) { best = v; m.offset_frames = shift; }
    }
    std::vector<double> ea(expected.begin() + 1, expected.end());
    std::vector<double> aa(actual.begin() + 1, actual.end());
    m.correlation = pearson(ea, aa);
    // Score scale stated: MAE 0.9 (near full aperture range) = 0.
    m.score = clampd(1.0 - m.mae / 0.9, 0, 1);
    m.frames = end_frame;
    m.unknown_phonemes = unknown;
    ctx = {{"track", t->name}, {"clip", clip->name}, {"target", node},
           {"fps", fps}, {"model", "viseme aperture, linear weights sampling"}};
    return true;
}

/// Accent frames: keyframes on the named node's tracks, or every
/// track when no target. Sorted, deduplicated.
std::vector<int> accent_frames(const Clip& clip, const std::string& node) {
    std::set<int> frames;
    for (const auto& tr : clip.tracks) {
        if (!node.empty() && tr.node != node) continue;
        for (const auto& k : tr.keys) frames.insert(k.frame);
    }
    return {frames.begin(), frames.end()};
}
struct BeatMeasure {
    double mean_abs_error = 0, max_abs_error = 0, on_beat_fraction = 0;
    int accents = 0, beats = 0;
    json worst = json::array();
};
bool measure_beats(Scene& s, const json& op, BeatMeasure& m, json& ctx,
                   std::string& err) {
    const AudioTrack* t = find_track(s, op, "beat", err);
    if (!t) return false;
    if (t->events.empty()) { err = "beat track '" + t->name + "' has no beats"; return false; }
    const Clip* clip = resolve_clip(s, op, err);
    if (!clip) return false;
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    const double tol = num(op, "tolerance_frames", 1.0);
    std::vector<int> beats;
    for (const auto& e : t->events) beats.push_back(frame_of(e.time, fps));
    std::sort(beats.begin(), beats.end());
    const auto accents = accent_frames(*clip, str(op, "target", ""));
    if (accents.empty()) { err = "clip '" + clip->name + "' has no accent keys"; return false; }
    std::vector<std::pair<double, json>> scored;
    double sum = 0; int on = 0;
    for (int f : accents) {
        int nearest = beats.front();
        for (int b : beats)
            if (std::abs(b - f) < std::abs(nearest - f)) nearest = b;
        const double e = std::abs(f - nearest);
        sum += e;
        m.max_abs_error = std::max(m.max_abs_error, e);
        if (e <= tol) ++on;
        scored.push_back({e, {{"frame", f}, {"nearest_beat_frame", nearest},
                              {"error_frames", f - nearest}}});
    }
    std::sort(scored.begin(), scored.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < scored.size() && i < 8; ++i)
        if (scored[i].first > tol) m.worst.push_back(scored[i].second);
    m.accents = static_cast<int>(accents.size());
    m.beats = static_cast<int>(beats.size());
    m.mean_abs_error = sum / accents.size();
    m.on_beat_fraction =
        static_cast<double>(on) / static_cast<double>(accents.size());
    ctx = {{"track", t->name}, {"clip", clip->name}, {"fps", fps},
           {"tolerance_frames", tol}};
    return true;
}

// --- expression model ------------------------------------------------------

/// Canonical expression shape names + declared emotion prototypes.
/// A stated model for readability scoring, not a perception claim.
const char* kExprShapes[] = {"smile", "frown", "brow_up", "brow_down",
                             "eye_wide", "eye_squint", "jaw_open",
                             "cheek_raise", "nose_wrinkle", "lip_press"};
constexpr int kExprShapeCount = 10;
struct EmotionDef { const char* name; double v[kExprShapeCount]; };
const EmotionDef kEmotions[] = {
    {"neutral", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {"joy",     {0.9, 0, 0.2, 0, 0.2, 0.3, 0.3, 0.7, 0, 0}},
    {"sad",     {0, 0.8, 0.5, 0.2, 0, 0.2, 0, 0, 0, 0.4}},
    {"anger",   {0, 0.5, 0, 0.9, 0.3, 0.5, 0.1, 0, 0.6, 0.7}},
    {"fear",    {0, 0.3, 0.9, 0, 0.9, 0, 0.5, 0, 0, 0.2}},
    {"surprise",{0.2, 0, 0.9, 0, 0.8, 0, 0.8, 0.2, 0, 0}},
    {"disgust", {0, 0.6, 0, 0.5, 0, 0.6, 0.1, 0.3, 0.9, 0.5}},
};
constexpr int kEmotionCount = 7;
/// Declared conflicting pairs (indices into kExprShapes).
const std::pair<int, int> kConflicts[] = {
    {0, 1}, {2, 3}, {4, 5}, {6, 9}, {0, 9},
};

/// Live expression values: mesh shape values, overridden by the
/// clip weights track sampled at `frame` when a clip is given.
std::map<std::string, double> expression_values(Scene& s, const json& op,
                                                Mesh& mesh,
                                                const std::string& node) {
    std::map<std::string, double> vals;
    for (const auto& sh : mesh.shapes) vals[lower(sh.name)] = sh.value;
    std::string err;
    const Clip* clip = resolve_clip(s, op, err);
    if (clip) {
        const Track* tr = clip->track_for(node, Channel::Weights);
        if (tr && !tr->keys.empty()) {
            const int frame =
                static_cast<int>(num(op, "frame", clip->end()));
            const Keyframe* a = &tr->keys.front();
            const Keyframe* b = &tr->keys.back();
            for (const auto& k : tr->keys) {
                if (k.frame <= frame) a = &k;
                if (k.frame >= frame) { b = &k; break; }
            }
            double u = 0;
            if (b->frame > a->frame && a->interp != Interp::Step)
                u = clampd(static_cast<double>(frame - a->frame) /
                               static_cast<double>(b->frame - a->frame),
                           0, 1);
            for (size_t i = 0; i < mesh.shapes.size(); ++i) {
                const double wa = i < a->weights.size() ? a->weights[i] : 0;
                const double wb = i < b->weights.size() ? b->weights[i] : 0;
                vals[lower(mesh.shapes[i].name)] = wa + (wb - wa) * u;
            }
        }
    }
    return vals;
}
double expr_get(const std::map<std::string, double>& vals,
                const std::string& name) {
    const auto it = vals.find(name);
    if (it != vals.end()) return it->second;
    // L/R average counts toward the canonical name.
    const auto l = vals.find(name + "_l"), r = vals.find(name + "_r");
    if (l != vals.end() || r != vals.end()) {
        const double lv = l == vals.end() ? 0 : l->second;
        const double rv = r == vals.end() ? 0 : r->second;
        return (lv + rv) / 2;
    }
    return 0;
}
struct AsymMeasure {
    double mean_asymmetry = 0, max_asymmetry = 0;
    int pairs = 0;
    json worst = json::array();
};
AsymMeasure measure_asymmetry(const std::map<std::string, double>& vals) {
    AsymMeasure m;
    std::map<std::string, std::pair<double, double>> pairs;
    std::map<std::string, std::pair<bool, bool>> seen;
    for (const auto& [name, v] : vals) {
        std::string base;
        int side = -1;
        auto suffix = [&](const std::string& suf, int sd) {
            if (name.size() > suf.size() &&
                name.compare(name.size() - suf.size(), suf.size(), suf) == 0) {
                base = name.substr(0, name.size() - suf.size());
                side = sd;
                return true;
            }
            return false;
        };
        if (suffix("_l", 0) || suffix(".l", 0) || suffix("_left", 0) ||
            suffix("_r", 1) || suffix(".r", 1) || suffix("_right", 1)) {
            if (side == 0) { pairs[base].first = v; seen[base].first = true; }
            else { pairs[base].second = v; seen[base].second = true; }
        } else if (name.rfind("left_", 0) == 0) {
            pairs[name.substr(5)].first = v; seen[name.substr(5)].first = true;
        } else if (name.rfind("right_", 0) == 0) {
            pairs[name.substr(6)].second = v; seen[name.substr(6)].second = true;
        }
    }
    std::vector<std::pair<double, json>> scored;
    double sum = 0;
    for (const auto& [base, lr] : pairs) {
        if (!seen[base].first || !seen[base].second) continue;
        const double d = std::abs(lr.first - lr.second);
        sum += d;
        m.max_asymmetry = std::max(m.max_asymmetry, d);
        ++m.pairs;
        scored.push_back({d, {{"shape", base}, {"left", lr.first},
                              {"right", lr.second}, {"asymmetry", d}}});
    }
    std::sort(scored.begin(), scored.end(),
              [](const auto& a, const auto& b) { return a.first > b.first; });
    for (size_t i = 0; i < scored.size() && i < 8; ++i)
        m.worst.push_back(scored[i].second);
    m.mean_asymmetry = m.pairs ? sum / m.pairs : 0;
    return m;
}
struct ReadMeasure {
    std::string nearest;
    double distance = 0, readability = 0, margin = 0;
};
ReadMeasure measure_readability(const std::map<std::string, double>& vals) {
    std::vector<std::pair<double, std::string>> dists;
    for (int e = 0; e < kEmotionCount; ++e) {
        double sq = 0;
        for (int i = 0; i < kExprShapeCount; ++i) {
            const double d = expr_get(vals, kExprShapes[i]) - kEmotions[e].v[i];
            sq += d * d;
        }
        dists.push_back({std::sqrt(sq), kEmotions[e].name});
    }
    std::sort(dists.begin(), dists.end());
    ReadMeasure m;
    m.nearest = dists[0].second;
    m.distance = dists[0].first;
    m.margin = dists[1].first - dists[0].first;
    m.readability = clampd(1.0 / (1.0 + m.distance), 0, 1);
    return m;
}
double conflict_score(const std::map<std::string, double>& vals,
                      json* named) {
    double worst = 0;
    for (const auto& [a, b] : kConflicts) {
        const double va = expr_get(vals, kExprShapes[a]);
        const double vb = expr_get(vals, kExprShapes[b]);
        const double c = std::min(va, vb);
        worst = std::max(worst, c);
        if (named && c > 0.05)
            named->push_back({{"pair", {kExprShapes[a], kExprShapes[b]}},
                              {"values", {va, vb}}, {"conflict", c}});
    }
    return worst;
}

json track_summary(const AudioTrack& t) {
    double last = 0;
    for (const auto& e : t.events) last = std::max(last, e.time + e.duration);
    if (!t.samples.empty())
        last = std::max(last, static_cast<double>(t.samples.size()) *
                                  t.sample_interval);
    return {{"name", t.name}, {"kind", t.kind}, {"fps", t.fps},
            {"events", static_cast<int>(t.events.size())},
            {"samples", static_cast<int>(t.samples.size())},
            {"duration_s", last}, {"source", t.source}};
}

}  // namespace

nlohmann::json audio_tracks_to_json(const std::vector<AudioTrack>& tracks) {
    json out = json::array();
    for (const auto& t : tracks) {
        json jt = {{"name", t.name}, {"kind", t.kind}, {"fps", t.fps},
                   {"sample_interval", t.sample_interval},
                   {"source", t.source},
                   {"events", json::array()}, {"samples", t.samples}};
        for (const auto& e : t.events)
            jt["events"].push_back({{"time", e.time},
                                    {"duration", e.duration},
                                    {"label", e.label},
                                    {"value", e.value}});
        out.push_back(std::move(jt));
    }
    return out;
}
void audio_tracks_from_json(const nlohmann::json& j,
                            std::vector<AudioTrack>& tracks) {
    tracks.clear();
    if (!j.is_array()) return;
    for (const auto& jt : j) {
        if (!jt.is_object() || !jt.contains("name") ||
            !jt["name"].is_string() || !jt.contains("kind") ||
            !jt["kind"].is_string())
            continue;  // invalid entry dropped, never repaired
        AudioTrack t;
        t.name = jt["name"].get<std::string>();
        t.kind = jt["kind"].get<std::string>();
        if (t.kind != "phoneme" && t.kind != "beat" &&
            t.kind != "envelope" && t.kind != "dialogue")
            continue;
        t.fps = jt.value("fps", 24.0);
        t.sample_interval = jt.value("sample_interval", 0.01);
        t.source = jt.value("source", std::string("declared"));
        if (jt.contains("events") && jt["events"].is_array())
            for (const auto& je : jt["events"]) {
                if (!je.is_object()) continue;
                AudioEvent e;
                e.time = je.value("time", 0.0);
                e.duration = je.value("duration", 0.0);
                e.label = je.value("label", std::string(""));
                e.value = je.value("value", 1.0);
                t.events.push_back(std::move(e));
            }
        if (jt.contains("samples") && jt["samples"].is_array())
            for (const auto& js : jt["samples"])
                if (js.is_number()) t.samples.push_back(js.get<double>());
        tracks.push_back(std::move(t));
    }
}

// --- read-only ops ---------------------------------------------------------

AudioResult audio_track_list_op(Scene& s, const json&) {
    json list = json::array();
    for (const auto& t : s.audio_tracks) list.push_back(track_summary(t));
    return ok({{"tracks", list},
               {"count", static_cast<int>(s.audio_tracks.size())}});
}
AudioResult audio_track_inspect_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, str(op, "kind", ""), err);
    if (!t) return fail(err);
    json data = track_summary(*t);
    json events = json::array();
    const size_t cap = 200;
    for (size_t i = 0; i < t->events.size() && i < cap; ++i)
        events.push_back({{"time", t->events[i].time},
                          {"duration", t->events[i].duration},
                          {"label", t->events[i].label},
                          {"value", t->events[i].value}});
    data["events_list"] = events;
    data["events_truncated"] = t->events.size() > cap;
    data["sample_interval"] = t->sample_interval;
    return ok(data);
}
AudioResult audio_envelope_report_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "envelope", err);
    if (!t) return fail(err);
    if (t->samples.empty())
        return fail("envelope track '" + t->name + "' has no samples");
    double peak = 0, sq = 0;
    for (double v : t->samples) {
        peak = std::max(peak, std::abs(v));
        sq += v * v;
    }
    const double rms =
        std::sqrt(sq / static_cast<double>(t->samples.size()));
    const double thresh = num(op, "onset_threshold", 0.35) * peak;
    json onsets = json::array();
    int onset_count = 0;
    for (size_t i = 1; i < t->samples.size(); ++i)
        if (t->samples[i - 1] < thresh && t->samples[i] >= thresh) {
            ++onset_count;
            if (onsets.size() < 64)
                onsets.push_back(static_cast<double>(i) * t->sample_interval);
        }
    return ok({{"track", t->name}, {"source", t->source},
               {"samples", static_cast<int>(t->samples.size())},
               {"duration_s", static_cast<double>(t->samples.size()) *
                                  t->sample_interval},
               {"peak", peak}, {"rms", rms},
               {"crest_factor", rms > 1e-9 ? peak / rms : 0},
               {"mean", mean_of(t->samples)},
               {"onset_count", onset_count}, {"onsets_s", onsets}});
}
AudioResult audio_beat_report_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "beat", err);
    if (!t) return fail(err);
    if (t->events.size() < 2)
        return fail("beat track '" + t->name + "' needs at least 2 beats");
    std::vector<double> times;
    for (const auto& e : t->events) times.push_back(e.time);
    std::sort(times.begin(), times.end());
    std::vector<double> gaps;
    for (size_t i = 1; i < times.size(); ++i)
        gaps.push_back(times[i] - times[i - 1]);
    const double mean_gap = mean_of(gaps);
    double var = 0;
    for (double g : gaps) var += (g - mean_gap) * (g - mean_gap);
    const double sd = std::sqrt(var / static_cast<double>(gaps.size()));
    return ok({{"track", t->name}, {"source", t->source},
               {"beats", static_cast<int>(times.size())},
               {"bpm", mean_gap > 1e-9 ? 60.0 / mean_gap : 0},
               {"mean_interval_s", mean_gap},
               {"interval_cv", mean_gap > 1e-9 ? sd / mean_gap : 0},
               {"first_s", times.front()}, {"last_s", times.back()}});
}
AudioResult lip_sync_report_op(Scene& s, const json& op) {
    LipSyncMeasure m; json ctx; std::string err;
    if (!measure_lip_sync(s, op, m, ctx, err)) return fail(err);
    ctx["mae"] = m.mae;
    ctx["correlation"] = m.correlation;
    ctx["score"] = m.score;
    ctx["offset_frames"] = m.offset_frames;
    ctx["frames"] = m.frames;
    ctx["unknown_phonemes"] = m.unknown_phonemes;
    return ok(ctx);
}
AudioResult lip_sync_offset_report_op(Scene& s, const json& op) {
    LipSyncMeasure m; json ctx; std::string err;
    if (!measure_lip_sync(s, op, m, ctx, err)) return fail(err);
    const double fps = ctx["fps"].get<double>();
    ctx["offset_frames"] = m.offset_frames;
    ctx["offset_ms"] = fps > 0 ? m.offset_frames * 1000.0 / fps : 0;
    ctx["mae_at_zero"] = m.mae;
    ctx["direction"] = m.offset_frames > 0 ? "mouth_late"
                       : m.offset_frames < 0 ? "mouth_early" : "in_sync";
    return ok(ctx);
}
AudioResult viseme_coverage_report_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "phoneme", err);
    if (!t) return fail(err);
    int ni = -1; Mesh* mesh = nullptr;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return fail(err);
    std::set<int> needed;
    json unknown = json::array();
    for (const auto& e : t->events) {
        const int v = phoneme_viseme(e.label);
        if (v < 0) {
            if (unknown.size() < 32) unknown.push_back(e.label);
        } else needed.insert(v);
    }
    json missing = json::array(), present = json::array();
    for (int v : needed)
        (shape_for_viseme(*mesh, v) >= 0 ? present : missing)
            .push_back(kVisemes[v].name);
    return ok({{"track", t->name},
               {"target", s.nodes[static_cast<size_t>(ni)].name},
               {"visemes_needed", static_cast<int>(needed.size())},
               {"present", present}, {"missing", missing},
               {"coverage", needed.empty() ? 1.0
                    : static_cast<double>(present.size()) /
                          static_cast<double>(needed.size())},
               {"unknown_phonemes", unknown}});
}
AudioResult beat_alignment_report_op(Scene& s, const json& op) {
    BeatMeasure m; json ctx; std::string err;
    if (!measure_beats(s, op, m, ctx, err)) return fail(err);
    ctx["accents"] = m.accents;
    ctx["beats"] = m.beats;
    ctx["mean_abs_error_frames"] = m.mean_abs_error;
    ctx["max_abs_error_frames"] = m.max_abs_error;
    ctx["on_beat_fraction"] = m.on_beat_fraction;
    ctx["off_beat"] = m.worst;
    return ok(ctx);
}
namespace {
bool expression_ctx(Scene& s, const json& op,
                    std::map<std::string, double>& vals, json& ctx,
                    std::string& err) {
    int ni = -1; Mesh* mesh = nullptr;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return false;
    const std::string node = s.nodes[static_cast<size_t>(ni)].name;
    vals = expression_values(s, op, *mesh, node);
    ctx = {{"target", node},
           {"shapes", static_cast<int>(mesh->shapes.size())}};
    return true;
}
}  // namespace
AudioResult expression_report_op(Scene& s, const json& op) {
    std::map<std::string, double> vals; json ctx; std::string err;
    if (!expression_ctx(s, op, vals, ctx, err)) return fail(err);
    json values = json::object();
    for (const auto& [n, v] : vals) values[n] = v;
    const auto asym = measure_asymmetry(vals);
    const auto read = measure_readability(vals);
    json named = json::array();
    ctx["values"] = values;
    ctx["mean_asymmetry"] = asym.mean_asymmetry;
    ctx["nearest_emotion"] = read.nearest;
    ctx["readability"] = read.readability;
    ctx["conflict"] = conflict_score(vals, &named);
    ctx["conflicts"] = named;
    return ok(ctx);
}
AudioResult expression_asymmetry_report_op(Scene& s, const json& op) {
    std::map<std::string, double> vals; json ctx; std::string err;
    if (!expression_ctx(s, op, vals, ctx, err)) return fail(err);
    const auto asym = measure_asymmetry(vals);
    if (asym.pairs == 0)
        return fail("no _L/_R shape-key pairs on target (asymmetry "
                    "needs paired shapes)");
    ctx["pairs"] = asym.pairs;
    ctx["mean_asymmetry"] = asym.mean_asymmetry;
    ctx["max_asymmetry"] = asym.max_asymmetry;
    ctx["worst"] = asym.worst;
    return ok(ctx);
}
AudioResult expression_readability_report_op(Scene& s, const json& op) {
    std::map<std::string, double> vals; json ctx; std::string err;
    if (!expression_ctx(s, op, vals, ctx, err)) return fail(err);
    const auto read = measure_readability(vals);
    ctx["nearest_emotion"] = read.nearest;
    ctx["distance"] = read.distance;
    ctx["margin"] = read.margin;
    ctx["readability"] = read.readability;
    ctx["model"] = "declared emotion prototypes over canonical shapes";
    const std::string want = lower(str(op, "emotion", ""));
    if (!want.empty()) {
        bool known = false;
        for (int e = 0; e < kEmotionCount; ++e)
            if (want == kEmotions[e].name) known = true;
        if (!known) return fail("unknown emotion '" + want + "'");
        ctx["intended_emotion"] = want;
        ctx["reads_as_intended"] = read.nearest == want;
    }
    return ok(ctx);
}
AudioResult expression_combination_report_op(Scene& s, const json& op) {
    std::map<std::string, double> vals; json ctx; std::string err;
    if (!expression_ctx(s, op, vals, ctx, err)) return fail(err);
    json named = json::array();
    ctx["conflict"] = conflict_score(vals, &named);
    ctx["conflicts"] = named;
    double total = 0;
    for (int i = 0; i < kExprShapeCount; ++i)
        total += std::abs(expr_get(vals, kExprShapes[i]));
    ctx["total_activation"] = total;
    ctx["overdriven"] = total > num(op, "max_activation", 2.5);
    return ok(ctx);
}
AudioResult performance_timing_report_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "dialogue", err);
    if (!t) return fail(err);
    if (t->events.empty())
        return fail("dialogue track '" + t->name + "' has no cues");
    std::vector<AudioEvent> ev = t->events;
    std::sort(ev.begin(), ev.end(),
              [](const AudioEvent& a, const AudioEvent& b) {
                  return a.time < b.time;
              });
    const double hold_thresh = num(op, "hold_threshold_s", 1.0);
    std::vector<double> gaps, durations;
    json holds = json::array();
    int overlaps = 0;
    for (size_t i = 0; i < ev.size(); ++i) {
        durations.push_back(ev[i].duration);
        if (i + 1 < ev.size()) {
            const double gap = ev[i + 1].time - (ev[i].time + ev[i].duration);
            gaps.push_back(gap);
            if (gap < 0) ++overlaps;
            if (gap > hold_thresh && holds.size() < 32)
                holds.push_back({{"after", ev[i].label},
                                 {"before", ev[i + 1].label},
                                 {"gap_s", gap}});
        }
    }
    const double span = ev.back().time + ev.back().duration - ev.front().time;
    return ok({{"track", t->name}, {"cues", static_cast<int>(ev.size())},
               {"span_s", span},
               {"mean_cue_s", mean_of(durations)},
               {"mean_gap_s", gaps.empty() ? 0 : mean_of(gaps)},
               {"overlaps", overlaps}, {"holds", holds},
               {"hold_count", static_cast<int>(holds.size())},
               {"cues_per_minute",
                span > 1e-9 ? ev.size() * 60.0 / span : 0}});
}
AudioResult dialogue_overlap_report_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "dialogue", err);
    if (!t) return fail(err);
    json pairs = json::array();
    double total_overlap = 0;
    for (size_t i = 0; i < t->events.size(); ++i)
        for (size_t j = i + 1; j < t->events.size(); ++j) {
            const auto& a = t->events[i];
            const auto& b = t->events[j];
            const double ov = std::min(a.time + a.duration,
                                       b.time + b.duration) -
                              std::max(a.time, b.time);
            if (ov > 0) {
                total_overlap += ov;
                if (pairs.size() < 32)
                    pairs.push_back({{"a", a.label}, {"b", b.label},
                                     {"overlap_s", ov},
                                     {"same_speaker", a.label == b.label}});
            }
        }
    return ok({{"track", t->name}, {"overlaps", pairs},
               {"overlap_count", static_cast<int>(pairs.size())},
               {"total_overlap_s", total_overlap}});
}
AudioResult reaction_timing_report_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "dialogue", err);
    if (!t) return fail(err);
    const Clip* clip = resolve_clip(s, op, err);
    if (!clip) return fail(err);
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    const auto accents = accent_frames(*clip, str(op, "target", ""));
    if (accents.empty())
        return fail("clip '" + clip->name + "' has no accent keys");
    const double max_latency = num(op, "max_latency_frames", 24);
    json rows = json::array();
    std::vector<double> latencies;
    int too_slow = 0, no_reaction = 0;
    for (const auto& e : t->events) {
        const int cue = frame_of(e.time + e.duration, fps);
        int reaction = -1;
        for (int f : accents)
            if (f >= cue) { reaction = f; break; }
        if (reaction < 0) { ++no_reaction; continue; }
        const double lat = reaction - cue;
        latencies.push_back(lat);
        if (lat > max_latency) ++too_slow;
        if (rows.size() < 32)
            rows.push_back({{"cue", e.label}, {"cue_end_frame", cue},
                            {"reaction_frame", reaction},
                            {"latency_frames", lat}});
    }
    return ok({{"track", t->name}, {"clip", clip->name}, {"fps", fps},
               {"reactions", rows},
               {"mean_latency_frames", mean_of(latencies)},
               {"too_slow", too_slow}, {"no_reaction", no_reaction}});
}
AudioResult envelope_correlation_report_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "envelope", err);
    if (!t) return fail(err);
    if (t->samples.size() < 3)
        return fail("envelope track '" + t->name + "' needs >= 3 samples");
    const Clip* clip = resolve_clip(s, op, err);
    if (!clip) return fail(err);
    const std::string node = str(op, "target", "");
    if (node.empty()) return fail("target node required");
    const std::string channel = lower(str(op, "channel", "location"));
    const int axis = static_cast<int>(num(op, "axis", 1));
    if (axis < 0 || axis > 2) return fail("axis must be 0, 1 or 2");
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    std::vector<double> env, chan;
    const int frames = static_cast<int>(t->samples.size() *
                                        t->sample_interval * fps);
    if (frames < 3) return fail("envelope too short at clip fps");
    for (int f = 1; f <= frames; ++f) {
        const double time = (f - 1) / fps;
        const size_t idx = std::min(
            t->samples.size() - 1,
            static_cast<size_t>(time / t->sample_interval));
        env.push_back(t->samples[idx]);
        std::vector<std::pair<std::string, AnimSample>> samples;
        sample_clip_full(*clip, f, samples);
        double v = 0;
        for (const auto& [n, sm] : samples)
            if (n == node) {
                const Vec3 vec = channel == "rotation" ? sm.rotation_deg
                                 : channel == "scale" ? sm.scale
                                                      : sm.location;
                v = axis == 0 ? vec.x : axis == 1 ? vec.y : vec.z;
            }
        chan.push_back(v);
    }
    return ok({{"track", t->name}, {"clip", clip->name},
               {"target", node}, {"channel", channel}, {"axis", axis},
               {"frames", frames}, {"correlation", pearson(env, chan)}});
}
namespace {
json audit_sections(Scene& s, const json& op, int& passed, int& total) {
    json sections = json::object();
    passed = 0; total = 0;
    std::string err;
    LipSyncMeasure lm; json ctx;
    if (measure_lip_sync(s, op, lm, ctx, err)) {
        ++total;
        const bool pass = lm.score >= num(op, "min_lip_sync_score", 0.7) &&
                          std::abs(lm.offset_frames) <=
                              num(op, "max_offset_frames", 2);
        if (pass) ++passed;
        sections["lip_sync"] = {{"pass", pass}, {"score", lm.score},
                                {"offset_frames", lm.offset_frames},
                                {"mae", lm.mae}};
    } else sections["lip_sync"] = {{"skipped", err}};
    err.clear();
    BeatMeasure bm;
    if (measure_beats(s, op, bm, ctx, err)) {
        ++total;
        const bool pass =
            bm.on_beat_fraction >= num(op, "min_on_beat_fraction", 0.8);
        if (pass) ++passed;
        sections["beat"] = {{"pass", pass},
                            {"on_beat_fraction", bm.on_beat_fraction},
                            {"mean_abs_error_frames", bm.mean_abs_error}};
    } else sections["beat"] = {{"skipped", err}};
    std::map<std::string, double> vals;
    err.clear();
    if (expression_ctx(s, op, vals, ctx, err)) {
        const auto asym = measure_asymmetry(vals);
        if (asym.pairs > 0) {
            ++total;
            const bool pass =
                asym.mean_asymmetry <= num(op, "max_asymmetry", 0.15);
            if (pass) ++passed;
            sections["asymmetry"] = {{"pass", pass},
                                     {"mean_asymmetry", asym.mean_asymmetry},
                                     {"pairs", asym.pairs}};
        } else sections["asymmetry"] = {{"skipped", "no _L/_R pairs"}};
        const auto read = measure_readability(vals);
        ++total;
        const bool pass =
            read.readability >= num(op, "min_readability", 0.5);
        if (pass) ++passed;
        sections["readability"] = {{"pass", pass},
                                   {"nearest_emotion", read.nearest},
                                   {"readability", read.readability}};
        json named = json::array();
        const double conflict = conflict_score(vals, &named);
        ++total;
        const bool cpass = conflict <= num(op, "max_conflict", 0.25);
        if (cpass) ++passed;
        sections["combination"] = {{"pass", cpass}, {"conflict", conflict},
                                   {"conflicts", named}};
    } else sections["expression"] = {{"skipped", err}};
    return sections;
}
}  // namespace
AudioResult performance_audit_op(Scene& s, const json& op) {
    int passed = 0, total = 0;
    json sections = audit_sections(s, op, passed, total);
    return ok({{"sections", sections}, {"passed", passed},
               {"total", total},
               {"score", total ? static_cast<double>(passed) / total : 0}});
}
AudioResult performance_gate_op(Scene& s, const json& op) {
    int passed = 0, total = 0;
    json sections = audit_sections(s, op, passed, total);
    if (total == 0)
        return fail("performance_gate: nothing measurable (declare "
                    "tracks and a clip/target first)");
    json failed = json::array();
    for (auto it = sections.begin(); it != sections.end(); ++it)
        if (it.value().contains("pass") &&
            !it.value()["pass"].get<bool>())
            failed.push_back(it.key());
    return ok({{"pass", failed.empty()}, {"failed", failed},
               {"sections", sections}, {"passed", passed},
               {"total", total}});
}

// --- mutating ops ----------------------------------------------------------

AudioResult audio_track_declare_op(Scene& s, const json& op) {
    AudioTrack t;
    t.name = str(op, "name", str(op, "track", ""));
    t.kind = lower(str(op, "kind", ""));
    if (t.name.empty()) return fail("name required");
    if (t.kind != "phoneme" && t.kind != "beat" && t.kind != "envelope" &&
        t.kind != "dialogue")
        return fail("kind must be phoneme|beat|envelope|dialogue, got '" +
                    t.kind + "'");
    if (find_track_mut(s, t.name) &&
        !op.value("replace", false))
        return fail("audio track '" + t.name +
                    "' already exists (replace=true to overwrite)");
    std::string err;
    t.fps = num(op, "fps", 24.0);
    if (!ranged("fps", 1, 240, t.fps, err)) return fail(err);
    t.sample_interval = num(op, "sample_interval", 0.01);
    if (!ranged("sample_interval", 0.0001, 10, t.sample_interval, err))
        return fail(err);
    if (op.contains("events")) {
        if (!op["events"].is_array()) return fail("events must be an array");
        for (const auto& je : op["events"]) {
            if (!je.is_object() || !je.contains("time") ||
                !je["time"].is_number())
                return fail("each event needs a numeric time");
            AudioEvent e;
            e.time = je["time"].get<double>();
            e.duration = je.value("duration", 0.0);
            e.label = je.value("label", std::string(""));
            e.value = je.value("value", 1.0);
            if (e.time < 0 || e.duration < 0)
                return fail("event time/duration must be >= 0");
            t.events.push_back(std::move(e));
        }
    }
    if (op.contains("samples")) {
        if (!op["samples"].is_array()) return fail("samples must be an array");
        for (const auto& js : op["samples"]) {
            if (!js.is_number()) return fail("samples must be numbers");
            const double v = js.get<double>();
            if (v < 0 || v > 1)
                return fail("envelope samples must be in [0,1]");
            t.samples.push_back(v);
        }
    }
    if (t.kind == "envelope" && t.samples.empty())
        return fail("envelope track needs samples");
    if (t.kind != "envelope" && t.events.empty())
        return fail(t.kind + " track needs events");
    if (t.kind == "phoneme") {
        json unknown = json::array();
        for (const auto& e : t.events)
            if (phoneme_viseme(e.label) < 0 && unknown.size() < 32)
                unknown.push_back(e.label);
        if (!unknown.empty() && !op.value("allow_unknown", false))
            return fail("unknown phoneme labels: " + unknown.dump() +
                        " (allow_unknown=true to keep them)");
    }
    std::sort(t.events.begin(), t.events.end(),
              [](const AudioEvent& a, const AudioEvent& b) {
                  return a.time < b.time;
              });
    if (AudioTrack* existing = find_track_mut(s, t.name)) *existing = t;
    else s.audio_tracks.push_back(t);
    return ok(track_summary(t), "declared " + t.kind + " track " + t.name);
}
AudioResult audio_track_remove_op(Scene& s, const json& op) {
    const std::string name = str(op, "name", str(op, "track", ""));
    for (size_t i = 0; i < s.audio_tracks.size(); ++i)
        if (s.audio_tracks[i].name == name) {
            s.audio_tracks.erase(s.audio_tracks.begin() +
                                 static_cast<long>(i));
            return ok({{"removed", name}});
        }
    return fail("audio track '" + name + "' not found");
}
AudioResult audio_track_copy_op(Scene& s, const json& op) {
    const std::string from = str(op, "track", str(op, "name", ""));
    const std::string to = str(op, "to", str(op, "other", ""));
    if (to.empty()) return fail("to (new track name) required");
    AudioTrack* src = find_track_mut(s, from);
    if (!src) return fail("audio track '" + from + "' not found");
    if (find_track_mut(s, to) && !op.value("replace", false))
        return fail("audio track '" + to + "' already exists");
    AudioTrack copy = *src;
    copy.name = to;
    const double shift = num(op, "shift_s", 0);
    for (auto& e : copy.events) e.time = std::max(0.0, e.time + shift);
    if (AudioTrack* existing = find_track_mut(s, to)) *existing = copy;
    else s.audio_tracks.push_back(copy);
    return ok(track_summary(copy));
}

/// Real WAV analysis: RIFF PCM 8/16/24/32 + float32, mono mix,
/// 10 ms RMS envelope + onset times from energy rise. Anything
/// else refuses by name — no fake analysis.
AudioResult audio_wav_analyze_op(Scene& s, const json& op) {
    const std::string path = str(op, "path", "");
    if (path.empty()) return fail("path required");
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return fail("cannot open WAV file '" + path + "'");
    std::vector<uint8_t> bytes;
    uint8_t buf[65536];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0)
        bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);
    auto u32 = [&](size_t at) -> uint32_t {
        return static_cast<uint32_t>(bytes[at]) |
               (static_cast<uint32_t>(bytes[at + 1]) << 8) |
               (static_cast<uint32_t>(bytes[at + 2]) << 16) |
               (static_cast<uint32_t>(bytes[at + 3]) << 24);
    };
    auto u16 = [&](size_t at) -> uint16_t {
        return static_cast<uint16_t>(bytes[at] | (bytes[at + 1] << 8));
    };
    if (bytes.size() < 44 ||
        std::memcmp(bytes.data(), "RIFF", 4) != 0 ||
        std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        return fail("'" + path + "' is not a RIFF/WAVE file");
    int format = -1, channels = 0, bits = 0;
    uint32_t rate = 0;
    size_t data_at = 0, data_len = 0;
    for (size_t at = 12; at + 8 <= bytes.size();) {
        const uint32_t len = u32(at + 4);
        if (std::memcmp(bytes.data() + at, "fmt ", 4) == 0 &&
            at + 8 + 16 <= bytes.size()) {
            format = u16(at + 8);
            channels = u16(at + 10);
            rate = u32(at + 12);
            bits = u16(at + 22);
        } else if (std::memcmp(bytes.data() + at, "data", 4) == 0) {
            data_at = at + 8;
            data_len = std::min<size_t>(len, bytes.size() - data_at);
            break;
        }
        at += 8 + len + (len % 2);
    }
    if (format < 0 || data_at == 0)
        return fail("WAV missing fmt/data chunk");
    if (format != 1 && format != 3)
        return fail("unsupported WAV format tag " + std::to_string(format) +
                    " (only PCM=1 and float=3 are analysed)");
    if (channels < 1 || channels > 8 || rate == 0)
        return fail("unsupported WAV channels/rate");
    if ((format == 1 && bits != 8 && bits != 16 && bits != 24 &&
         bits != 32) ||
        (format == 3 && bits != 32))
        return fail("unsupported WAV bit depth " + std::to_string(bits));
    const int bytes_per = bits / 8;
    const size_t frames = data_len / (bytes_per * channels);
    if (frames == 0) return fail("WAV data chunk is empty");
    std::vector<double> mono(frames, 0.0);
    for (size_t i = 0; i < frames; ++i) {
        double sum = 0;
        for (int c = 0; c < channels; ++c) {
            const size_t at = data_at + (i * channels + c) * bytes_per;
            double v = 0;
            if (format == 3) {
                float fv;
                std::memcpy(&fv, bytes.data() + at, 4);
                v = fv;
            } else if (bits == 8) {
                v = (bytes[at] - 128) / 128.0;
            } else if (bits == 16) {
                int16_t sv = static_cast<int16_t>(u16(at));
                v = sv / 32768.0;
            } else if (bits == 24) {
                int32_t sv = bytes[at] | (bytes[at + 1] << 8) |
                             (bytes[at + 2] << 16);
                if (sv & 0x800000) sv -= 0x1000000;
                v = sv / 8388608.0;
            } else {
                int32_t sv = static_cast<int32_t>(u32(at));
                v = sv / 2147483648.0;
            }
            sum += v;
        }
        mono[i] = sum / channels;
    }
    const double window_s = num(op, "window_s", 0.01);
    std::string err;
    if (!ranged("window_s", 0.001, 1.0, window_s, err)) return fail(err);
    const size_t win = std::max<size_t>(
        1, static_cast<size_t>(std::llround(window_s * rate)));
    AudioTrack env;
    env.name = str(op, "name", "WavEnvelope");
    env.kind = "envelope";
    env.fps = num(op, "fps", 24.0);
    env.sample_interval = static_cast<double>(win) / rate;
    env.source = path;
    double peak = 0;
    for (size_t at = 0; at < frames; at += win) {
        const size_t end = std::min(frames, at + win);
        double sq = 0;
        for (size_t i = at; i < end; ++i) sq += mono[i] * mono[i];
        const double rms = std::sqrt(sq / static_cast<double>(end - at));
        env.samples.push_back(rms);
        peak = std::max(peak, rms);
    }
    if (peak > 1e-9)
        for (double& v : env.samples) v = clampd(v / peak, 0, 1);
    // Onsets: envelope rise past threshold after a quieter window,
    // min interval between onsets.
    const double thresh = num(op, "onset_threshold", 0.35);
    const double min_gap = num(op, "min_onset_interval_s", 0.12);
    AudioTrack beats;
    beats.name = str(op, "beat_name", env.name + "Beats");
    beats.kind = "beat";
    beats.fps = env.fps;
    beats.source = path;
    double last_onset = -1e9;
    for (size_t i = 1; i < env.samples.size(); ++i) {
        const double time = static_cast<double>(i) * env.sample_interval;
        if (env.samples[i - 1] < thresh && env.samples[i] >= thresh &&
            time - last_onset >= min_gap) {
            beats.events.push_back({time, 0, "onset", env.samples[i]});
            last_onset = time;
        }
    }
    auto store = [&](AudioTrack& t) {
        if (AudioTrack* existing = find_track_mut(s, t.name)) *existing = t;
        else s.audio_tracks.push_back(t);
    };
    store(env);
    if (op.value("store_beats", true)) store(beats);
    return ok({{"path", path}, {"sample_rate", rate},
               {"channels", channels}, {"bits", bits},
               {"duration_s", static_cast<double>(frames) / rate},
               {"envelope_track", env.name},
               {"envelope_samples", static_cast<int>(env.samples.size())},
               {"peak_rms", peak},
               {"onsets", static_cast<int>(beats.events.size())},
               {"beat_track", beats.name}});
}

namespace {
/// Deterministic shape-key delta from bbox-relative position.
/// Stated model: lower half is the mouth/jaw zone, weighted by
/// depth below centre; each viseme/expression moves that zone in a
/// declared direction. Real geometry, analytic deltas.
std::vector<Vec3> shape_delta(const Mesh& mesh, const std::string& kind,
                              double amount) {
    std::vector<Vec3> delta(mesh.positions.size(), Vec3{0, 0, 0});
    if (mesh.positions.empty()) return delta;
    Vec3 lo = mesh.positions[0], hi = mesh.positions[0];
    for (const auto& p : mesh.positions) {
        lo.x = std::min(lo.x, p.x); lo.y = std::min(lo.y, p.y);
        lo.z = std::min(lo.z, p.z);
        hi.x = std::max(hi.x, p.x); hi.y = std::max(hi.y, p.y);
        hi.z = std::max(hi.z, p.z);
    }
    const double cx = (lo.x + hi.x) / 2, cy = (lo.y + hi.y) / 2;
    const double hx = std::max(1e-6, static_cast<double>(hi.x - lo.x) / 2);
    const double hy = std::max(1e-6, static_cast<double>(hi.y - lo.y) / 2);
    const double hz = std::max(1e-6, static_cast<double>(hi.z - lo.z) / 2);
    for (size_t i = 0; i < mesh.positions.size(); ++i) {
        const Vec3 p = mesh.positions[i];
        const double nx = (p.x - cx) / hx;          // -1..1
        const double ny = (p.y - cy) / hy;
        const double lower = clampd(-ny, 0, 1);     // jaw zone weight
        const double upper = clampd(ny, 0, 1);      // brow zone weight
        const double corner = std::abs(nx) * lower; // mouth corners
        const double front = clampd((p.z - (lo.z + hi.z) / 2) / hz, 0, 1);
        Vec3 d{0, 0, 0};
        if (kind == "open" || kind == "jaw_open") d.y = -amount * lower;
        else if (kind == "bilabial" || kind == "lip_press") {
            d.y = amount * 0.3 * lower; d.z = -amount * 0.2 * front * lower;
        } else if (kind == "spread" || kind == "smile") {
            d.x = amount * 0.5 * nx * lower; d.y = amount * 0.4 * corner;
        } else if (kind == "frown") d.y = -amount * 0.4 * corner;
        else if (kind == "rounded" || kind == "round_open") {
            d.x = -amount * 0.4 * nx * lower; d.z = amount * 0.5 * front * lower;
            if (kind == "round_open") d.y = -amount * 0.5 * lower;
        } else if (kind == "sibilant") d.y = amount * 0.15 * lower;
        else if (kind == "brow_up") d.y = amount * upper;
        else if (kind == "brow_down") {
            d.y = -amount * upper; d.x = -amount * 0.2 * nx * upper;
        } else if (kind == "eye_wide") d.y = amount * 0.3 * upper;
        else if (kind == "eye_squint") d.y = -amount * 0.3 * upper;
        else if (kind == "cheek_raise") d.y = amount * 0.4 * (1 - std::abs(ny));
        else if (kind == "nose_wrinkle") d.y = amount * 0.3 * front * (1 - std::abs(ny));
        else {  // remaining visemes: aperture-scaled jaw drop
            const int v = viseme_index(kind);
            const double ap = v >= 0 ? kVisemes[v].aperture : 0.3;
            d.y = -amount * ap * lower;
            d.z = amount * 0.2 * front * lower;
        }
        delta[i] = d;
    }
    return delta;
}
int ensure_shape(Mesh& mesh, const std::string& name,
                 const std::string& delta_kind, double amount) {
    for (size_t i = 0; i < mesh.shapes.size(); ++i)
        if (lower(mesh.shapes[i].name) == lower(name))
            return static_cast<int>(i);
    ShapeKey sk;
    sk.name = name;
    sk.delta = shape_delta(mesh, delta_kind, amount);
    sk.value = 0;
    mesh.shapes.push_back(std::move(sk));
    return static_cast<int>(mesh.shapes.size()) - 1;
}
}  // namespace

AudioResult viseme_preset_apply_op(Scene& s, const json& op) {
    int ni = -1; Mesh* mesh = nullptr; std::string err;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return fail(err);
    if (mesh->positions.empty())
        return fail("target mesh has no positions");
    const double amount = num(op, "amount", 0.1);
    if (!ranged("amount", 0.001, 2.0, amount, err)) return fail(err);
    json created = json::array();
    for (int v = 0; v < kVisemeCount; ++v) {
        const std::string name = std::string("viseme_") + kVisemes[v].name;
        const size_t before = mesh->shapes.size();
        ensure_shape(*mesh, name, kVisemes[v].name, amount);
        if (mesh->shapes.size() > before) created.push_back(name);
    }
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"created", created},
               {"shape_keys", static_cast<int>(mesh->shapes.size())},
               {"model", "bbox-relative analytic deltas, lower-half jaw zone"}});
}
AudioResult lip_sync_bake_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "phoneme", err);
    if (!t) return fail(err);
    Clip* clip = resolve_clip_mut(s, op, err);
    if (!clip) return fail(err);
    int ni = -1; Mesh* mesh = nullptr;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return fail(err);
    const std::string node = s.nodes[static_cast<size_t>(ni)].name;
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    const double coartic = num(op, "coarticulation", 0.25);
    if (!ranged("coarticulation", 0, 1, coartic, err)) return fail(err);
    json missing = json::array();
    std::vector<int> shape_of(kVisemeCount, -1);
    for (int v = 0; v < kVisemeCount; ++v) {
        shape_of[static_cast<size_t>(v)] = shape_for_viseme(*mesh, v);
    }
    for (const auto& e : t->events) {
        const int v = phoneme_viseme(e.label);
        if (v >= 0 && shape_of[static_cast<size_t>(v)] < 0 &&
            std::find(missing.begin(), missing.end(),
                      json(kVisemes[v].name)) == missing.end())
            missing.push_back(kVisemes[v].name);
    }
    if (!missing.empty())
        return fail("missing viseme shape keys: " + missing.dump() +
                    " (viseme_preset_apply first)");
    Track* tr = clip->track_for(node, Channel::Weights);
    if (!tr) {
        clip->tracks.push_back(Track{node, Channel::Weights, {}});
        tr = &clip->tracks.back();
    }
    if (op.value("replace", true)) tr->keys.clear();
    const size_t nshapes = mesh->shapes.size();
    auto add_key = [&](int frame, int viseme, double weight) {
        for (auto& k : tr->keys)
            if (k.frame == frame) {
                if (k.weights.size() < nshapes) k.weights.resize(nshapes, 0);
                const int si = shape_of[static_cast<size_t>(viseme)];
                if (si >= 0)
                    k.weights[static_cast<size_t>(si)] =
                        std::max(static_cast<double>(
                                     k.weights[static_cast<size_t>(si)]),
                                 weight);
                return;
            }
        Keyframe k;
        k.frame = frame;
        k.interp = Interp::Linear;
        k.weights.assign(nshapes, 0.0f);
        const int si = shape_of[static_cast<size_t>(viseme)];
        if (si >= 0) k.weights[static_cast<size_t>(si)] =
            static_cast<float>(weight);
        tr->keys.push_back(std::move(k));
    };
    int baked = 0, unknown = 0;
    for (size_t i = 0; i < t->events.size(); ++i) {
        const auto& e = t->events[i];
        const int v = phoneme_viseme(e.label);
        if (v < 0) { ++unknown; continue; }
        const int f0 = frame_of(e.time, fps);
        const int f1 = frame_of(e.time + std::max(0.0, e.duration), fps);
        add_key(f0, v, 1.0);
        // Hold key two frames before the boundary so the mouth
        // holds the viseme and transitions briefly, instead of
        // drifting linearly across the whole phoneme.
        if (f1 - 2 > f0) add_key(f1 - 2, v, 1.0);
        if (f1 > f0) add_key(f1, v, 1.0);
        if (coartic > 0 && i + 1 < t->events.size()) {
            const int nv = phoneme_viseme(t->events[i + 1].label);
            if (nv >= 0 && nv != v) add_key(f1, nv, coartic);
        }
        ++baked;
    }
    clip->sort_keys();
    return ok({{"track", t->name}, {"clip", clip->name}, {"target", node},
               {"events_baked", baked}, {"unknown_phonemes", unknown},
               {"keys", static_cast<int>(tr->keys.size())}});
}
AudioResult lip_sync_repair_op(Scene& s, const json& op) {
    LipSyncMeasure before; json ctx; std::string err;
    if (!measure_lip_sync(s, op, before, ctx, err)) return fail(err);
    Clip* clip = resolve_clip_mut(s, op, err);
    if (!clip) return fail(err);
    const std::string node = ctx["target"].get<std::string>();
    Track* tr = clip->track_for(node, Channel::Weights);
    if (!tr) return fail("no morph-weights track to shift");
    const int shift = op.contains("shift_frames")
        ? static_cast<int>(num(op, "shift_frames", 0))
        : -before.offset_frames;
    for (auto& k : tr->keys) k.frame = std::max(1, k.frame + shift);
    clip->sort_keys();
    // Merge duplicate frames after clamping by max weight.
    std::vector<Keyframe> merged;
    for (auto& k : tr->keys) {
        if (!merged.empty() && merged.back().frame == k.frame) {
            auto& dst = merged.back().weights;
            if (dst.size() < k.weights.size()) dst.resize(k.weights.size(), 0);
            for (size_t i = 0; i < k.weights.size(); ++i)
                dst[i] = std::max(dst[i], k.weights[i]);
        } else merged.push_back(k);
    }
    tr->keys = std::move(merged);
    LipSyncMeasure after;
    if (!measure_lip_sync(s, op, after, ctx, err)) return fail(err);
    return ok({{"shift_frames", shift},
               {"before", {{"mae", before.mae},
                           {"offset_frames", before.offset_frames},
                           {"score", before.score}}},
               {"after", {{"mae", after.mae},
                          {"offset_frames", after.offset_frames},
                          {"score", after.score}}}});
}
AudioResult beat_accent_add_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "beat", err);
    if (!t) return fail(err);
    Clip* clip = resolve_clip_mut(s, op, err);
    if (!clip) return fail(err);
    const std::string node = str(op, "target", "");
    if (node.empty() || s.find_node(node) < 0)
        return fail("target node '" + node + "' not found");
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    const double amount = num(op, "amount", 0.2);
    const int axis = static_cast<int>(num(op, "axis", 1));
    if (axis < 0 || axis > 2) return fail("axis must be 0, 1 or 2");
    Track* tr = clip->track_for(node, Channel::Location);
    if (!tr) {
        clip->tracks.push_back(Track{node, Channel::Location, {}});
        tr = &clip->tracks.back();
    }
    const Vec3 base = s.nodes[static_cast<size_t>(s.find_node(node))]
                          .translation;
    int added = 0;
    for (const auto& e : t->events) {
        const int f = frame_of(e.time, fps);
        bool exists = false;
        for (const auto& k : tr->keys) if (k.frame == f) exists = true;
        if (exists) continue;
        Keyframe k;
        k.frame = f;
        k.interp = Interp::Linear;
        k.value = base;
        if (axis == 0) k.value.x += static_cast<float>(amount * e.value);
        if (axis == 1) k.value.y += static_cast<float>(amount * e.value);
        if (axis == 2) k.value.z += static_cast<float>(amount * e.value);
        tr->keys.push_back(k);
        ++added;
    }
    clip->sort_keys();
    return ok({{"track", t->name}, {"clip", clip->name}, {"target", node},
               {"accents_added", added}});
}
AudioResult beat_snap_repair_op(Scene& s, const json& op) {
    BeatMeasure before; json ctx; std::string err;
    if (!measure_beats(s, op, before, ctx, err)) return fail(err);
    const AudioTrack* t = find_track(s, op, "beat", err);
    Clip* clip = resolve_clip_mut(s, op, err);
    if (!clip || !t) return fail(err);
    const double fps = ctx["fps"].get<double>();
    const double max_snap = num(op, "max_snap_frames", 6);
    std::vector<int> beats;
    for (const auto& e : t->events) beats.push_back(frame_of(e.time, fps));
    const std::string node = str(op, "target", "");
    int snapped = 0, skipped = 0;
    for (auto& tr : clip->tracks) {
        if (!node.empty() && tr.node != node) continue;
        for (auto& k : tr.keys) {
            int nearest = beats.front();
            for (int b : beats)
                if (std::abs(b - k.frame) < std::abs(nearest - k.frame))
                    nearest = b;
            if (nearest == k.frame) continue;
            if (std::abs(nearest - k.frame) <= max_snap) {
                k.frame = nearest;
                ++snapped;
            } else ++skipped;
        }
    }
    clip->sort_keys();
    BeatMeasure after;
    if (!measure_beats(s, op, after, ctx, err)) return fail(err);
    return ok({{"snapped", snapped}, {"skipped_far", skipped},
               {"before", {{"mean_abs_error_frames", before.mean_abs_error},
                           {"on_beat_fraction", before.on_beat_fraction}}},
               {"after", {{"mean_abs_error_frames", after.mean_abs_error},
                          {"on_beat_fraction", after.on_beat_fraction}}}});
}
AudioResult expression_preset_apply_op(Scene& s, const json& op) {
    int ni = -1; Mesh* mesh = nullptr; std::string err;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return fail(err);
    if (mesh->positions.empty())
        return fail("target mesh has no positions");
    const std::string emotion = lower(str(op, "emotion", "joy"));
    const EmotionDef* def = nullptr;
    for (int e = 0; e < kEmotionCount; ++e)
        if (emotion == kEmotions[e].name) def = &kEmotions[e];
    if (!def) return fail("unknown emotion '" + emotion + "'");
    const double amount = num(op, "amount", 0.1);
    const double strength = num(op, "strength", 1.0);
    if (!ranged("strength", 0, 2, strength, err)) return fail(err);
    const bool paired = op.value("paired", true);
    json applied = json::object();
    for (int i = 0; i < kExprShapeCount; ++i) {
        const double v = def->v[i] * strength;
        if (paired) {
            for (const char* side : {"_L", "_R"}) {
                const int si = ensure_shape(
                    *mesh, std::string(kExprShapes[i]) + side,
                    kExprShapes[i], amount);
                mesh->shapes[static_cast<size_t>(si)].value =
                    static_cast<float>(v);
            }
        } else {
            const int si =
                ensure_shape(*mesh, kExprShapes[i], kExprShapes[i], amount);
            mesh->shapes[static_cast<size_t>(si)].value =
                static_cast<float>(v);
        }
        applied[kExprShapes[i]] = v;
    }
    return ok({{"target", s.nodes[static_cast<size_t>(ni)].name},
               {"emotion", emotion}, {"applied", applied},
               {"shape_keys", static_cast<int>(mesh->shapes.size())}});
}
AudioResult expression_symmetry_repair_op(Scene& s, const json& op) {
    int ni = -1; Mesh* mesh = nullptr; std::string err;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return fail(err);
    const std::string node = s.nodes[static_cast<size_t>(ni)].name;
    auto before = measure_asymmetry(expression_values(s, op, *mesh, node));
    if (before.pairs == 0)
        return fail("no _L/_R shape-key pairs on target");
    const double amount = num(op, "amount", 1.0);
    if (!ranged("amount", 0, 1, amount, err)) return fail(err);
    int fixed = 0;
    for (auto& sh : mesh->shapes) {
        const std::string n = lower(sh.name);
        std::string base;
        bool is_left = false;
        if (n.size() > 2 && n.compare(n.size() - 2, 2, "_l") == 0) {
            base = n.substr(0, n.size() - 2); is_left = true;
        } else continue;
        for (auto& other : mesh->shapes)
            if (lower(other.name) == base + "_r") {
                const double avg = (sh.value + other.value) / 2;
                sh.value = static_cast<float>(
                    sh.value + (avg - sh.value) * amount);
                other.value = static_cast<float>(
                    other.value + (avg - other.value) * amount);
                ++fixed;
            }
        (void)is_left;
    }
    auto after = measure_asymmetry(expression_values(s, op, *mesh, node));
    return ok({{"target", node}, {"pairs_fixed", fixed},
               {"before_mean_asymmetry", before.mean_asymmetry},
               {"after_mean_asymmetry", after.mean_asymmetry}});
}
AudioResult expression_blend_repair_op(Scene& s, const json& op) {
    int ni = -1; Mesh* mesh = nullptr; std::string err;
    if (!resolve_mesh_node(s, op, ni, mesh, err)) return fail(err);
    const std::string node = s.nodes[static_cast<size_t>(ni)].name;
    auto vals = expression_values(s, op, *mesh, node);
    json named = json::array();
    const double before = conflict_score(vals, &named);
    int adjusted = 0;
    for (const auto& [a, b] : kConflicts) {
        const double va = expr_get(vals, kExprShapes[a]);
        const double vb = expr_get(vals, kExprShapes[b]);
        if (std::min(va, vb) <= 0.05) continue;
        // Keep the stronger, scale the weaker down to the cap.
        const std::string weaker =
            va < vb ? kExprShapes[a] : kExprShapes[b];
        const double cap = num(op, "max_conflict", 0.1);
        for (auto& sh : mesh->shapes) {
            const std::string n = lower(sh.name);
            if (n == weaker || n == weaker + "_l" || n == weaker + "_r") {
                if (sh.value > cap) {
                    sh.value = static_cast<float>(cap);
                    ++adjusted;
                }
            }
        }
    }
    // Clamp every expression value into [0,1] (declared range).
    for (auto& sh : mesh->shapes)
        sh.value = static_cast<float>(clampd(sh.value, 0, 1));
    vals = expression_values(s, op, *mesh, node);
    return ok({{"target", node}, {"adjusted", adjusted},
               {"before_conflict", before},
               {"after_conflict", conflict_score(vals, nullptr)}});
}
AudioResult envelope_drive_bake_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "envelope", err);
    if (!t) return fail(err);
    if (t->samples.empty())
        return fail("envelope track '" + t->name + "' has no samples");
    Clip* clip = resolve_clip_mut(s, op, err);
    if (!clip) return fail(err);
    const std::string node = str(op, "target", "");
    if (node.empty() || s.find_node(node) < 0)
        return fail("target node '" + node + "' not found");
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    const double scale = num(op, "scale", 0.5);
    const double base_v = num(op, "base", 0.0);
    const int axis = static_cast<int>(num(op, "axis", 1));
    const int every = std::max(1, static_cast<int>(num(op, "every_frames", 2)));
    if (axis < 0 || axis > 2) return fail("axis must be 0, 1 or 2");
    Track* tr = clip->track_for(node, Channel::Location);
    if (!tr) {
        clip->tracks.push_back(Track{node, Channel::Location, {}});
        tr = &clip->tracks.back();
    }
    if (op.value("replace", true)) tr->keys.clear();
    const Vec3 node_base =
        s.nodes[static_cast<size_t>(s.find_node(node))].translation;
    const int frames = static_cast<int>(t->samples.size() *
                                        t->sample_interval * fps);
    int added = 0;
    for (int f = 1; f <= std::max(1, frames); f += every) {
        const double time = (f - 1) / fps;
        const size_t idx = std::min(
            t->samples.size() - 1,
            static_cast<size_t>(time / t->sample_interval));
        Keyframe k;
        k.frame = f;
        k.interp = Interp::Linear;
        k.value = node_base;
        const double v = base_v + scale * t->samples[idx];
        if (axis == 0) k.value.x = static_cast<float>(v);
        if (axis == 1) k.value.y = static_cast<float>(v);
        if (axis == 2) k.value.z = static_cast<float>(v);
        tr->keys.push_back(k);
        ++added;
    }
    clip->sort_keys();
    json corr_op = op;
    corr_op["clip"] = clip->name;
    AudioResult corr = envelope_correlation_report_op(s, corr_op);
    return ok({{"track", t->name}, {"clip", clip->name}, {"target", node},
               {"keys_added", added},
               {"correlation", corr.ok ? corr.data["correlation"]
                                        : json(nullptr)}});
}
AudioResult performance_retime_op(Scene& s, const json& op) {
    std::string err;
    Clip* clip = resolve_clip_mut(s, op, err);
    if (!clip) return fail(err);
    const int shift = static_cast<int>(num(op, "shift_frames", 0));
    const double scale = num(op, "scale", 1.0);
    if (!ranged("scale", 0.05, 20, scale, err)) return fail(err);
    if (shift == 0 && scale == 1.0)
        return fail("nothing to retime (shift_frames and scale unchanged)");
    const int anchor = clip->start();
    int moved = 0;
    for (auto& tr : clip->tracks)
        for (auto& k : tr.keys) {
            k.frame = std::max(
                1, anchor + static_cast<int>(std::llround(
                                (k.frame - anchor) * scale)) + shift);
            ++moved;
        }
    clip->sort_keys();
    return ok({{"clip", clip->name}, {"keys_moved", moved},
               {"shift_frames", shift}, {"scale", scale},
               {"start", clip->start()}, {"end", clip->end()}});
}
AudioResult reaction_add_op(Scene& s, const json& op) {
    std::string err;
    const AudioTrack* t = find_track(s, op, "dialogue", err);
    if (!t) return fail(err);
    Clip* clip = resolve_clip_mut(s, op, err);
    if (!clip) return fail(err);
    const std::string node = str(op, "target", "");
    if (node.empty() || s.find_node(node) < 0)
        return fail("target node '" + node + "' not found");
    const double fps = num(op, "fps", clip->fps > 0 ? clip->fps : t->fps);
    const int latency = static_cast<int>(num(op, "latency_frames", 6));
    const double amount = num(op, "amount", 0.15);
    Track* tr = clip->track_for(node, Channel::Location);
    if (!tr) {
        clip->tracks.push_back(Track{node, Channel::Location, {}});
        tr = &clip->tracks.back();
    }
    const Vec3 base =
        s.nodes[static_cast<size_t>(s.find_node(node))].translation;
    int added = 0;
    for (const auto& e : t->events) {
        const int f = frame_of(e.time + e.duration, fps) + latency;
        bool exists = false;
        for (const auto& k : tr->keys) if (k.frame == f) exists = true;
        if (exists) continue;
        Keyframe k;
        k.frame = f;
        k.interp = Interp::Linear;
        k.value = base;
        k.value.y += static_cast<float>(amount);
        tr->keys.push_back(k);
        // Settle key 6 frames later back to base (a reaction arc).
        Keyframe settle = k;
        settle.frame = f + 6;
        settle.value = base;
        bool settle_exists = false;
        for (const auto& ek : tr->keys)
            if (ek.frame == settle.frame) settle_exists = true;
        if (!settle_exists) tr->keys.push_back(settle);
        ++added;
    }
    clip->sort_keys();
    return ok({{"track", t->name}, {"clip", clip->name}, {"target", node},
               {"reactions_added", added}, {"latency_frames", latency}});
}
AudioResult performance_repair_pass_op(Scene& s, const json& op) {
    int passed_before = 0, total_before = 0;
    json before = audit_sections(s, op, passed_before, total_before);
    json actions = json::array(), refusals = json::array();
    auto attempt = [&](const char* name, AudioResult r) {
        if (r.ok) actions.push_back({{"op", name}, {"data", r.data}});
        else refusals.push_back({{"op", name}, {"reason", r.message}});
    };
    attempt("lip_sync_repair", lip_sync_repair_op(s, op));
    attempt("beat_snap_repair", beat_snap_repair_op(s, op));
    attempt("expression_symmetry_repair",
            expression_symmetry_repair_op(s, op));
    attempt("expression_blend_repair", expression_blend_repair_op(s, op));
    int passed_after = 0, total_after = 0;
    json after = audit_sections(s, op, passed_after, total_after);
    return ok({{"actions", actions}, {"refusals", refusals},
               {"before", {{"sections", before},
                           {"passed", passed_before},
                           {"total", total_before}}},
               {"after", {{"sections", after},
                          {"passed", passed_after},
                          {"total", total_after}}}});
}

}  // namespace kiln
