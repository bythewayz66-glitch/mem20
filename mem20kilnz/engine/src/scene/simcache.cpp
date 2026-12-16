#include "simcache.hpp"

#include "cloth.hpp"
#include "destruction.hpp"
#include "scene.hpp"
#include "water.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

SimCacheResult fail(const std::string& m) {
    SimCacheResult r;
    r.ok = false;
    r.message = m;
    return r;
}
SimCacheResult ok(json data, const std::string& m = "") {
    SimCacheResult r;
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

constexpr double kG = 9.81;              // stated
constexpr size_t kMaxValuesPerFrame = 200000;
constexpr int kMaxFrames = 240;

// FNV-1a 64 over quantized doubles (1e-6 grid) — deterministic
// across hosts for identical solver state.
uint64_t fnv_mix(uint64_t h, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        h ^= (v >> (8 * i)) & 0xffULL;
        h *= 1099511628211ULL;
    }
    return h;
}
uint64_t fnv_double(uint64_t h, double d) {
    if (!std::isfinite(d)) return fnv_mix(h, 0x7ff8ULL);
    int64_t q = static_cast<int64_t>(std::llround(d * 1e6));
    uint64_t bits;
    std::memcpy(&bits, &q, 8);
    return fnv_mix(h, bits);
}
uint64_t fnv_str(uint64_t h, const std::string& s) {
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}
constexpr uint64_t kFnvSeed = 1469598103934665603ULL;

uint64_t frame_hash(uint64_t prev, const SimCacheFrame& f) {
    uint64_t h = fnv_mix(kFnvSeed, prev);
    h = fnv_double(h, f.t);
    h = fnv_mix(h, static_cast<uint64_t>(f.values.size()));
    for (double v : f.values) h = fnv_double(h, v);
    return h;
}

const DestructionBody* find_destruction(const Scene& s, const std::string& n) {
    for (const auto& b : s.destruction_bodies)
        if (b.name == n) return &b;
    return nullptr;
}
const WaterBody* find_water(const Scene& s, const std::string& n) {
    for (const auto& b : s.water_bodies)
        if (b.name == n) return &b;
    return nullptr;
}
const ClothBody* find_cloth(const Scene& s, const std::string& n) {
    for (const auto& b : s.cloth_bodies)
        if (b.name == n) return &b;
    return nullptr;
}
const SimCache* find_cache(const Scene& s, const std::string& n) {
    for (const auto& c : s.sim_caches)
        if (c.name == n) return &c;
    return nullptr;
}
SimCache* find_cache_mut(Scene& s, const std::string& n) {
    for (auto& c : s.sim_caches)
        if (c.name == n) return &c;
    return nullptr;
}

// Capture current solver state for kind/source into a frame.
// Returns "" on success, else a named refusal.
std::string capture(const Scene& s, const std::string& kind,
                    const std::string& source, SimCacheFrame& f) {
    f.values.clear();
    f.energy = 0;
    f.has_momentum = false;
    f.momentum[0] = f.momentum[1] = f.momentum[2] = 0;
    if (kind == "debris") {
        const DestructionBody* b = find_destruction(s, source);
        if (!b) return "unknown destruction body '" + source + "'";
        if (b->debris.empty())
            return "destruction body '" + source + "' has no debris to cache";
        for (const auto& p : b->debris) {
            // Piece position is its recorded centre (rest): shard
            // geometry lives in world coords with node translation
            // zero until settle applies the delta.
            if (s.find_node(p.node) < 0)
                return "debris node '" + p.node + "' missing from scene";
            Vec3 o = p.rest;
            f.values.push_back(o.x);
            f.values.push_back(o.y);
            f.values.push_back(o.z);
            double mass = b->density * p.volume;
            double v2 = static_cast<double>(p.velocity.x) * p.velocity.x +
                        static_cast<double>(p.velocity.y) * p.velocity.y +
                        static_cast<double>(p.velocity.z) * p.velocity.z;
            if (!p.settled) f.energy += 0.5 * mass * v2;
            f.energy += mass * kG * o.y;
            if (!p.settled) {
                f.momentum[0] += mass * p.velocity.x;
                f.momentum[1] += mass * p.velocity.y;
                f.momentum[2] += mass * p.velocity.z;
            }
        }
        f.has_momentum = true;
        return "";
    }
    if (kind == "water") {
        const WaterBody* b = find_water(s, source);
        if (!b) return "unknown water body '" + source + "'";
        if (b->sim_h.empty())
            return "water body '" + source +
                   "' sim not started (step or splash first)";
        if (b->sim_h.size() > kMaxValuesPerFrame)
            return "water grid " + std::to_string(b->sim_h.size()) +
                   " cells exceeds cache frame cap " +
                   std::to_string(kMaxValuesPerFrame);
        f.values = b->sim_h;
        double e = 0;
        for (size_t i = 0; i < b->sim_h.size(); ++i) {
            double v = i < b->sim_v.size() ? b->sim_v[i] : 0;
            e += 0.5 * v * v + 0.5 * kG * b->sim_h[i] * b->sim_h[i];
        }
        f.energy = e;
        return "";
    }
    if (kind == "cloth") {
        const ClothBody* b = find_cloth(s, source);
        if (!b) return "unknown cloth body '" + source + "'";
        int ni = s.find_node(b->target);
        if (ni < 0) return "cloth target '" + b->target + "' missing";
        const Node& node = s.nodes[static_cast<size_t>(ni)];
        if (node.mesh < 0 ||
            node.mesh >= static_cast<int>(s.meshes.size()))
            return "cloth target '" + b->target + "' has no mesh";
        const Mesh& m = s.meshes[static_cast<size_t>(node.mesh)];
        if (m.positions.size() * 3 > kMaxValuesPerFrame)
            return "cloth vertex count exceeds cache frame cap";
        double e = 0;
        for (size_t i = 0; i < m.positions.size(); ++i) {
            Vec3 p = m.positions[i];
            f.values.push_back(p.x);
            f.values.push_back(p.y);
            f.values.push_back(p.z);
            if (i < b->rest_positions.size()) {
                Vec3 d = p - b->rest_positions[i];
                e += static_cast<double>(d.x) * d.x +
                     static_cast<double>(d.y) * d.y +
                     static_cast<double>(d.z) * d.z;
            }
        }
        f.energy = e;  // stated proxy: squared displacement sum
        return "";
    }
    return "unknown cache kind '" + kind + "' (debris|water|cloth)";
}

