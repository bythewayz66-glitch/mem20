#include "trackingdomain.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "scene.hpp"

namespace kiln {
namespace {

using nlohmann::json;

TrackingDomainResult fail(const std::string& m) {
    TrackingDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
TrackingDomainResult ok(const std::string& m, json data) {
    TrackingDomainResult r;
    r.message = m;
    r.data = std::move(data);
    return r;
}

bool str_field(const json& op, const char* k, const std::string& dflt,
               std::string& out, std::string& err) {
    out = dflt;
    if (!op.contains(k)) return true;
    if (!op[k].is_string()) { err = std::string("'") + k + "' must be a string"; return false; }
    out = op[k].get<std::string>();
    return true;
}
bool num_field(const json& op, const char* k, double dflt, double& out,
               std::string& err) {
    out = dflt;
    if (!op.contains(k)) return true;
    if (!op[k].is_number()) { err = std::string("'") + k + "' must be a number"; return false; }
    out = op[k].get<double>();
    return std::isfinite(out) || (err = std::string("'") + k + "' must be finite", false);
}
bool int_field(const json& op, const char* k, int dflt, int& out,
               std::string& err) {
    double v = dflt;
    if (!num_field(op, k, dflt, v, err)) return false;
    out = static_cast<int>(v);
    return true;
}
bool bool_field(const json& op, const char* k, bool dflt, bool& out,
                std::string& err) {
    out = dflt;
    if (!op.contains(k)) return true;
    if (!op[k].is_boolean()) { err = std::string("'") + k + "' must be a boolean"; return false; }
    out = op[k].get<bool>();
    return true;
}

struct Pt { int frame; double x, y, score; bool lost, filled; };
struct Trk { std::string name; std::vector<Pt> pts; };

/// Parse one stored track record (the track_points store shape).
/// Malformed tracks/points are counted, never silently trusted.
bool parse_record(const Scene& s, const std::string& name, json& rec,
                  std::vector<Trk>& tracks, int& malformed,
                  std::string& err) {
    malformed = 0;
    if (!s.seq.tracks.is_object() || !s.seq.tracks.contains(name)) {
        err = "no stored track record named '" + name +
              "'; run track_points with 'store' first";
        return false;
    }
    rec = s.seq.tracks[name];
    if (!rec.is_object() || !rec.contains("tracks") ||
        !rec["tracks"].is_array()) {
        err = "stored record '" + name + "' has no 'tracks' array";
        return false;
    }
    for (const json& jt : rec["tracks"]) {
        if (!jt.is_object() || !jt.contains("name") ||
            !jt["name"].is_string() || !jt.contains("points") ||
            !jt["points"].is_array()) { ++malformed; continue; }
        Trk t;
        t.name = jt["name"].get<std::string>();
        for (const json& jp : jt["points"]) {
            if (!jp.is_object() || !jp.contains("frame") ||
                !jp["frame"].is_number() || !jp.contains("x") ||
                !jp["x"].is_number() || !jp.contains("y") ||
                !jp["y"].is_number()) { ++malformed; continue; }
            Pt p{jp["frame"].get<int>(), jp["x"].get<double>(),
                 jp["y"].get<double>(), jp.value("score", 0.0),
                 jp.value("lost", false), jp.value("filled", false)};
            if (!std::isfinite(p.x) || !std::isfinite(p.y) ||
                !std::isfinite(p.score)) { ++malformed; continue; }
            t.pts.push_back(p);
        }
        std::sort(t.pts.begin(), t.pts.end(),
                  [](const Pt& a, const Pt& b) { return a.frame < b.frame; });
        tracks.push_back(std::move(t));
    }
    return true;
}

std::string record_name(const json& op, std::string& err) {
    std::string name;
    if (!str_field(op, "track", "", name, err)) return "";
    if (name.empty()) err = "needs 'track' (a stored track_points record name)";
    return name;
}

std::vector<Pt> usable(const Trk& t) {
    std::vector<Pt> out;
    for (const Pt& p : t.pts) if (!p.lost) out.push_back(p);
    return out;
}

/// RMS second difference over consecutive usable points (px).
double jitter(const std::vector<Pt>& u) {
    if (u.size() < 3) return 0.0;
    double acc = 0; int n = 0;
    for (size_t i = 1; i + 1 < u.size(); ++i) {
        double dx = u[i + 1].x - 2 * u[i].x + u[i - 1].x;
        double dy = u[i + 1].y - 2 * u[i].y + u[i - 1].y;
        acc += dx * dx + dy * dy; ++n;
    }
    return n ? std::sqrt(acc / n) : 0.0;
}

double median(std::vector<double> v) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

json track_stats(const Trk& t) {
    std::vector<Pt> u = usable(t);
    int lost = static_cast<int>(t.pts.size()) - static_cast<int>(u.size());
    double mean_score = 0, min_score = u.empty() ? 0 : 1e30, path = 0;
    for (const Pt& p : u) {
        mean_score += p.score;
        min_score = std::min(min_score, p.score);
    }
    if (!u.empty()) mean_score /= u.size(); else min_score = 0;
    for (size_t i = 1; i < u.size(); ++i)
        path += std::hypot(u[i].x - u[i - 1].x, u[i].y - u[i - 1].y);
    int span = t.pts.empty() ? 0 : t.pts.back().frame - t.pts.front().frame + 1;
    return {{"name", t.name},
            {"points", static_cast<int>(t.pts.size())},
            {"usable", static_cast<int>(u.size())},
            {"lost", lost},
            {"lost_fraction", t.pts.empty() ? 0.0
                               : static_cast<double>(lost) / t.pts.size()},
            {"span_frames", span},
            {"mean_score", mean_score},
            {"min_score", min_score},
            {"path_length_px", path},
            {"jitter_px", jitter(u)}};
}

void write_record(Scene& s, const std::string& name, json rec,
                  const std::vector<Trk>& tracks) {
    json arr = json::array();
    for (const Trk& t : tracks) {
        json pts = json::array();
        int lost = 0; double ms = 0; int nu = 0;
        for (const Pt& p : t.pts) {
            json jp = {{"frame", p.frame}, {"x", p.x}, {"y", p.y},
                       {"score", p.score}, {"lost", p.lost}};
            if (p.filled) jp["filled"] = true;
            pts.push_back(jp);
            if (p.lost) ++lost; else { ms += p.score; ++nu; }
        }
        arr.push_back({{"name", t.name}, {"points", pts},
                       {"mean_score", nu ? ms / nu : 0.0},
                       {"lost_frames", lost}});
    }
    rec["tracks"] = arr;
    if (!s.seq.tracks.is_object()) s.seq.tracks = json::object();
    s.seq.tracks[name] = rec;
}

bool polygon_of(const json& jm, std::vector<std::pair<double, double>>& poly) {
    if (!jm.is_object() || !jm.contains("points") ||
        !jm["points"].is_array()) return false;
    for (const json& jp : jm["points"]) {
        if (!jp.is_array() || jp.size() != 2 || !jp[0].is_number() ||
            !jp[1].is_number()) return false;
        double x = jp[0].get<double>(), y = jp[1].get<double>();
        if (!std::isfinite(x) || !std::isfinite(y)) return false;
        poly.push_back({x, y});
    }
    return poly.size() >= 3;
}

double signed_area(const std::vector<std::pair<double, double>>& p) {
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        auto [x1, y1] = p[i];
        auto [x2, y2] = p[(i + 1) % p.size()];
        a += x1 * y2 - x2 * y1;
    }
    return 0.5 * a;
}

bool seg_intersect(std::pair<double,double> a, std::pair<double,double> b,
                   std::pair<double,double> c, std::pair<double,double> d) {
    auto cross = [](std::pair<double,double> o, std::pair<double,double> p,
                    std::pair<double,double> q) {
        return (p.first - o.first) * (q.second - o.second) -
               (p.second - o.second) * (q.first - o.first);
    };
    double d1 = cross(c, d, a), d2 = cross(c, d, b);
    double d3 = cross(a, b, c), d4 = cross(a, b, d);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) &&
           d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0;
}

int self_intersections(const std::vector<std::pair<double, double>>& p) {
    int n = static_cast<int>(p.size()), count = 0;
    for (int i = 0; i < n; ++i)
        for (int j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            if (seg_intersect(p[i], p[(i + 1) % n], p[j], p[(j + 1) % n]))
                ++count;
        }
    return count;
}

json mask_stats(const std::string& name, const json& jm) {
    std::vector<std::pair<double, double>> poly;
    if (!polygon_of(jm, poly))
        return {{"name", name}, {"valid", false}};
    double cx = 0, cy = 0, per = 0;
    double minx = 1e30, miny = 1e30, maxx = -1e30, maxy = -1e30;
    for (size_t i = 0; i < poly.size(); ++i) {
        cx += poly[i].first; cy += poly[i].second;
        auto q = poly[(i + 1) % poly.size()];
        per += std::hypot(q.first - poly[i].first, q.second - poly[i].second);
        minx = std::min(minx, poly[i].first); maxx = std::max(maxx, poly[i].first);
        miny = std::min(miny, poly[i].second); maxy = std::max(maxy, poly[i].second);
    }
    int si = self_intersections(poly);
    return {{"name", name}, {"valid", true},
            {"vertices", static_cast<int>(poly.size())},
            {"area_fraction", std::abs(signed_area(poly))},
            {"perimeter", per},
            {"centroid", {cx / poly.size(), cy / poly.size()}},
            {"bounds", {minx, miny, maxx, maxy}},
            {"self_intersections", si},
            {"feather", jm.value("feather", 0.0)},
            {"healthy", si == 0 && std::abs(signed_area(poly)) > 0}};
}

}  // namespace