// Fingerprint of the source body state that a bake depended on.
// Any later change to these fields makes the cache stale, measured.
uint64_t source_fingerprint(const Scene& s, const std::string& kind,
                            const std::string& source, bool& found) {
    uint64_t h = fnv_str(kFnvSeed, kind + ":" + source);
    found = true;
    if (kind == "debris") {
        const DestructionBody* b = find_destruction(s, source);
        if (!b) { found = false; return 0; }
        h = fnv_double(h, b->integrity);
        h = fnv_double(h, b->density);
        h = fnv_mix(h, b->cells.size());
        h = fnv_mix(h, b->debris.size());
        for (const auto& p : b->debris) {
            h = fnv_str(h, p.node);
            h = fnv_double(h, p.volume);
            h = fnv_mix(h, p.settled ? 1 : 0);
            Vec3 o = p.rest;
            h = fnv_double(h, o.x);
            h = fnv_double(h, o.y);
            h = fnv_double(h, o.z);
        }
        return h;
    }
    if (kind == "water") {
        const WaterBody* b = find_water(s, source);
        if (!b) { found = false; return 0; }
        h = fnv_double(h, b->level);
        h = fnv_double(h, b->width);
        h = fnv_double(h, b->depth);
        h = fnv_mix(h, static_cast<uint64_t>(b->sim_nx));
        h = fnv_mix(h, static_cast<uint64_t>(b->sim_nz));
        h = fnv_double(h, b->sim_damping);
        h = fnv_mix(h, static_cast<uint64_t>(b->sim_steps));
        for (double v : b->sim_h) h = fnv_double(h, v);
        return h;
    }
    if (kind == "cloth") {
        const ClothBody* b = find_cloth(s, source);
        if (!b) { found = false; return 0; }
        h = fnv_double(h, b->stiffness);
        h = fnv_double(h, b->damping);
        h = fnv_double(h, b->gravity);
        h = fnv_mix(h, b->rest_positions.size());
        int ni = s.find_node(b->target);
        if (ni >= 0) {
            const Node& node = s.nodes[static_cast<size_t>(ni)];
            if (node.mesh >= 0 &&
                node.mesh < static_cast<int>(s.meshes.size())) {
                const Mesh& m = s.meshes[static_cast<size_t>(node.mesh)];
                h = fnv_mix(h, m.positions.size());
                for (Vec3 p : m.positions) {
                    h = fnv_double(h, p.x);
                    h = fnv_double(h, p.y);
                    h = fnv_double(h, p.z);
                }
            }
        }
        return h;
    }
    found = false;
    return 0;
}

size_t cache_bytes(const SimCache& c) {
    size_t n = sizeof(SimCache) + c.name.size() + c.kind.size() +
               c.source.size() + c.solver.size();
    for (const auto& f : c.frames)
        n += sizeof(SimCacheFrame) + f.values.size() * sizeof(double);
    return n;
}

// Integrity scan: first bad frame index or -1; fills issue list.
int integrity_scan(const SimCache& c, json& issues) {
    issues = json::array();
    int first_bad = -1;
    uint64_t prev = 0;
    double prev_t = -1e300;
    size_t width = c.frames.empty() ? 0 : c.frames[0].values.size();
    for (size_t i = 0; i < c.frames.size(); ++i) {
        const SimCacheFrame& f = c.frames[i];
        auto note = [&](const std::string& what) {
            issues.push_back({{"frame", static_cast<int>(i)},
                              {"issue", what}});
            if (first_bad < 0) first_bad = static_cast<int>(i);
        };
        if (frame_hash(prev, f) != f.hash) note("hash_chain_mismatch");
        if (f.values.size() != width) note("frame_width_changed");
        if (!(f.t > prev_t) && i > 0) note("time_not_increasing");
        for (double v : f.values)
            if (!std::isfinite(v)) {
                note("non_finite_value");
                break;
            }
        prev = f.hash;
        prev_t = f.t;
    }
    if (c.frames.empty())
        issues.push_back({{"frame", -1}, {"issue", "empty_cache"}});
    return first_bad;
}

json cache_summary(const Scene& s, const SimCache& c) {
    json issues;
    int bad = integrity_scan(c, issues);
    bool found = false;
    uint64_t now = source_fingerprint(s, c.kind, c.source, found);
    return {{"name", c.name},
            {"kind", c.kind},
            {"source", c.source},
            {"solver", c.solver},
            {"frames", static_cast<int>(c.frames.size())},
            {"dt", c.dt},
            {"bytes", static_cast<int64_t>(cache_bytes(c))},
            {"integrity_ok", bad < 0 && !c.frames.empty()},
            {"source_present", found},
            {"stale", !found || now != c.source_fingerprint}};
}