TrackingDomainResult track_record_list_op(const Scene& s, const json& op) {
    (void)op;
    json records = json::array();
    if (s.seq.tracks.is_object()) {
        for (auto it = s.seq.tracks.begin(); it != s.seq.tracks.end(); ++it) {
            json rec; std::vector<Trk> tracks; int malformed; std::string err;
            if (!parse_record(s, it.key(), rec, tracks, malformed, err)) {
                records.push_back({{"name", it.key()}, {"valid", false},
                                   {"error", err}});
                continue;
            }
            int pts = 0, lost = 0;
            for (const Trk& t : tracks) {
                pts += static_cast<int>(t.pts.size());
                lost += static_cast<int>(t.pts.size()) -
                        static_cast<int>(usable(t).size());
            }
            records.push_back(
                {{"name", it.key()}, {"valid", true},
                 {"tracks", static_cast<int>(tracks.size())},
                 {"points", pts}, {"lost_points", lost},
                 {"malformed", malformed},
                 {"width", rec.value("width", 0)},
                 {"height", rec.value("height", 0)},
                 {"frames", rec.value("frames", 0)}});
        }
    }
    int masks = s.seq.masks.is_object()
                    ? static_cast<int>(s.seq.masks.size()) : 0;
    return ok(std::to_string(records.size()) + " stored track records, " +
                  std::to_string(masks) + " masks",
              {{"records", records},
               {"record_count", static_cast<int>(records.size())},
               {"mask_count", masks}});
}

TrackingDomainResult track_quality_report_op(const Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("track_quality_report: " + err);
    double min_score = 0.7, max_lost = 0.25, max_jitter = 2.0;
    if (!num_field(op, "min_score", 0.7, min_score, err) ||
        !num_field(op, "max_lost_fraction", 0.25, max_lost, err) ||
        !num_field(op, "max_jitter_px", 2.0, max_jitter, err))
        return fail("track_quality_report: " + err);
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("track_quality_report: " + err);
    json arr = json::array(); json weak = json::array();
    for (const Trk& t : tracks) {
        json st = track_stats(t);
        json reasons = json::array();
        if (st["usable"].get<int>() == 0) reasons.push_back("no_usable_points");
        if (st["mean_score"].get<double>() < min_score) reasons.push_back("low_mean_score");
        if (st["lost_fraction"].get<double>() > max_lost) reasons.push_back("high_lost_fraction");
        if (st["jitter_px"].get<double>() > max_jitter) reasons.push_back("high_jitter");
        st["weak"] = !reasons.empty();
        st["weak_reasons"] = reasons;
        if (!reasons.empty()) weak.push_back(t.name);
        arr.push_back(st);
    }
    return ok("track quality for '" + name + "': " +
                  std::to_string(weak.size()) + " weak of " +
                  std::to_string(tracks.size()),
              {{"track_record", name}, {"tracks", arr}, {"weak", weak},
               {"malformed", malformed},
               {"thresholds", {{"min_score", min_score},
                                {"max_lost_fraction", max_lost},
                                {"max_jitter_px", max_jitter}}},
               {"healthy", weak.empty() && malformed == 0}});
}

TrackingDomainResult track_coverage_report_op(const Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("track_coverage_report: " + err);
    int min_points = 6;
    if (!int_field(op, "min_points", 6, min_points, err))
        return fail("track_coverage_report: " + err);
    if (min_points < 1) return fail("track_coverage_report: 'min_points' must be >= 1");
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("track_coverage_report: " + err);
    std::map<int, int> per_frame;
    for (const Trk& t : tracks)
        for (const Pt& p : t.pts) if (!p.lost) per_frame[p.frame]++;
    json below = json::array();
    int min_c = 0, max_c = 0; double mean = 0;
    bool first = true;
    for (auto& kv : per_frame) {
        if (first) { min_c = max_c = kv.second; first = false; }
        min_c = std::min(min_c, kv.second);
        max_c = std::max(max_c, kv.second);
        mean += kv.second;
        if (kv.second < min_points)
            below.push_back({{"frame", kv.first}, {"usable", kv.second}});
    }
    if (!per_frame.empty()) mean /= per_frame.size();
    return ok("coverage for '" + name + "': " +
                  std::to_string(below.size()) + " frames below " +
                  std::to_string(min_points) + " usable points",
              {{"track_record", name},
               {"frames_with_points", static_cast<int>(per_frame.size())},
               {"min_usable", min_c}, {"max_usable", max_c},
               {"mean_usable", mean}, {"min_points", min_points},
               {"frames_below_min", below},
               {"healthy", below.empty() && !per_frame.empty()}});
}

TrackingDomainResult track_outlier_report_op(const Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("track_outlier_report: " + err);
    double factor = 4.0, floor_px = 3.0;
    if (!num_field(op, "factor", 4.0, factor, err) ||
        !num_field(op, "floor_px", 3.0, floor_px, err))
        return fail("track_outlier_report: " + err);
    if (factor <= 1) return fail("track_outlier_report: 'factor' must be > 1");
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("track_outlier_report: " + err);
    json outliers = json::array();
    for (const Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        if (u.size() < 4) continue;
        std::vector<double> speeds;
        for (size_t i = 1; i < u.size(); ++i) {
            int df = std::max(1, u[i].frame - u[i - 1].frame);
            speeds.push_back(std::hypot(u[i].x - u[i - 1].x,
                                        u[i].y - u[i - 1].y) / df);
        }
        double med = median(speeds);
        double limit = std::max(floor_px, factor * med);
        for (size_t i = 0; i < speeds.size(); ++i)
            if (speeds[i] > limit)
                outliers.push_back({{"track", t.name},
                                    {"frame", u[i + 1].frame},
                                    {"speed_px_per_frame", speeds[i]},
                                    {"median_speed", med},
                                    {"limit", limit}});
    }
    return ok(std::to_string(outliers.size()) + " outlier steps in '" +
                  name + "'",
              {{"track_record", name}, {"outliers", outliers},
               {"outlier_count", static_cast<int>(outliers.size())},
               {"factor", factor}, {"floor_px", floor_px},
               {"healthy", outliers.empty()}});
}

TrackingDomainResult stabilization_report_op(const Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("stabilization_report: " + err);
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("stabilization_report: " + err);
    // Per-frame deltas per track, then median across tracks.
    std::map<int, std::vector<std::pair<double, double>>> deltas;
    std::map<std::string, std::map<int, Pt>> by_track;
    for (const Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        for (const Pt& p : u) by_track[t.name][p.frame] = p;
        for (size_t i = 1; i < u.size(); ++i)
            if (u[i].frame == u[i - 1].frame + 1)
                deltas[u[i].frame].push_back(
                    {u[i].x - u[i - 1].x, u[i].y - u[i - 1].y});
    }
    if (deltas.empty())
        return fail("stabilization_report: no consecutive usable frame pairs in '" + name + "'");
    json common = json::array();
    std::map<int, std::pair<double, double>> cm;
    double shake = 0;
    for (auto& kv : deltas) {
        std::vector<double> xs, ys;
        for (auto& d : kv.second) { xs.push_back(d.first); ys.push_back(d.second); }
        cm[kv.first] = {median(xs), median(ys)};
        shake += std::hypot(cm[kv.first].first, cm[kv.first].second);
        common.push_back({{"frame", kv.first},
                          {"dx", cm[kv.first].first},
                          {"dy", cm[kv.first].second},
                          {"tracks", static_cast<int>(kv.second.size())}});
    }
    // Residual jitter: second difference after removing common-mode.
    double raw_acc = 0, res_acc = 0; int n = 0;
    for (auto& kv : by_track) {
        auto& m = kv.second;
        for (auto& f : m) {
            int fr = f.first;
            if (!m.count(fr - 1) || !m.count(fr + 1) ||
                !cm.count(fr) || !cm.count(fr + 1)) continue;
            double rdx = m[fr + 1].x - 2 * m[fr].x + m[fr - 1].x;
            double rdy = m[fr + 1].y - 2 * m[fr].y + m[fr - 1].y;
            double sdx = rdx - (cm[fr + 1].first - cm[fr].first);
            double sdy = rdy - (cm[fr + 1].second - cm[fr].second);
            raw_acc += rdx * rdx + rdy * rdy;
            res_acc += sdx * sdx + sdy * sdy;
            ++n;
        }
    }
    double raw = n ? std::sqrt(raw_acc / n) : 0;
    double res = n ? std::sqrt(res_acc / n) : 0;
    return ok("stabilization for '" + name + "': common-mode shake " +
                  std::to_string(shake) + "px total, jitter " +
                  std::to_string(raw) + " -> " + std::to_string(res),
              {{"track_record", name}, {"common_mode", common},
               {"total_shake_px", shake},
               {"mean_shake_px_per_frame", shake / deltas.size()},
               {"jitter_before_px", raw}, {"jitter_after_px", res},
               {"model", "per-frame median translation across tracks; "
                         "rotation/scale not modelled"}});
}

TrackingDomainResult bundle_cloud_report_op(const Scene& s, const json& op) {
    std::string err;
    if (!op.contains("points3d") || !op["points3d"].is_object() ||
        op["points3d"].empty())
        return fail("bundle_cloud_report needs 'points3d': {name: [x,y,z], ...} "
                    "declared reconstructed points");
    std::string name;
    if (!str_field(op, "track", "", name, err))
        return fail("bundle_cloud_report: " + err);
    std::set<std::string> tracked;
    if (!name.empty()) {
        json rec; std::vector<Trk> tracks; int malformed;
        if (!parse_record(s, name, rec, tracks, malformed, err))
            return fail("bundle_cloud_report: " + err);
        for (const Trk& t : tracks) tracked.insert(t.name);
    }
    double cx = 0, cy = 0, cz = 0;
    double mn[3] = {1e30, 1e30, 1e30}, mx[3] = {-1e30, -1e30, -1e30};
    std::vector<std::array<double, 3>> pts;
    json unmatched = json::array();
    for (auto it = op["points3d"].begin(); it != op["points3d"].end(); ++it) {
        const json& v = it.value();
        if (!v.is_array() || v.size() != 3 || !v[0].is_number() ||
            !v[1].is_number() || !v[2].is_number())
            return fail("bundle_cloud_report: point '" + it.key() +
                        "' must be [x, y, z] numbers");
        std::array<double, 3> p{v[0].get<double>(), v[1].get<double>(),
                                v[2].get<double>()};
        for (double c : p)
            if (!std::isfinite(c))
                return fail("bundle_cloud_report: point '" + it.key() +
                            "' must be finite");
        pts.push_back(p);
        cx += p[0]; cy += p[1]; cz += p[2];
        for (int i = 0; i < 3; ++i) {
            mn[i] = std::min(mn[i], p[i]); mx[i] = std::max(mx[i], p[i]);
        }
        if (!name.empty() && !tracked.count(it.key()))
            unmatched.push_back(it.key());
    }
    double n = pts.size();
    cx /= n; cy /= n; cz /= n;
    double spread = 0, max_r = 0;
    for (auto& p : pts) {
        double r = std::sqrt((p[0] - cx) * (p[0] - cx) +
                             (p[1] - cy) * (p[1] - cy) +
                             (p[2] - cz) * (p[2] - cz));
        spread += r * r; max_r = std::max(max_r, r);
    }
    return ok("bundle cloud: " + std::to_string(pts.size()) + " points",
              {{"points", static_cast<int>(pts.size())},
               {"centroid", {cx, cy, cz}},
               {"bounds_min", {mn[0], mn[1], mn[2]}},
               {"bounds_max", {mx[0], mx[1], mx[2]}},
               {"rms_radius", std::sqrt(spread / n)},
               {"max_radius", max_r},
               {"unmatched_points", unmatched},
               {"healthy", unmatched.empty()}});
}

TrackingDomainResult mask_coverage_report_op(const Scene& s, const json& op) {
    std::string err, name;
    if (!str_field(op, "mask", "", name, err))
        return fail("mask_coverage_report: " + err);
    json arr = json::array();
    if (s.seq.masks.is_object()) {
        for (auto it = s.seq.masks.begin(); it != s.seq.masks.end(); ++it) {
            if (!name.empty() && it.key() != name) continue;
            arr.push_back(mask_stats(it.key(), it.value()));
        }
    }
    if (!name.empty() && arr.empty())
        return fail("mask_coverage_report: no mask named '" + name +
                    "'; declare one with mask_declare");
    bool healthy = true;
    for (const json& m : arr)
        if (!m.value("healthy", false)) healthy = false;
    return ok(std::to_string(arr.size()) + " masks measured",
              {{"masks", arr}, {"mask_count", static_cast<int>(arr.size())},
               {"healthy", healthy},
               {"model", "polygon in normalized frame coordinates; "
                         "feather is declared, not rendered"}});
}

TrackingDomainResult tracking_domain_audit_op(const Scene& s, const json& op) {
    (void)op;
    json issues = json::array();
    int records = 0, weak_tracks = 0, outlier_count = 0;
    if (s.seq.tracks.is_object()) {
        for (auto it = s.seq.tracks.begin(); it != s.seq.tracks.end(); ++it) {
            ++records;
            json q = track_quality_report_op(s, {{"track", it.key()}}).data;
            json o = track_outlier_report_op(s, {{"track", it.key()}}).data;
            json c = track_coverage_report_op(s, {{"track", it.key()}}).data;
            weak_tracks += static_cast<int>(q.value("weak", json::array()).size());
            outlier_count += o.value("outlier_count", 0);
            if (!q.value("healthy", false))
                issues.push_back({{"record", it.key()}, {"issue", "weak_tracks"},
                                  {"weak", q.value("weak", json::array())}});
            if (o.value("outlier_count", 0) > 0)
                issues.push_back({{"record", it.key()}, {"issue", "outliers"},
                                  {"count", o.value("outlier_count", 0)}});
            if (!c.value("healthy", false))
                issues.push_back({{"record", it.key()},
                                  {"issue", "frames_below_min_points"},
                                  {"count", static_cast<int>(
                                       c.value("frames_below_min",
                                               json::array()).size())}});
        }
    }
    json m = mask_coverage_report_op(s, json::object()).data;
    if (!m.value("healthy", true))
        issues.push_back({{"issue", "unhealthy_masks"}});
    return ok("tracking domain audit: " + std::to_string(issues.size()) +
                  " issues across " + std::to_string(records) + " records",
              {{"records", records}, {"weak_tracks", weak_tracks},
               {"outliers", outlier_count},
               {"masks", m.value("mask_count", 0)},
               {"issues", issues},
               {"issue_count", static_cast<int>(issues.size())},
               {"healthy", issues.empty()}});
}