const SimCache* resolve_cache(const Scene& s, const json& op,
                              const char* opn, std::string& err,
                              const char* field = "cache") {
    std::string name = str(op, field);
    if (name.empty() && std::string(field) == "cache") name = str(op, "name");
    if (name.empty()) {
        if (s.sim_caches.size() == 1) return &s.sim_caches[0];
        err = std::string(opn) + ": cache name required (" +
              std::to_string(s.sim_caches.size()) + " caches)";
        return nullptr;
    }
    const SimCache* c = find_cache(s, name);
    if (!c) err = std::string(opn) + ": unknown cache '" + name + "'";
    return c;
}

}  // namespace

nlohmann::json sim_caches_to_json(const std::vector<SimCache>& caches) {
    json arr = json::array();
    for (const auto& c : caches) {
        json frames = json::array();
        for (const auto& f : c.frames) {
            frames.push_back(
                {{"t", f.t},
                 {"hash", std::to_string(f.hash)},
                 {"energy", f.energy},
                 {"has_momentum", f.has_momentum},
                 {"momentum", {f.momentum[0], f.momentum[1], f.momentum[2]}},
                 {"values", f.values}});
        }
        arr.push_back({{"name", c.name},
                       {"kind", c.kind},
                       {"source", c.source},
                       {"solver", c.solver},
                       {"dt", c.dt},
                       {"source_fingerprint",
                        std::to_string(c.source_fingerprint)},
                       {"frames", frames}});
    }
    return arr;
}

void sim_caches_from_json(const nlohmann::json& j,
                          std::vector<SimCache>& caches) {
    caches.clear();
    if (!j.is_array()) return;
    for (const auto& e : j) {
        if (!e.is_object()) continue;
        SimCache c;
        c.name = e.value("name", "");
        c.kind = e.value("kind", "");
        c.source = e.value("source", "");
        c.solver = e.value("solver", "");
        c.dt = e.value("dt", 0.0);
        try {
            c.source_fingerprint = std::stoull(
                e.value("source_fingerprint", std::string("0")));
        } catch (...) {
            c.source_fingerprint = 0;
        }
        if (e.contains("frames") && e["frames"].is_array()) {
            for (const auto& fe : e["frames"]) {
                if (!fe.is_object()) continue;
                SimCacheFrame f;
                f.t = fe.value("t", 0.0);
                try {
                    f.hash = std::stoull(fe.value("hash", std::string("0")));
                } catch (...) {
                    f.hash = 0;
                }
                f.energy = fe.value("energy", 0.0);
                f.has_momentum = fe.value("has_momentum", false);
                if (fe.contains("momentum") && fe["momentum"].is_array() &&
                    fe["momentum"].size() == 3)
                    for (int i = 0; i < 3; ++i)
                        f.momentum[i] = fe["momentum"][i].get<double>();
                if (fe.contains("values") && fe["values"].is_array())
                    for (const auto& v : fe["values"])
                        if (v.is_number()) f.values.push_back(v.get<double>());
                c.frames.push_back(std::move(f));
            }
        }
        if (!c.name.empty()) caches.push_back(std::move(c));
    }
}

SimCacheResult sim_cache_list_op(const Scene& s, const nlohmann::json& op) {
    (void)op;
    json arr = json::array();
    for (const auto& c : s.sim_caches) arr.push_back(cache_summary(s, c));
    return ok({{"caches", arr},
               {"count", static_cast<int>(s.sim_caches.size())}});
}

SimCacheResult sim_cache_inspect_op(const Scene& s, const nlohmann::json& op) {
    std::string err;
    const SimCache* c = resolve_cache(s, op, "sim_cache_inspect", err);
    if (!c) return fail(err);
    json d = cache_summary(s, *c);
    d["values_per_frame"] =
        c->frames.empty() ? 0 : static_cast<int>(c->frames[0].values.size());
    d["t_first"] = c->frames.empty() ? 0.0 : c->frames.front().t;
    d["t_last"] = c->frames.empty() ? 0.0 : c->frames.back().t;
    d["energy_first"] = c->frames.empty() ? 0.0 : c->frames.front().energy;
    d["energy_last"] = c->frames.empty() ? 0.0 : c->frames.back().energy;
    d["model"] =
        "hash-chained flattened solver state, quantized 1e-6; "
        "staleness measured against live source fingerprint";
    return ok(d);
}

SimCacheResult sim_cache_integrity_report_op(const Scene& s,
                                             const nlohmann::json& op) {
    std::string err;
    const SimCache* c =
        resolve_cache(s, op, "sim_cache_integrity_report", err);
    if (!c) return fail(err);
    json issues;
    int bad = integrity_scan(*c, issues);
    return ok({{"cache", c->name},
               {"frames", static_cast<int>(c->frames.size())},
               {"integrity_ok", bad < 0 && !c->frames.empty()},
               {"first_bad_frame", bad},
               {"issues", issues}});
}

SimCacheResult sim_cache_staleness_report_op(const Scene& s,
                                             const nlohmann::json& op) {
    std::string err;
    const SimCache* c =
        resolve_cache(s, op, "sim_cache_staleness_report", err);
    if (!c) return fail(err);
    bool found = false;
    uint64_t now = source_fingerprint(s, c->kind, c->source, found);
    json d = {{"cache", c->name},
              {"kind", c->kind},
              {"source", c->source},
              {"source_present", found},
              {"stale", !found || now != c->source_fingerprint}};
    if (!found)
        d["reason"] = "source body no longer exists";
    else if (now != c->source_fingerprint)
        d["reason"] =
            "source state changed since bake (fingerprint mismatch)";
    else
        d["reason"] = "source fingerprint matches bake";
    return ok(d);
}