TrackingDomainResult track_clean_op(Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("track_clean: " + err);
    double min_score = 0.7, max_lost = 0.5;
    int min_points = 3;
    if (!num_field(op, "min_score", 0.7, min_score, err) ||
        !num_field(op, "max_lost_fraction", 0.5, max_lost, err) ||
        !int_field(op, "min_points", 3, min_points, err))
        return fail("track_clean: " + err);
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("track_clean: " + err);
    int pts_before = 0, pts_removed = 0;
    json removed_tracks = json::array();
    std::vector<Trk> kept;
    for (Trk& t : tracks) {
        pts_before += static_cast<int>(t.pts.size());
        std::vector<Pt> pts;
        for (const Pt& p : t.pts) {
            if (!p.lost && !p.filled && p.score < min_score) {
                ++pts_removed; continue;
            }
            pts.push_back(p);
        }
        t.pts = pts;
        json st = track_stats(t);
        if (st["usable"].get<int>() < min_points ||
            st["lost_fraction"].get<double>() > max_lost) {
            removed_tracks.push_back(t.name);
            pts_removed += static_cast<int>(t.pts.size());
            continue;
        }
        kept.push_back(t);
    }
    write_record(s, name, rec, kept);
    return ok("cleaned '" + name + "': removed " +
                  std::to_string(removed_tracks.size()) + " tracks, " +
                  std::to_string(pts_removed) + " points",
              {{"track_record", name},
               {"tracks_before", static_cast<int>(tracks.size())},
               {"tracks_after", static_cast<int>(kept.size())},
               {"removed_tracks", removed_tracks},
               {"points_before", pts_before},
               {"points_removed", pts_removed}});
}

TrackingDomainResult track_gap_fill_op(Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("track_gap_fill: " + err);
    int max_gap = 10;
    if (!int_field(op, "max_gap", 10, max_gap, err))
        return fail("track_gap_fill: " + err);
    if (max_gap < 1) return fail("track_gap_fill: 'max_gap' must be >= 1");
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("track_gap_fill: " + err);
    int filled = 0, skipped_gaps = 0;
    for (Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        if (u.size() < 2) continue;
        std::map<int, Pt> have;
        for (const Pt& p : t.pts) have[p.frame] = p;
        for (size_t i = 1; i < u.size(); ++i) {
            int gap = u[i].frame - u[i - 1].frame - 1;
            if (gap <= 0) continue;
            if (gap > max_gap) { ++skipped_gaps; continue; }
            for (int f = u[i - 1].frame + 1; f < u[i].frame; ++f) {
                double a = static_cast<double>(f - u[i - 1].frame) /
                           (u[i].frame - u[i - 1].frame);
                have[f] = Pt{f, u[i - 1].x + a * (u[i].x - u[i - 1].x),
                             u[i - 1].y + a * (u[i].y - u[i - 1].y),
                             0.0, false, true};
                ++filled;
            }
        }
        t.pts.clear();
        for (auto& kv : have) t.pts.push_back(kv.second);
    }
    write_record(s, name, rec, tracks);
    return ok("filled " + std::to_string(filled) + " points in '" + name + "'",
              {{"track_record", name}, {"filled_points", filled},
               {"skipped_gaps_over_max", skipped_gaps},
               {"max_gap", max_gap},
               {"model", "linear interpolation; filled points marked, score 0"}});
}

TrackingDomainResult track_smooth_op(Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("track_smooth: " + err);
    int window = 3;
    if (!int_field(op, "window", 3, window, err))
        return fail("track_smooth: " + err);
    if (window < 3 || window % 2 == 0 || window > 31)
        return fail("track_smooth: 'window' must be odd, in [3, 31]");
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("track_smooth: " + err);
    double jb = 0, ja = 0, max_dev = 0; int nt = 0;
    int half = window / 2;
    for (Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        if (u.size() < 3) continue;
        jb += jitter(u); ++nt;
        std::map<int, std::pair<double, double>> orig;
        for (const Pt& p : u) orig[p.frame] = {p.x, p.y};
        for (Pt& p : t.pts) {
            if (p.lost) continue;
            double sx = 0, sy = 0; int c = 0;
            for (int f = p.frame - half; f <= p.frame + half; ++f)
                if (orig.count(f)) { sx += orig[f].first; sy += orig[f].second; ++c; }
            if (!c) continue;
            double nx = sx / c, ny = sy / c;
            max_dev = std::max(max_dev, std::hypot(nx - p.x, ny - p.y));
            p.x = nx; p.y = ny;
        }
        ja += jitter(usable(t));
    }
    write_record(s, name, rec, tracks);
    return ok("smoothed '" + name + "' window " + std::to_string(window),
              {{"track_record", name}, {"window", window},
               {"jitter_before_px", nt ? jb / nt : 0.0},
               {"jitter_after_px", nt ? ja / nt : 0.0},
               {"max_deviation_px", max_dev}});
}

TrackingDomainResult track_average_synthesize_op(Scene& s, const json& op) {
    std::string err;
    std::string name = record_name(op, err);
    if (name.empty()) return fail("track_average_synthesize: " + err);
    std::string into, as = "average";
    if (!str_field(op, "into", "", into, err) ||
        !str_field(op, "as", "average", as, err))
        return fail("track_average_synthesize: " + err);
    if (into.empty())
        return fail("track_average_synthesize: needs 'into' (destination record name)");
    if (!op.contains("names") || !op["names"].is_array() ||
        op["names"].size() < 2)
        return fail("track_average_synthesize: needs 'names' with at least 2 track names");
    std::set<std::string> want;
    for (const json& jn : op["names"]) {
        if (!jn.is_string())
            return fail("track_average_synthesize: 'names' must be strings");
        want.insert(jn.get<std::string>());
    }
    json rec; std::vector<Trk> tracks; int malformed;
    if (!parse_record(s, name, rec, tracks, malformed, err))
        return fail("track_average_synthesize: " + err);
    std::map<int, std::vector<Pt>> by_frame;
    std::set<std::string> found;
    for (const Trk& t : tracks) {
        if (!want.count(t.name)) continue;
        found.insert(t.name);
        for (const Pt& p : t.pts) if (!p.lost) by_frame[p.frame].push_back(p);
    }
    for (const std::string& w : want)
        if (!found.count(w))
            return fail("track_average_synthesize: no track named '" + w +
                        "' in '" + name + "'");
    Trk avg; avg.name = as;
    double dev_acc = 0; int dev_n = 0;
    for (auto& kv : by_frame) {
        if (kv.second.size() < 2) continue;
        double mx = 0, my = 0, ms = 0;
        for (const Pt& p : kv.second) { mx += p.x; my += p.y; ms += p.score; }
        mx /= kv.second.size(); my /= kv.second.size();
        ms /= kv.second.size();
        for (const Pt& p : kv.second) {
            dev_acc += (p.x - mx) * (p.x - mx) + (p.y - my) * (p.y - my);
            ++dev_n;
        }
        avg.pts.push_back(Pt{kv.first, mx, my, ms, false, false});
    }
    if (avg.pts.empty())
        return fail("track_average_synthesize: no frame has 2+ usable points "
                    "across the named tracks");
    json dest = rec;
    dest["tracks"] = json::array();
    write_record(s, into, dest, {avg});
    return ok("averaged " + std::to_string(want.size()) + " tracks into '" +
                  into + "'",
              {{"track_record", name}, {"into", into}, {"as", as},
               {"frames", static_cast<int>(avg.pts.size())},
               {"rms_deviation_px", dev_n ? std::sqrt(dev_acc / dev_n) : 0.0}});
}

TrackingDomainResult mask_declare_op(Scene& s, const json& op) {
    std::string err, name, shape;
    double feather = 0, cx = 0.5, cy = 0.5, w = 0.5, h = 0.5;
    bool replace = false;
    if (!str_field(op, "name", "", name, err) ||
        !str_field(op, "shape", "", shape, err) ||
        !num_field(op, "feather", 0, feather, err) ||
        !num_field(op, "cx", 0.5, cx, err) ||
        !num_field(op, "cy", 0.5, cy, err) ||
        !num_field(op, "width", 0.5, w, err) ||
        !num_field(op, "height", 0.5, h, err) ||
        !bool_field(op, "replace", false, replace, err))
        return fail("mask_declare: " + err);
    if (name.empty()) return fail("mask_declare: needs 'name'");
    if (feather < 0 || feather > 1)
        return fail("mask_declare: 'feather' must be in [0, 1]");
    if (s.seq.masks.is_object() && s.seq.masks.contains(name) && !replace)
        return fail("mask_declare: mask '" + name +
                    "' already exists; pass replace to overwrite");
    std::vector<std::pair<double, double>> poly;
    if (shape == "square") {
        if (w <= 0 || w > 1 || h <= 0 || h > 1)
            return fail("mask_declare: square width/height must be in (0, 1]");
        poly = {{cx - w / 2, cy - h / 2}, {cx + w / 2, cy - h / 2},
                {cx + w / 2, cy + h / 2}, {cx - w / 2, cy + h / 2}};
    } else if (op.contains("points")) {
        json probe = {{"points", op["points"]}};
        if (!polygon_of(probe, poly))
            return fail("mask_declare: 'points' must be 3+ [x, y] pairs in "
                        "normalized frame coordinates");
    } else {
        return fail("mask_declare: needs 'points' or shape:\"square\"");
    }
    for (auto& p : poly)
        if (p.first < 0 || p.first > 1 || p.second < 0 || p.second > 1)
            return fail("mask_declare: points must lie in [0, 1] frame coordinates");
    int si = self_intersections(poly);
    if (si > 0)
        return fail("mask_declare: polygon self-intersects (" +
                    std::to_string(si) + " crossings); refused");
    if (std::abs(signed_area(poly)) == 0)
        return fail("mask_declare: polygon has zero area; refused");
    json pts = json::array();
    for (auto& p : poly) pts.push_back({p.first, p.second});
    json jm = {{"points", pts}, {"feather", feather}};
    if (!s.seq.masks.is_object()) s.seq.masks = json::object();
    s.seq.masks[name] = jm;
    json st = mask_stats(name, jm);
    st["declared"] = name;
    return ok("declared mask '" + name + "'", st);
}

TrackingDomainResult mask_transform_op(Scene& s, const json& op) {
    std::string err, name;
    double dx = 0, dy = 0, scale = 1.0;
    if (!str_field(op, "mask", "", name, err) ||
        !num_field(op, "dx", 0, dx, err) ||
        !num_field(op, "dy", 0, dy, err) ||
        !num_field(op, "scale", 1.0, scale, err))
        return fail("mask_transform: " + err);
    if (name.empty() || !s.seq.masks.is_object() ||
        !s.seq.masks.contains(name))
        return fail("mask_transform: no mask named '" + name + "'");
    if (scale <= 0) return fail("mask_transform: 'scale' must be > 0");
    std::vector<std::pair<double, double>> poly;
    if (!polygon_of(s.seq.masks[name], poly))
        return fail("mask_transform: mask '" + name + "' is malformed");
    double area_before = std::abs(signed_area(poly));
    double cx = 0, cy = 0;
    for (auto& p : poly) { cx += p.first; cy += p.second; }
    cx /= poly.size(); cy /= poly.size();
    json pts = json::array();
    for (auto& p : poly) {
        double nx = cx + (p.first - cx) * scale + dx;
        double ny = cy + (p.second - cy) * scale + dy;
        if (nx < 0 || nx > 1 || ny < 0 || ny > 1)
            return fail("mask_transform: result leaves [0, 1] frame "
                        "coordinates; refused, mask unchanged");
        pts.push_back({nx, ny});
    }
    s.seq.masks[name]["points"] = pts;
    json st = mask_stats(name, s.seq.masks[name]);
    st["area_before"] = area_before;
    st["area_after"] = st["area_fraction"];
    return ok("transformed mask '" + name + "'", st);
}

TrackingDomainResult tracking_domain_repair_pass_op(Scene& s, const json& op) {
    (void)op;
    json before = tracking_domain_audit_op(s, json::object()).data;
    json actions = json::array();
    if (s.seq.tracks.is_object()) {
        std::vector<std::string> names;
        for (auto it = s.seq.tracks.begin(); it != s.seq.tracks.end(); ++it)
            names.push_back(it.key());
        for (const std::string& n : names) {
            json c = track_clean_op(s, {{"track", n}}).data;
            json g = track_gap_fill_op(s, {{"track", n}}).data;
            actions.push_back({{"record", n},
                               {"removed_tracks", c.value("removed_tracks",
                                                           json::array())},
                               {"points_removed", c.value("points_removed", 0)},
                               {"filled_points", g.value("filled_points", 0)}});
        }
    }
    json after = tracking_domain_audit_op(s, json::object()).data;
    return ok("tracking repair pass: issues " +
                  std::to_string(before.value("issue_count", 0)) + " -> " +
                  std::to_string(after.value("issue_count", 0)),
              {{"issues_before", before.value("issue_count", 0)},
               {"issues_after", after.value("issue_count", 0)},
               {"actions", actions},
               {"healthy", after.value("healthy", false)},
               {"remaining_issues", after.value("issues", json::array())}});
}


// ---- v8 slice 10: tracking/masking round 2 ----

namespace {

bool load_record(const Scene& s, const json& op, const char* op_name,
                 std::string& name, json& rec, std::vector<Trk>& tracks,
                 int& malformed, TrackingDomainResult& err_out) {
    std::string err;
    name = record_name(op, err);
    if (name.empty()) {
        err_out = fail(std::string(op_name) + ": " + err);
        return false;
    }
    if (!parse_record(s, name, rec, tracks, malformed, err)) {
        err_out = fail(std::string(op_name) + ": " + err);
        return false;
    }
    return true;
}

bool point_in_polygon(const std::vector<std::pair<double, double>>& poly,
                      double x, double y) {
    bool inside = false;
    size_t n = poly.size();
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        double xi = poly[i].first, yi = poly[i].second;
        double xj = poly[j].first, yj = poly[j].second;
        if ((yi > y) != (yj > y) &&
            x < (xj - xi) * (y - yi) / (yj - yi) + xi)
            inside = !inside;
    }
    return inside;
}

double point_segment_distance(double px, double py, double ax, double ay,
                              double bx, double by) {
    double dx = bx - ax, dy = by - ay;
    double len2 = dx * dx + dy * dy;
    double t = len2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

bool load_masks(const Scene& s, const char* op_name,
                std::vector<std::pair<std::string,
                    std::vector<std::pair<double, double>>>>& masks,
                TrackingDomainResult& err_out) {
    if (s.seq.masks.is_object()) {
        for (auto it = s.seq.masks.begin(); it != s.seq.masks.end(); ++it) {
            std::vector<std::pair<double, double>> poly;
            if (!polygon_of(it.value(), poly)) {
                err_out = fail(std::string(op_name) + ": mask '" + it.key() +
                               "' is malformed");
                return false;
            }
            masks.push_back({it.key(), poly});
        }
    }
    return true;
}

}  // namespace

TrackingDomainResult track_velocity_report_op(const Scene& s, const json& op) {
    std::string name; json rec; std::vector<Trk> tracks; int malformed;
    TrackingDomainResult err;
    if (!load_record(s, op, "track_velocity_report", name, rec, tracks,
                     malformed, err))
        return err;
    json arr = json::array();
    std::string fastest;
    double fastest_speed = -1;
    for (const Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        std::vector<std::pair<double, double>> vel;  // px/frame
        std::vector<int> vel_frame, vel_df;
        int duplicate_frames = 0;
        for (size_t i = 1; i < u.size(); ++i) {
            int df = u[i].frame - u[i - 1].frame;
            if (df <= 0) { ++duplicate_frames; continue; }
            vel.push_back({(u[i].x - u[i - 1].x) / df,
                           (u[i].y - u[i - 1].y) / df});
            vel_frame.push_back(u[i].frame);
            vel_df.push_back(df);
        }
        double mean_speed = 0, max_speed = 0, mean_accel = 0, max_accel = 0;
        int peak_frame = vel_frame.empty() ? 0 : vel_frame[0];
        int peak_accel_frame = vel_frame.empty() ? 0 : vel_frame[0];
        for (size_t i = 0; i < vel.size(); ++i) {
            double sp = std::hypot(vel[i].first, vel[i].second);
            mean_speed += sp;
            if (sp > max_speed) { max_speed = sp; peak_frame = vel_frame[i]; }
            if (i > 0) {
                double dt = 0.5 * (vel_df[i] + vel_df[i - 1]);
                double acc = std::hypot(vel[i].first - vel[i - 1].first,
                                        vel[i].second - vel[i - 1].second) / dt;
                mean_accel += acc;
                if (acc > max_accel) {
                    max_accel = acc;
                    peak_accel_frame = vel_frame[i];
                }
            }
        }
        if (!vel.empty()) mean_speed /= vel.size();
        if (vel.size() > 1) mean_accel /= (vel.size() - 1);
        if (max_speed > fastest_speed) {
            fastest_speed = max_speed;
            fastest = t.name;
        }
        arr.push_back({{"name", t.name},
                       {"usable", static_cast<int>(u.size())},
                       {"steps", static_cast<int>(vel.size())},
                       {"duplicate_frames", duplicate_frames},
                       {"mean_speed_px_per_frame", mean_speed},
                       {"max_speed_px_per_frame", max_speed},
                       {"peak_speed_frame", peak_frame},
                       {"mean_accel_px_per_frame2", mean_accel},
                       {"max_accel_px_per_frame2", max_accel},
                       {"peak_accel_frame", peak_accel_frame}});
    }
    return ok("velocity for '" + name + "': fastest '" + fastest + "' at " +
                  std::to_string(fastest_speed < 0 ? 0 : fastest_speed) +
                  " px/frame",
              {{"track_record", name},
               {"tracks", arr},
               {"fastest_track", fastest},
               {"fastest_speed_px_per_frame",
                fastest_speed < 0 ? 0.0 : fastest_speed},
               {"malformed", malformed},
               {"model", "velocity between consecutive usable points "
                         "divided by frame delta; acceleration is the "
                         "velocity-vector change over the mean step "
                         "interval; lost points excluded, stated"}});
}