SimCacheResult sim_cache_frame_report_op(const Scene& s,
                                         const nlohmann::json& op) {
    std::string err;
    const SimCache* c = resolve_cache(s, op, "sim_cache_frame_report", err);
    if (!c) return fail(err);
    int idx = static_cast<int>(num(op, "frame", -1));
    if (idx < 0) idx = static_cast<int>(c->frames.size()) - 1;
    if (idx < 0 || idx >= static_cast<int>(c->frames.size()))
        return fail("sim_cache_frame_report: frame " + std::to_string(idx) +
                    " out of range (0.." +
                    std::to_string(static_cast<int>(c->frames.size()) - 1) +
                    ")");
    const SimCacheFrame& f = c->frames[static_cast<size_t>(idx)];
    double mn = 0, mx = 0, sum = 0;
    for (size_t i = 0; i < f.values.size(); ++i) {
        if (i == 0 || f.values[i] < mn) mn = f.values[i];
        if (i == 0 || f.values[i] > mx) mx = f.values[i];
        sum += f.values[i];
    }
    json d = {{"cache", c->name},
              {"frame", idx},
              {"t", f.t},
              {"values", static_cast<int>(f.values.size())},
              {"min", mn},
              {"max", mx},
              {"mean", f.values.empty()
                           ? 0.0
                           : sum / static_cast<double>(f.values.size())},
              {"energy", f.energy}};
    if (f.has_momentum)
        d["momentum"] = {f.momentum[0], f.momentum[1], f.momentum[2]};
    else
        d["momentum"] = nullptr;
    if (idx > 0) {
        const SimCacheFrame& p = c->frames[static_cast<size_t>(idx - 1)];
        double maxd = 0, sumsq = 0;
        size_t n = std::min(f.values.size(), p.values.size());
        for (size_t i = 0; i < n; ++i) {
            double dd = std::fabs(f.values[i] - p.values[i]);
            maxd = std::max(maxd, dd);
            sumsq += dd * dd;
        }
        d["delta_vs_prev"] = {
            {"max_abs", maxd},
            {"rms", n ? std::sqrt(sumsq / static_cast<double>(n)) : 0.0},
            {"energy_delta", f.energy - p.energy}};
    }
    return ok(d);
}

SimCacheResult sim_cache_compare_op(const Scene& s, const nlohmann::json& op) {
    std::string err;
    const SimCache* a = resolve_cache(s, op, "sim_cache_compare", err);
    if (!a) return fail(err);
    const SimCache* b = resolve_cache(s, op, "sim_cache_compare", err, "other");
    if (!b) return fail(err);
    double tol = num(op, "tolerance", 1e-6);
    if (!(tol > 0) || tol > 1.0)
        return fail("sim_cache_compare: tolerance must be in (0, 1]");
    size_t n = std::min(a->frames.size(), b->frames.size());
    int first_div = -1;
    double worst_rms = 0, worst_max = 0;
    for (size_t i = 0; i < n; ++i) {
        const auto& fa = a->frames[i];
        const auto& fb = b->frames[i];
        size_t m = std::min(fa.values.size(), fb.values.size());
        double sumsq = 0, maxd = 0;
        for (size_t k = 0; k < m; ++k) {
            double dd = std::fabs(fa.values[k] - fb.values[k]);
            maxd = std::max(maxd, dd);
            sumsq += dd * dd;
        }
        double rms = m ? std::sqrt(sumsq / static_cast<double>(m)) : 0;
        worst_rms = std::max(worst_rms, rms);
        worst_max = std::max(worst_max, maxd);
        if (first_div < 0 &&
            (rms > tol || fa.values.size() != fb.values.size()))
            first_div = static_cast<int>(i);
    }
    return ok({{"cache", a->name},
               {"other", b->name},
               {"frames_compared", static_cast<int>(n)},
               {"frame_count_a", static_cast<int>(a->frames.size())},
               {"frame_count_b", static_cast<int>(b->frames.size())},
               {"identical", first_div < 0 &&
                                 a->frames.size() == b->frames.size()},
               {"first_divergent_frame", first_div},
               {"worst_rms", worst_rms},
               {"worst_max_abs", worst_max},
               {"tolerance", tol}});
}

SimCacheResult sim_cache_replay_verify_op(const Scene& s,
                                          const nlohmann::json& op) {
    std::string err;
    const SimCache* c =
        resolve_cache(s, op, "sim_cache_replay_verify", err);
    if (!c) return fail(err);
    json issues;
    int bad = integrity_scan(*c, issues);
    bool found = false;
    uint64_t now = source_fingerprint(s, c->kind, c->source, found);
    // Re-capture live solver state and diff against the last frame:
    // a cache that still describes its solver replays clean.
    double drift_rms = -1, drift_max = -1;
    std::string capture_err;
    if (!c->frames.empty()) {
        SimCacheFrame live;
        capture_err = capture(s, c->kind, c->source, live);
        if (capture_err.empty()) {
            const auto& last = c->frames.back();
            size_t m = std::min(live.values.size(), last.values.size());
            double sumsq = 0, maxd = 0;
            for (size_t i = 0; i < m; ++i) {
                double dd = std::fabs(live.values[i] - last.values[i]);
                maxd = std::max(maxd, dd);
                sumsq += dd * dd;
            }
            drift_rms = m ? std::sqrt(sumsq / static_cast<double>(m)) : 0;
            drift_max = maxd;
        }
    }
    bool verified = bad < 0 && found && now == c->source_fingerprint &&
                    drift_max >= 0 && drift_max <= 1e-6;
    json d = {{"cache", c->name},
              {"verified", verified},
              {"integrity_ok", bad < 0 && !c->frames.empty()},
              {"source_present", found},
              {"stale", !found || now != c->source_fingerprint},
              {"live_drift_rms", drift_rms},
              {"live_drift_max", drift_max},
              {"model",
               "chain re-hash + source fingerprint + live re-capture "
               "diff vs last frame; does not re-run the solver"}};
    if (!capture_err.empty()) d["capture_error"] = capture_err;
    return ok(d);
}

namespace {

json solver_issues(const Scene& s) {
    json issues = json::array();
    for (const auto& b : s.destruction_bodies) {
        int unsettled = 0;
        for (const auto& p : b.debris)
            if (!p.settled) ++unsettled;
        if (unsettled > 0)
            issues.push_back({{"solver", "debris"},
                              {"body", b.name},
                              {"issue", "unsettled_debris"},
                              {"count", unsettled}});
        if (!b.debris.empty()) {
            json q = {{"body", b.name}};
            DestructionResult r = debris_contact_report_op(
                const_cast<Scene&>(s), q);
            if (r.ok && r.data.value("max_penetration", 0.0) > 1e-3)
                issues.push_back(
                    {{"solver", "debris"},
                     {"body", b.name},
                     {"issue", "debris_interpenetration"},
                     {"max_penetration",
                      r.data.value("max_penetration", 0.0)}});
        }
        if (!(b.density > 0))
            issues.push_back({{"solver", "debris"},
                              {"body", b.name},
                              {"issue", "non_positive_density"}});
    }
    for (const auto& b : s.water_bodies) {
        if (!b.sim_h.empty()) {
            double sum = 0;
            for (double v : b.sim_h) sum += v;
            double drift = std::fabs(sum - b.sim_ref_sum);
            if (drift > 1e-6 * std::max(1.0, std::fabs(b.sim_ref_sum)))
                issues.push_back({{"solver", "water"},
                                  {"body", b.name},
                                  {"issue", "volume_drift"},
                                  {"drift", drift}});
            bool nan = false;
            for (double v : b.sim_h)
                if (!std::isfinite(v)) nan = true;
            if (nan)
                issues.push_back({{"solver", "water"},
                                  {"body", b.name},
                                  {"issue", "non_finite_height"}});
        }
    }
    for (const auto& b : s.cloth_bodies) {
        if (b.has_drape && !b.drape_converged)
            issues.push_back({{"solver", "cloth"},
                              {"body", b.name},
                              {"issue", "drape_not_converged"},
                              {"residual", b.drape_residual}});
        int ni = s.find_node(b.target);
        if (ni < 0)
            issues.push_back({{"solver", "cloth"},
                              {"body", b.name},
                              {"issue", "target_missing"}});
    }
    return issues;
}

}  // namespace

SimCacheResult solver_state_audit_op(const Scene& s,
                                     const nlohmann::json& op) {
    (void)op;
    json issues = solver_issues(s);
    return ok({{"destruction_bodies",
                static_cast<int>(s.destruction_bodies.size())},
               {"water_bodies", static_cast<int>(s.water_bodies.size())},
               {"cloth_bodies", static_cast<int>(s.cloth_bodies.size())},
               {"issue_count", static_cast<int>(issues.size())},
               {"issues", issues},
               {"healthy", issues.empty()}});
}

SimCacheResult mass_property_report_op(const Scene& s,
                                       const nlohmann::json& op) {
    std::string target = str(op, "target");
    if (target.empty()) target = str(op, "name");
    double density = num(op, "density", -1);
    // A destruction body name resolves to its target + declared density.
    if (const DestructionBody* b = find_destruction(s, target)) {
        if (density < 0) density = b->density;
        target = b->target;
    }
    if (target.empty())
        return fail("mass_property_report: target node or destruction "
                    "body required");
    int ni = s.find_node(target);
    if (ni < 0)
        return fail("mass_property_report: unknown node '" + target + "'");
    const Node& node = s.nodes[static_cast<size_t>(ni)];
    if (node.mesh < 0 || node.mesh >= static_cast<int>(s.meshes.size()))
        return fail("mass_property_report: node '" + target +
                    "' has no mesh");
    if (density < 0) density = 1000.0;  // stated default, water
    if (!(density > 0) || density > 30000)
        return fail("mass_property_report: density must be in (0, 30000]");
    const Mesh& m = s.meshes[static_cast<size_t>(node.mesh)];
    // World-space tetra decomposition from the origin: signed
    // volume and centroid measured from the real mesh.
    Mat4 w = s.world_matrix(ni);
    auto xform = [&](Vec3 p) {
        return Vec3{
            static_cast<float>(w.at(0, 0) * p.x + w.at(0, 1) * p.y +
                               w.at(0, 2) * p.z + w.at(0, 3)),
            static_cast<float>(w.at(1, 0) * p.x + w.at(1, 1) * p.y +
                               w.at(1, 2) * p.z + w.at(1, 3)),
            static_cast<float>(w.at(2, 0) * p.x + w.at(2, 1) * p.y +
                               w.at(2, 2) * p.z + w.at(2, 3))};
    };
    double vol6 = 0;
    double cx = 0, cy = 0, cz = 0;
    Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (Vec3 p0 : m.positions) {
        Vec3 p = xform(p0);
        mn.x = std::min(mn.x, p.x); mn.y = std::min(mn.y, p.y);
        mn.z = std::min(mn.z, p.z);
        mx.x = std::max(mx.x, p.x); mx.y = std::max(mx.y, p.y);
        mx.z = std::max(mx.z, p.z);
    }
    for (const auto& f : m.faces) {
        if (f.v.size() < 3) continue;
        Vec3 a = xform(m.positions[f.v[0]]);
        for (size_t i = 1; i + 1 < f.v.size(); ++i) {
            Vec3 b = xform(m.positions[f.v[i]]);
            Vec3 c = xform(m.positions[f.v[i + 1]]);
            double det =
                static_cast<double>(a.x) *
                    (static_cast<double>(b.y) * c.z -
                     static_cast<double>(b.z) * c.y) -
                static_cast<double>(a.y) *
                    (static_cast<double>(b.x) * c.z -
                     static_cast<double>(b.z) * c.x) +
                static_cast<double>(a.z) *
                    (static_cast<double>(b.x) * c.y -
                     static_cast<double>(b.y) * c.x);
            vol6 += det;
            cx += det * (a.x + b.x + c.x);
            cy += det * (a.y + b.y + c.y);
            cz += det * (a.z + b.z + c.z);
        }
    }
    double volume = vol6 / 6.0;
    MeshStats stats = mesh_stats(m);
    json d = {{"target", target},
              {"density", density},
              {"signed_volume", volume},
              {"volume", std::fabs(volume)},
              {"mass", density * std::fabs(volume)},
              {"watertight", stats.watertight()},
              {"bounds_min", {mn.x, mn.y, mn.z}},
              {"bounds_max", {mx.x, mx.y, mx.z}},
              {"model",
               "volume/centroid measured by tetra decomposition of "
               "the world mesh; density declared (default 1000 "
               "stated); inertia solid-box formula on measured "
               "bounds, stated approximation"}};
    if (std::fabs(vol6) > 1e-12)
        d["centroid"] = {cx / (4 * vol6), cy / (4 * vol6),
                         cz / (4 * vol6)};
    else
        d["centroid"] = nullptr;
    double mass = density * std::fabs(volume);
    double dx = mx.x - mn.x, dy = mx.y - mn.y, dz = mx.z - mn.z;
    d["inertia_box"] = {mass * (dy * dy + dz * dz) / 12.0,
                        mass * (dx * dx + dz * dz) / 12.0,
                        mass * (dx * dx + dy * dy) / 12.0};
    if (!stats.watertight())
        d["warning"] =
            "mesh not watertight: signed volume is not a true "
            "enclosed volume";
    return ok(d);
}