TrackingDomainResult track_gap_report_op(const Scene& s, const json& op) {
    std::string err;
    int max_gap = 3;
    if (!int_field(op, "max_gap", 3, max_gap, err))
        return fail("track_gap_report: " + err);
    if (max_gap < 0) return fail("track_gap_report: 'max_gap' must be >= 0");
    std::string name; json rec; std::vector<Trk> tracks; int malformed;
    TrackingDomainResult lerr;
    if (!load_record(s, op, "track_gap_report", name, rec, tracks,
                     malformed, lerr))
        return lerr;
    json arr = json::array();
    json longest = {{"track", ""}, {"start_frame", 0}, {"length", 0}};
    int total_gap_frames = 0, gap_count = 0;
    for (const Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        json gaps = json::array();
        int track_gap_frames = 0, track_longest = 0;
        for (size_t i = 1; i < u.size(); ++i) {
            int len = u[i].frame - u[i - 1].frame - 1;
            if (len <= 0) continue;
            int start = u[i - 1].frame + 1;
            gaps.push_back({{"start_frame", start},
                            {"end_frame", u[i].frame - 1},
                            {"length", len}});
            track_gap_frames += len;
            track_longest = std::max(track_longest, len);
            ++gap_count;
            if (len > longest["length"].get<int>())
                longest = {{"track", t.name},
                           {"start_frame", start},
                           {"length", len}};
        }
        total_gap_frames += track_gap_frames;
        arr.push_back({{"name", t.name},
                       {"usable", static_cast<int>(u.size())},
                       {"lost", static_cast<int>(t.pts.size() - u.size())},
                       {"gaps", gaps},
                       {"gap_count", static_cast<int>(gaps.size())},
                       {"gap_frames", track_gap_frames},
                       {"longest_gap", track_longest}});
    }
    bool healthy = longest["length"].get<int>() <= max_gap;
    return ok("gaps for '" + name + "': " + std::to_string(gap_count) +
                  " gaps, longest " +
                  std::to_string(longest["length"].get<int>()) + " frames",
              {{"track_record", name},
               {"tracks", arr},
               {"gap_count", gap_count},
               {"total_gap_frames", total_gap_frames},
               {"longest_gap", longest},
               {"max_gap", max_gap},
               {"malformed", malformed},
               {"healthy", healthy},
               {"model", "a gap is a run of frames with no usable point "
                         "between two usable points (lost or missing); "
                         "leading/trailing absence is not a gap, stated"}});
}

TrackingDomainResult track_drift_report_op(const Scene& s, const json& op) {
    std::string err;
    double tol = 1.0;
    if (!num_field(op, "tol", 1.0, tol, err))
        return fail("track_drift_report: " + err);
    if (tol <= 0) return fail("track_drift_report: 'tol' must be > 0");
    std::string name; json rec; std::vector<Trk> tracks; int malformed;
    TrackingDomainResult lerr;
    if (!load_record(s, op, "track_drift_report", name, rec, tracks,
                     malformed, lerr))
        return lerr;
    json arr = json::array();
    json drifting = json::array();
    json insufficient = json::array();
    for (const Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        if (u.size() < 3) {
            insufficient.push_back(t.name);
            arr.push_back({{"name", t.name},
                           {"usable", static_cast<int>(u.size())},
                           {"fitted", false}});
            continue;
        }
        double t0 = u.front().frame;
        double mt = 0, mx = 0, my = 0;
        for (const Pt& p : u) { mt += p.frame - t0; mx += p.x; my += p.y; }
        double n = u.size();
        mt /= n; mx /= n; my /= n;
        double stt = 0, stx = 0, sty = 0;
        for (const Pt& p : u) {
            double dt = (p.frame - t0) - mt;
            stt += dt * dt;
            stx += dt * (p.x - mx);
            sty += dt * (p.y - my);
        }
        double vx = stt > 0 ? stx / stt : 0.0;
        double vy = stt > 0 ? sty / stt : 0.0;
        double ix = mx - vx * mt, iy = my - vy * mt;
        double acc = 0, worst = 0;
        int worst_frame = u.front().frame;
        for (const Pt& p : u) {
            double dt = p.frame - t0;
            double r = std::hypot(p.x - (ix + vx * dt),
                                  p.y - (iy + vy * dt));
            acc += r * r;
            if (r > worst) { worst = r; worst_frame = p.frame; }
        }
        double rms = std::sqrt(acc / n);
        bool drift = rms > tol;
        if (drift) drifting.push_back(t.name);
        arr.push_back({{"name", t.name},
                       {"usable", static_cast<int>(u.size())},
                       {"fitted", true},
                       {"velocity_px_per_frame", {vx, vy}},
                       {"speed_px_per_frame", std::hypot(vx, vy)},
                       {"intercept_at_first_frame", {ix, iy}},
                       {"rms_residual_px", rms},
                       {"max_residual_px", worst},
                       {"worst_frame", worst_frame},
                       {"drifting", drift}});
    }
    return ok("drift for '" + name + "': " +
                  std::to_string(drifting.size()) + " tracks over tol " +
                  std::to_string(tol) + "px RMS",
              {{"track_record", name},
               {"tracks", arr},
               {"drifting", drifting},
               {"insufficient_points", insufficient},
               {"tol_px", tol},
               {"malformed", malformed},
               {"healthy", drifting.empty()},
               {"model", "least-squares constant-velocity line per axis "
                         "over usable points; residual is Euclidean "
                         "distance to the fitted position; verdict is "
                         "RMS residual vs declared tol, stated"}});
}

TrackingDomainResult track_pair_report_op(const Scene& s, const json& op) {
    std::string err, a_name, b_name;
    if (!str_field(op, "a", "", a_name, err) ||
        !str_field(op, "b", "", b_name, err))
        return fail("track_pair_report: " + err);
    if (a_name.empty() || b_name.empty())
        return fail("track_pair_report: needs 'a' and 'b' track names");
    if (a_name == b_name)
        return fail("track_pair_report: 'a' and 'b' are the same track '" +
                    a_name + "'");
    std::string name; json rec; std::vector<Trk> tracks; int malformed;
    TrackingDomainResult lerr;
    if (!load_record(s, op, "track_pair_report", name, rec, tracks,
                     malformed, lerr))
        return lerr;
    const Trk* ta = nullptr;
    const Trk* tb = nullptr;
    for (const Trk& t : tracks) {
        if (t.name == a_name) ta = &t;
        if (t.name == b_name) tb = &t;
    }
    if (!ta)
        return fail("track_pair_report: no track named '" + a_name +
                    "' in '" + name + "'");
    if (!tb)
        return fail("track_pair_report: no track named '" + b_name +
                    "' in '" + name + "'");
    std::map<int, Pt> ma, mb;
    for (const Pt& p : usable(*ta)) ma[p.frame] = p;
    for (const Pt& p : usable(*tb)) mb[p.frame] = p;
    std::vector<std::pair<int, double>> dists;
    for (const auto& kv : ma) {
        auto it = mb.find(kv.first);
        if (it == mb.end()) continue;
        dists.push_back({kv.first,
                         std::hypot(kv.second.x - it->second.x,
                                    kv.second.y - it->second.y)});
    }
    if (dists.size() < 2)
        return fail("track_pair_report: tracks '" + a_name + "' and '" +
                    b_name + "' share fewer than 2 usable frames");
    double mean = 0, mn = 1e30, mx = 0, acc = 0;
    int closest = dists[0].first, farthest = dists[0].first;
    for (const auto& d : dists) {
        mean += d.second;
        acc += d.second * d.second;
        if (d.second < mn) { mn = d.second; closest = d.first; }
        if (d.second > mx) { mx = d.second; farthest = d.first; }
    }
    mean /= dists.size();
    // Least-squares slope of distance vs frame (approach rate).
    double mt = 0;
    for (const auto& d : dists) mt += d.first;
    mt /= dists.size();
    double stt = 0, std_ = 0;
    for (const auto& d : dists) {
        stt += (d.first - mt) * (d.first - mt);
        std_ += (d.first - mt) * (d.second - mean);
    }
    double slope = stt > 0 ? std_ / stt : 0.0;
    return ok("pair '" + a_name + "'/'" + b_name + "': closest " +
                  std::to_string(mn) + "px at frame " +
                  std::to_string(closest),
              {{"track_record", name},
               {"a", a_name},
               {"b", b_name},
               {"common_frames", static_cast<int>(dists.size())},
               {"first_common_frame", dists.front().first},
               {"last_common_frame", dists.back().first},
               {"mean_distance_px", mean},
               {"rms_distance_px", std::sqrt(acc / dists.size())},
               {"min_distance_px", mn},
               {"closest_frame", closest},
               {"max_distance_px", mx},
               {"farthest_frame", farthest},
               {"approach_rate_px_per_frame", slope},
               {"model", "Euclidean distance on frames where both tracks "
                         "are usable; approach rate is the least-squares "
                         "slope of distance vs frame (negative = closing), "
                         "stated"}});
}