SimCacheResult momentum_energy_report_op(const Scene& s,
                                         const nlohmann::json& op) {
    std::string name = str(op, "body");
    if (name.empty()) name = str(op, "name");
    const DestructionBody* b = nullptr;
    if (name.empty() && s.destruction_bodies.size() == 1)
        b = &s.destruction_bodies[0];
    else
        b = find_destruction(s, name);
    if (!b)
        return fail("momentum_energy_report: unknown destruction body '" +
                    name + "'");
    double ke = 0, pe = 0, mass_total = 0;
    double mom[3] = {0, 0, 0};
    int settled = 0;
    for (const auto& p : b->debris) {
        double mass = b->density * p.volume;
        mass_total += mass;
        pe += mass * kG * p.rest.y;
        if (p.settled) {
            ++settled;
            continue;
        }
        double v2 = static_cast<double>(p.velocity.x) * p.velocity.x +
                    static_cast<double>(p.velocity.y) * p.velocity.y +
                    static_cast<double>(p.velocity.z) * p.velocity.z;
        ke += 0.5 * mass * v2;
        mom[0] += mass * p.velocity.x;
        mom[1] += mass * p.velocity.y;
        mom[2] += mass * p.velocity.z;
    }
    return ok({{"body", b->name},
               {"pieces", static_cast<int>(b->debris.size())},
               {"settled_pieces", settled},
               {"total_mass", mass_total},
               {"kinetic_energy", ke},
               {"potential_energy", pe},
               {"total_energy", ke + pe},
               {"momentum", {mom[0], mom[1], mom[2]}},
               {"model",
                "mass = declared density x measured piece volume; "
                "settled pieces carry PE only, named in count; "
                "g=9.81 stated"}});
}

SimCacheResult sim_budget_report_op(const Scene& s,
                                    const nlohmann::json& op) {
    double budget = num(op, "budget_bytes", 64.0 * 1024 * 1024);
    if (!(budget > 0))
        return fail("sim_budget_report: budget_bytes must be positive");
    size_t total = 0;
    std::map<std::string, size_t> by_kind;
    std::string largest;
    size_t largest_bytes = 0;
    int frames = 0;
    for (const auto& c : s.sim_caches) {
        size_t b = cache_bytes(c);
        total += b;
        by_kind[c.kind] += b;
        frames += static_cast<int>(c.frames.size());
        if (b > largest_bytes) {
            largest_bytes = b;
            largest = c.name;
        }
    }
    json kinds = json::object();
    for (const auto& kv : by_kind)
        kinds[kv.first] = static_cast<int64_t>(kv.second);
    return ok({{"caches", static_cast<int>(s.sim_caches.size())},
               {"frames", frames},
               {"total_bytes", static_cast<int64_t>(total)},
               {"bytes_by_kind", kinds},
               {"largest_cache", largest},
               {"largest_bytes", static_cast<int64_t>(largest_bytes)},
               {"budget_bytes", budget},
               {"headroom_bytes",
                budget - static_cast<double>(total)},
               {"over_budget", static_cast<double>(total) > budget}});
}

namespace {

json physics_issues(const Scene& s) {
    json issues = solver_issues(s);
    for (const auto& c : s.sim_caches) {
        json ci;
        int bad = integrity_scan(c, ci);
        if (bad >= 0 || c.frames.empty())
            issues.push_back({{"solver", "cache"},
                              {"body", c.name},
                              {"issue", "cache_corrupt"},
                              {"first_bad_frame", bad}});
        bool found = false;
        uint64_t now = source_fingerprint(s, c.kind, c.source, found);
        if (!found)
            issues.push_back({{"solver", "cache"},
                              {"body", c.name},
                              {"issue", "cache_source_missing"}});
        else if (now != c.source_fingerprint)
            issues.push_back({{"solver", "cache"},
                              {"body", c.name},
                              {"issue", "cache_stale"}});
    }
    return issues;
}

}  // namespace