TrackingDomainResult mask_overlap_report_op(const Scene& s, const json& op) {
    std::string err, a_name, b_name;
    int grid = 64;
    if (!str_field(op, "a", "", a_name, err) ||
        !str_field(op, "b", "", b_name, err) ||
        !int_field(op, "grid", 64, grid, err))
        return fail("mask_overlap_report: " + err);
    if (grid < 8 || grid > 512)
        return fail("mask_overlap_report: 'grid' must be in [8, 512]");
    if (a_name.empty() != b_name.empty())
        return fail("mask_overlap_report: declare both 'a' and 'b', or neither");
    std::vector<std::pair<std::string,
        std::vector<std::pair<double, double>>>> masks;
    TrackingDomainResult lerr;
    if (!load_masks(s, "mask_overlap_report", masks, lerr)) return lerr;
    if (masks.size() < 2)
        return fail("mask_overlap_report: needs at least 2 declared masks");
    // Sampled membership per mask on cell centres.
    std::vector<std::vector<char>> inside(masks.size());
    std::vector<int> counts(masks.size(), 0);
    for (size_t m = 0; m < masks.size(); ++m) {
        inside[m].assign(static_cast<size_t>(grid) * grid, 0);
        for (int gy = 0; gy < grid; ++gy)
            for (int gx = 0; gx < grid; ++gx) {
                double x = (gx + 0.5) / grid, y = (gy + 0.5) / grid;
                if (point_in_polygon(masks[m].second, x, y)) {
                    inside[m][static_cast<size_t>(gy) * grid + gx] = 1;
                    ++counts[m];
                }
            }
    }
    json pairs = json::array();
    bool found_pair = a_name.empty();
    double max_iou = 0;
    for (size_t i = 0; i < masks.size(); ++i)
        for (size_t j = i + 1; j < masks.size(); ++j) {
            if (!a_name.empty() &&
                !((masks[i].first == a_name && masks[j].first == b_name) ||
                  (masks[i].first == b_name && masks[j].first == a_name)))
                continue;
            found_pair = true;
            int inter = 0;
            for (size_t k = 0; k < inside[i].size(); ++k)
                if (inside[i][k] && inside[j][k]) ++inter;
            int uni = counts[i] + counts[j] - inter;
            double cell = 1.0 / (static_cast<double>(grid) * grid);
            double iou = uni > 0 ? static_cast<double>(inter) / uni : 0.0;
            max_iou = std::max(max_iou, iou);
            int smaller = std::min(counts[i], counts[j]);
            pairs.push_back(
                {{"a", masks[i].first},
                 {"b", masks[j].first},
                 {"area_a_sampled", counts[i] * cell},
                 {"area_b_sampled", counts[j] * cell},
                 {"area_a_exact", std::abs(signed_area(masks[i].second))},
                 {"area_b_exact", std::abs(signed_area(masks[j].second))},
                 {"intersection_sampled", inter * cell},
                 {"union_sampled", uni * cell},
                 {"iou", iou},
                 {"overlap_fraction_of_smaller",
                  smaller > 0 ? static_cast<double>(inter) / smaller : 0.0}});
        }
    if (!found_pair)
        return fail("mask_overlap_report: no mask pair '" + a_name + "'/'" +
                    b_name + "'");
    return ok("mask overlap: " + std::to_string(pairs.size()) +
                  " pairs, max IoU " + std::to_string(max_iou),
              {{"pairs", pairs},
               {"pair_count", static_cast<int>(pairs.size())},
               {"mask_count", static_cast<int>(masks.size())},
               {"grid", grid},
               {"max_iou", max_iou},
               {"model", "declared grid sampling of cell centres in "
                         "normalized frame coordinates; sampled areas "
                         "beside exact polygon areas, stated"}});
}

TrackingDomainResult mask_point_report_op(const Scene& s, const json& op) {
    std::string err, only;
    double x = 0.5, y = 0.5;
    if (!str_field(op, "mask", "", only, err) ||
        !num_field(op, "x", 0.5, x, err) ||
        !num_field(op, "y", 0.5, y, err))
        return fail("mask_point_report: " + err);
    if (op.contains("point")) {
        const json& p = op["point"];
        if (!p.is_array() || p.size() != 2 || !p[0].is_number() ||
            !p[1].is_number())
            return fail("mask_point_report: 'point' must be [x, y] numbers");
        x = p[0].get<double>();
        y = p[1].get<double>();
    }
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || x > 1 ||
        y < 0 || y > 1)
        return fail("mask_point_report: point must lie in [0, 1] frame "
                    "coordinates");
    std::vector<std::pair<std::string,
        std::vector<std::pair<double, double>>>> masks;
    TrackingDomainResult lerr;
    if (!load_masks(s, "mask_point_report", masks, lerr)) return lerr;
    if (masks.empty())
        return fail("mask_point_report: no declared masks; declare one "
                    "with mask_declare");
    json arr = json::array();
    json containing = json::array();
    for (const auto& m : masks) {
        if (!only.empty() && m.first != only) continue;
        bool in = point_in_polygon(m.second, x, y);
        double best = 1e30;
        int best_edge = 0;
        for (size_t i = 0; i < m.second.size(); ++i) {
            auto a = m.second[i];
            auto b = m.second[(i + 1) % m.second.size()];
            double d = point_segment_distance(x, y, a.first, a.second,
                                              b.first, b.second);
            if (d < best) { best = d; best_edge = static_cast<int>(i); }
        }
        if (in) containing.push_back(m.first);
        arr.push_back({{"mask", m.first},
                       {"inside", in},
                       {"signed_distance", in ? best : -best},
                       {"distance_to_edge", best},
                       {"nearest_edge", best_edge}});
    }
    if (arr.empty())
        return fail("mask_point_report: no mask named '" + only + "'");
    return ok("point [" + std::to_string(x) + ", " + std::to_string(y) +
                  "] inside " + std::to_string(containing.size()) + " masks",
              {{"point", {x, y}},
               {"masks", arr},
               {"containing", containing},
               {"model", "even-odd point-in-polygon; signed distance is "
                         "positive inside (depth to nearest edge), "
                         "negative outside, in normalized frame units, "
                         "stated"}});
}