SimCacheResult physics_domain_audit_op(const Scene& s,
                                       const nlohmann::json& op) {
    (void)op;
    json issues = physics_issues(s);
    size_t total = 0;
    for (const auto& c : s.sim_caches) total += cache_bytes(c);
    return ok({{"caches", static_cast<int>(s.sim_caches.size())},
               {"cache_bytes", static_cast<int64_t>(total)},
               {"destruction_bodies",
                static_cast<int>(s.destruction_bodies.size())},
               {"water_bodies", static_cast<int>(s.water_bodies.size())},
               {"cloth_bodies", static_cast<int>(s.cloth_bodies.size())},
               {"issue_count", static_cast<int>(issues.size())},
               {"issues", issues},
               {"healthy", issues.empty()}});
}

namespace {

// Bake implementation shared by sim_cache_bake / repair rebake /
// domain repair. Replaces or creates cache `name`.
SimCacheResult bake_into(Scene& s, const std::string& kind,
                         const std::string& source,
                         const std::string& name, int frames_wanted,
                         double dt) {
    if (frames_wanted < 1 || frames_wanted > kMaxFrames)
        return fail("sim_cache_bake: frames must be in [1, " +
                    std::to_string(kMaxFrames) + "]");
    if (!(dt > 0) || dt > 10)
        return fail("sim_cache_bake: dt must be in (0, 10]");
    SimCache cache;
    cache.name = name;
    cache.kind = kind;
    cache.source = source;
    cache.dt = dt;
    std::string note;
    auto push_frame = [&](double t) -> std::string {
        SimCacheFrame f;
        f.t = t;
        std::string e = capture(s, kind, source, f);
        if (!e.empty()) return e;
        uint64_t prev = cache.frames.empty() ? 0 : cache.frames.back().hash;
        f.hash = frame_hash(prev, f);
        cache.frames.push_back(std::move(f));
        return "";
    };
    if (kind == "water") {
        cache.solver = "heightfield shallow-water (v7 slice 3)";
        std::string e = push_frame(0);
        if (!e.empty()) return fail("sim_cache_bake: " + e);
        for (int i = 1; i < frames_wanted; ++i) {
            json q = {{"body", source}, {"dt", dt}, {"steps", 1}};
            WaterResult r = water_sim_step_op(s, q);
            if (!r.ok)
                return fail("sim_cache_bake: water step failed: " +
                            r.message);
            e = push_frame(i * dt);
            if (!e.empty()) return fail("sim_cache_bake: " + e);
        }
        note = "stepped the live water sim; source advanced by bake";
    } else if (kind == "debris") {
        cache.solver = "debris settle + OBB contact PBD (v7 slice 4)";
        if (frames_wanted > 2)
            return fail(
                "sim_cache_bake: debris solver is one-shot settle; "
                "frames must be 1 (capture) or 2 (pre/post settle)");
        std::string e = push_frame(0);
        if (!e.empty()) return fail("sim_cache_bake: " + e);
        if (frames_wanted == 2) {
            json q = {{"body", source}};
            DestructionResult r = debris_settle_op(s, q);
            if (!r.ok)
                return fail("sim_cache_bake: debris settle failed: " +
                            r.message);
            e = push_frame(dt);
            if (!e.empty()) return fail("sim_cache_bake: " + e);
            note = "pre/post settle capture; solver is one-shot";
        } else {
            note = "single-state capture";
        }
    } else if (kind == "cloth") {
        cache.solver = "cloth drape (v5 slice 15)";
        if (frames_wanted > 2)
            return fail(
                "sim_cache_bake: cloth drape is one-shot; frames "
                "must be 1 (capture) or 2 (pre/post drape)");
        std::string e = push_frame(0);
        if (!e.empty()) return fail("sim_cache_bake: " + e);
        if (frames_wanted == 2) {
            json q = {{"body", source}};
            ClothResult r = cloth_drape_run_op(s, q);
            if (!r.ok)
                return fail("sim_cache_bake: cloth drape failed: " +
                            r.message);
            e = push_frame(dt);
            if (!e.empty()) return fail("sim_cache_bake: " + e);
            note = "pre/post drape capture; solver is one-shot";
        } else {
            note = "single-state capture";
        }
    } else {
        return fail("sim_cache_bake: unknown kind '" + kind +
                    "' (debris|water|cloth)");
    }
    bool found = false;
    cache.source_fingerprint = source_fingerprint(s, kind, source, found);
    if (!found) return fail("sim_cache_bake: source vanished during bake");
    bool replaced = false;
    if (SimCache* old = find_cache_mut(s, name)) {
        *old = cache;
        replaced = true;
    } else {
        s.sim_caches.push_back(cache);
    }
    const SimCache& stored = *find_cache(s, name);
    return ok({{"cache", name},
               {"kind", kind},
               {"source", source},
               {"frames", static_cast<int>(stored.frames.size())},
               {"values_per_frame",
                stored.frames.empty()
                    ? 0
                    : static_cast<int>(stored.frames[0].values.size())},
               {"bytes", static_cast<int64_t>(cache_bytes(stored))},
               {"replaced", replaced},
               {"energy_first", stored.frames.front().energy},
               {"energy_last", stored.frames.back().energy},
               {"note", note}});
}

}  // namespace

SimCacheResult sim_cache_bake_op(Scene& s, const nlohmann::json& op) {
    std::string kind = str(op, "kind");
    std::string source = str(op, "source");
    if (source.empty()) source = str(op, "body");
    std::string name = str(op, "name");
    if (name.empty()) name = str(op, "cache");
    if (kind.empty() || source.empty())
        return fail("sim_cache_bake: kind and source required");
    if (name.empty()) name = source + "_cache";
    int frames = static_cast<int>(num(op, "frames", 1));
    double dt = num(op, "dt", 1.0 / 30.0);
    return bake_into(s, kind, source, name, frames, dt);
}

SimCacheResult sim_cache_repair_op(Scene& s, const nlohmann::json& op) {
    std::string name = str(op, "cache");
    if (name.empty()) name = str(op, "name");
    SimCache* c = name.empty() && s.sim_caches.size() == 1
                      ? &s.sim_caches[0]
                      : find_cache_mut(s, name);
    if (!c)
        return fail("sim_cache_repair: unknown cache '" + name + "'");
    std::string mode = str(op, "mode", "auto");
    json issues;
    int bad = integrity_scan(*c, issues);
    bool found = false;
    uint64_t now = source_fingerprint(s, c->kind, c->source, found);
    bool stale = !found || now != c->source_fingerprint;
    json before = {{"frames", static_cast<int>(c->frames.size())},
                   {"first_bad_frame", bad},
                   {"stale", stale}};
    std::string action = "none";
    if (mode == "rebake" || (mode == "auto" && stale && found)) {
        int frames = std::max(1, static_cast<int>(c->frames.size()));
        if (c->kind != "water") frames = std::min(frames, 2);
        double dt = c->dt > 0 ? c->dt : 1.0 / 30.0;
        std::string kind = c->kind, source = c->source, cname = c->name;
        SimCacheResult r = bake_into(s, kind, source, cname, frames, dt);
        if (!r.ok) return r;
        action = "rebaked";
    } else if (mode == "truncate" || (mode == "auto" && bad >= 0)) {
        if (bad < 0)
            return fail("sim_cache_repair: cache '" + c->name +
                        "' integrity ok, nothing to truncate");
        c->frames.resize(static_cast<size_t>(bad));
        action = "truncated_at_first_bad_frame";
    } else if (mode != "auto") {
        return fail("sim_cache_repair: mode must be auto|truncate|rebake");
    }
    const SimCache& after_c = *find_cache(s, name.empty() ? c->name : name);
    json ai;
    int abad = integrity_scan(after_c, ai);
    bool afound = false;
    uint64_t anow =
        source_fingerprint(s, after_c.kind, after_c.source, afound);
    return ok({{"cache", after_c.name},
               {"action", action},
               {"before", before},
               {"after",
                {{"frames", static_cast<int>(after_c.frames.size())},
                 {"integrity_ok", abad < 0 && !after_c.frames.empty()},
                 {"stale", !afound || anow != after_c.source_fingerprint}}}});
}

SimCacheResult sim_cache_prune_op(Scene& s, const nlohmann::json& op) {
    double budget = num(op, "budget_bytes", -1);
    if (!(budget > 0))
        return fail("sim_cache_prune: budget_bytes required, positive");
    size_t total = 0;
    for (const auto& c : s.sim_caches) total += cache_bytes(c);
    size_t before = total;
    json evicted = json::array();
    // Evict oldest first (insertion order) until within budget.
    while (static_cast<double>(total) > budget && !s.sim_caches.empty()) {
        total -= cache_bytes(s.sim_caches.front());
        evicted.push_back(s.sim_caches.front().name);
        s.sim_caches.erase(s.sim_caches.begin());
    }
    return ok({{"budget_bytes", budget},
               {"bytes_before", static_cast<int64_t>(before)},
               {"bytes_after", static_cast<int64_t>(total)},
               {"evicted", evicted},
               {"remaining", static_cast<int>(s.sim_caches.size())}});
}

SimCacheResult physics_domain_repair_pass_op(Scene& s,
                                             const nlohmann::json& op) {
    (void)op;
    json before = physics_issues(s);
    json actions = json::array();
    // Resolve interpenetrating debris.
    for (const auto& b : s.destruction_bodies) {
        if (b.debris.empty()) continue;
        json q = {{"body", b.name}};
        DestructionResult rep = debris_contact_report_op(s, q);
        if (rep.ok && rep.data.value("max_penetration", 0.0) > 1e-3) {
            DestructionResult r = debris_contact_resolve_op(s, q);
            actions.push_back({{"action", "debris_contact_resolve"},
                               {"body", b.name},
                               {"ok", r.ok},
                               {"max_penetration_after",
                                r.ok ? r.data.value("max_penetration_after",
                                                    r.data.value(
                                                        "max_penetration",
                                                        -1.0))
                                     : -1.0}});
        }
    }
    // Repair caches: rebake stale (source present), truncate corrupt.
    std::vector<std::string> names;
    for (const auto& c : s.sim_caches) names.push_back(c.name);
    for (const std::string& n : names) {
        json q = {{"cache", n}, {"mode", "auto"}};
        SimCacheResult r = sim_cache_repair_op(s, q);
        if (r.ok && r.data.value("action", "none") != "none")
            actions.push_back({{"action", r.data.value("action", "")},
                               {"cache", n}});
    }
    json after = physics_issues(s);
    return ok({{"issues_before", static_cast<int>(before.size())},
               {"issues_after", static_cast<int>(after.size())},
               {"actions", actions},
               {"remaining_issues", after},
               {"healthy", after.empty()}});
}

}  // namespace kiln