TrackingDomainResult stabilization_solve_op(Scene& s, const json& op) {
    std::string err, suffix, into;
    bool replace = false;
    if (!str_field(op, "suffix", "_stabilized", suffix, err) ||
        !str_field(op, "into", "", into, err) ||
        !bool_field(op, "replace", false, replace, err))
        return fail("stabilization_solve: " + err);
    std::string name; json rec; std::vector<Trk> tracks; int malformed;
    TrackingDomainResult lerr;
    if (!load_record(s, op, "stabilization_solve", name, rec, tracks,
                     malformed, lerr))
        return lerr;
    std::string dest = into.empty() ? name + suffix : into;
    if (dest == name)
        return fail("stabilization_solve: destination equals source '" +
                    name + "'; declare a different 'into' or 'suffix'");
    if (s.seq.tracks.is_object() && s.seq.tracks.contains(dest) && !replace)
        return fail("stabilization_solve: record '" + dest +
                    "' already exists; pass replace to overwrite");
    // Per-frame median common-mode delta (same model as the report).
    std::map<int, std::vector<std::pair<double, double>>> deltas;
    int min_frame = 0;
    bool have_frame = false;
    for (const Trk& t : tracks) {
        std::vector<Pt> u = usable(t);
        for (const Pt& p : u) {
            if (!have_frame || p.frame < min_frame) min_frame = p.frame;
            have_frame = true;
        }
        for (size_t i = 1; i < u.size(); ++i)
            if (u[i].frame == u[i - 1].frame + 1)
                deltas[u[i].frame].push_back(
                    {u[i].x - u[i - 1].x, u[i].y - u[i - 1].y});
    }
    if (deltas.empty())
        return fail("stabilization_solve: no consecutive usable frame "
                    "pairs in '" + name + "'");
    std::map<int, std::pair<double, double>> cm;
    for (auto& kv : deltas) {
        std::vector<double> xs, ys;
        for (auto& d : kv.second) { xs.push_back(d.first); ys.push_back(d.second); }
        cm[kv.first] = {median(xs), median(ys)};
    }
    // Cumulative common-mode displacement anchored at min_frame.
    std::map<int, std::pair<double, double>> cumulative;
    double cx = 0, cy = 0;
    for (auto& kv : cm) {
        if (kv.first > min_frame) { cx += kv.second.first; cy += kv.second.second; }
        cumulative[kv.first] = {cx, cy};
    }
    auto correction = [&](int frame) {
        std::pair<double, double> c{0, 0};
        for (const auto& kv : cumulative) {
            if (kv.first > frame) break;
            c = kv.second;
        }
        return c;
    };
    double jb = 0, ja = 0;
    int nt = 0, corrected_points = 0;
    double max_correction = 0;
    std::vector<Trk> out_tracks = tracks;
    for (size_t ti = 0; ti < tracks.size(); ++ti) {
        std::vector<Pt> u_before = usable(tracks[ti]);
        if (u_before.size() >= 3) { jb += jitter(u_before); ++nt; }
        for (Pt& p : out_tracks[ti].pts) {
            auto c = correction(p.frame);
            p.x -= c.first;
            p.y -= c.second;
            max_correction = std::max(max_correction,
                                      std::hypot(c.first, c.second));
            ++corrected_points;
        }
        if (u_before.size() >= 3) ja += jitter(usable(out_tracks[ti]));
    }
    json dest_rec = rec;
    write_record(s, dest, dest_rec, out_tracks);
    double jitter_before = nt ? jb / nt : 0.0;
    double jitter_after = nt ? ja / nt : 0.0;
    return ok("stabilized '" + name + "' into '" + dest + "': jitter " +
                  std::to_string(jitter_before) + " -> " +
                  std::to_string(jitter_after),
              {{"track_record", name},
               {"into", dest},
               {"tracks", static_cast<int>(tracks.size())},
               {"corrected_points", corrected_points},
               {"common_mode_frames", static_cast<int>(cm.size())},
               {"anchor_frame", min_frame},
               {"max_correction_px", max_correction},
               {"jitter_before_px", jitter_before},
               {"jitter_after_px", jitter_after},
               {"model", "per-frame median translation common-mode, "
                         "cumulative displacement subtracted anchored at "
                         "the first usable frame (intentional pan is "
                         "removed with shake, stated); rotation/scale "
                         "not modelled; source record untouched"}});
}

TrackingDomainResult mask_simplify_solve_op(Scene& s, const json& op) {
    std::string err, name, into;
    double epsilon = 0.005, max_area_dev = 0.5;
    bool replace = false;
    if (!str_field(op, "mask", "", name, err) ||
        !str_field(op, "into", "", into, err) ||
        !num_field(op, "epsilon", 0.005, epsilon, err) ||
        !num_field(op, "max_area_deviation", 0.5, max_area_dev, err) ||
        !bool_field(op, "replace", false, replace, err))
        return fail("mask_simplify_solve: " + err);
    if (name.empty() || !s.seq.masks.is_object() ||
        !s.seq.masks.contains(name))
        return fail("mask_simplify_solve: no mask named '" + name + "'");
    if (epsilon <= 0)
        return fail("mask_simplify_solve: 'epsilon' must be > 0");
    if (max_area_dev < 0)
        return fail("mask_simplify_solve: 'max_area_deviation' must be >= 0");
    std::string dest = into.empty() ? name : into;
    if (dest != name && s.seq.masks.contains(dest) && !replace)
        return fail("mask_simplify_solve: mask '" + dest +
                    "' already exists; pass replace to overwrite");
    std::vector<std::pair<double, double>> poly;
    if (!polygon_of(s.seq.masks[name], poly) || poly.size() < 3)
        return fail("mask_simplify_solve: mask '" + name + "' is malformed");
    // Douglas-Peucker on the closed chain (first point repeated).
    std::vector<std::pair<double, double>> chain = poly;
    chain.push_back(poly.front());
    std::vector<char> keep(chain.size(), 0);
    keep[0] = 1;
    keep[keep.size() - 1] = 1;
    std::vector<std::pair<size_t, size_t>> stack{{0, chain.size() - 1}};
    while (!stack.empty()) {
        auto [lo, hi] = stack.back();
        stack.pop_back();
        if (hi <= lo + 1) continue;
        double best = -1;
        size_t best_i = lo;
        for (size_t i = lo + 1; i < hi; ++i) {
            double d = point_segment_distance(
                chain[i].first, chain[i].second, chain[lo].first,
                chain[lo].second, chain[hi].first, chain[hi].second);
            if (d > best) { best = d; best_i = i; }
        }
        if (best > epsilon) {
            keep[best_i] = 1;
            stack.push_back({lo, best_i});
            stack.push_back({best_i, hi});
        }
    }
    std::vector<std::pair<double, double>> simplified;
    for (size_t i = 0; i + 1 < chain.size(); ++i)
        if (keep[i]) simplified.push_back(chain[i]);
    if (simplified.size() < 3)
        return fail("mask_simplify_solve: epsilon " +
                    std::to_string(epsilon) + " collapses mask '" + name +
                    "' below 3 points; refused, mask unchanged");
    if (self_intersections(simplified) > 0)
        return fail("mask_simplify_solve: simplified mask '" + name +
                    "' self-intersects; refused, mask unchanged");
    double area_before = std::abs(signed_area(poly));
    double area_after = std::abs(signed_area(simplified));
    double rel_dev = area_before > 0
                         ? std::abs(area_after - area_before) / area_before
                         : 0.0;
    if (rel_dev > max_area_dev)
        return fail("mask_simplify_solve: area deviation " +
                    std::to_string(rel_dev) + " exceeds declared "
                    "max_area_deviation " + std::to_string(max_area_dev) +
                    "; refused, mask unchanged");
    double max_dev = 0;
    for (const auto& p : poly) {
        double best = 1e30;
        for (size_t i = 0; i < simplified.size(); ++i) {
            auto a = simplified[i];
            auto b = simplified[(i + 1) % simplified.size()];
            best = std::min(best, point_segment_distance(
                                      p.first, p.second, a.first, a.second,
                                      b.first, b.second));
        }
        max_dev = std::max(max_dev, best);
    }
    json pts = json::array();
    for (const auto& p : simplified) pts.push_back({p.first, p.second});
    json jm = s.seq.masks[name];
    jm["points"] = pts;
    s.seq.masks[dest] = jm;
    return ok("simplified mask '" + name + "' into '" + dest + "': " +
                  std::to_string(poly.size()) + " -> " +
                  std::to_string(simplified.size()) + " points",
              {{"mask", name},
               {"into", dest},
               {"epsilon", epsilon},
               {"points_before", static_cast<int>(poly.size())},
               {"points_after", static_cast<int>(simplified.size())},
               {"points_removed",
                static_cast<int>(poly.size() - simplified.size())},
               {"area_before", area_before},
               {"area_after", area_after},
               {"area_deviation", std::abs(area_after - area_before)},
               {"area_deviation_fraction", rel_dev},
               {"max_vertex_deviation", max_dev},
               {"model", "Douglas-Peucker on the closed polygon chain "
                         "anchored at the first vertex, epsilon in "
                         "normalized frame units; feather carried "
                         "unchanged, stated"}});
}

}  // namespace kiln
