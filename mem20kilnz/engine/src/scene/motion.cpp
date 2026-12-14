#include "motion.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {
namespace {

using nlohmann::json;

MotionResult fail(const std::string& m) {
    MotionResult r;
    r.ok = false;
    r.message = m;
    return r;
}
MotionResult ok(json data, const std::string& m = "") {
    MotionResult r;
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
bool boolean(const json& op, const char* k, bool d) {
    return op.contains(k) && op[k].is_boolean() ? op[k].get<bool>() : d;
}
double clampd(double v, double lo, double hi) {
    return std::max(lo, std::min(hi, v));
}
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
json v3(Vec3 v) { return {v.x, v.y, v.z}; }
const char* channel_name(Channel c) {
    return c == Channel::Location ? "location"
           : c == Channel::Rotation ? "rotation"
           : c == Channel::Scale ? "scale" : "weights";
}

constexpr int kMaxSpan = 10000;

Clip* resolve_clip(Scene& s, const json& op, const char* opn,
                   std::string& err, const char* field = "clip") {
    std::string name = str(op, field);
    if (name.empty() && std::string(field) == "clip") name = str(op, "name");
    if (!name.empty()) {
        for (auto& c : s.clips)
            if (c.name == name) return &c;
        err = std::string(opn) + ": no clip named '" + name + "'";
        return nullptr;
    }
    if (Clip* c = s.active()) return c;
    if (s.clips.size() == 1) return &s.clips[0];
    if (s.clips.empty())
        err = std::string(opn) + ": no clips exist (fix: clip_create + key)";
    else
        err = std::string(opn) + ": 'clip' is required (" +
              std::to_string(s.clips.size()) + " clips exist)";
    return nullptr;
}

bool check_span(const Clip& c, const char* opn, std::string& err) {
    if (c.tracks.empty()) {
        err = std::string(opn) + ": clip '" + c.name + "' has no tracks";
        return false;
    }
    if (c.end() - c.start() > kMaxSpan) {
        err = std::string(opn) + ": clip '" + c.name + "' spans " +
              std::to_string(c.end() - c.start()) + " frames, over the " +
              std::to_string(kMaxSpan) + " frame sampling cap";
        return false;
    }
    if (!(c.fps > 0.0f)) {
        err = std::string(opn) + ": clip '" + c.name + "' fps is not positive";
        return false;
    }
    return true;
}

// Sampled world positions per animated node, one entry per frame.
struct Series {
    std::string node;
    std::vector<Vec3> world;      // world position per frame
    std::vector<Vec3> location;   // sampled location channel (or rest)
    std::vector<Vec3> rotation;
    std::vector<Vec3> scale;
    bool has_location = false, has_rotation = false, has_scale = false;
};

Mat4 world_at(const Scene& s, int index,
              const std::map<std::string, AnimSample>& samples,
              std::map<int, Mat4>& cache) {
    auto it = cache.find(index);
    if (it != cache.end()) return it->second;
    const Node& n = s.nodes[static_cast<size_t>(index)];
    Vec3 t = n.translation, r = n.rotation_deg, sc = n.scale;
    auto sit = samples.find(n.name);
    if (sit != samples.end()) {
        if (sit->second.has_location) t = sit->second.location;
        if (sit->second.has_rotation) r = sit->second.rotation_deg;
        if (sit->second.has_scale) sc = sit->second.scale;
    }
    Mat4 local = trs(t, r, sc);
    if (n.type == NodeType::Bone)
        local = mul(local, trs(n.pose_loc, n.pose_rot, {1, 1, 1}));
    Mat4 w = local;
    if (n.parent >= 0 && n.parent != index &&
        n.parent < static_cast<int>(s.nodes.size()))
        w = mul(world_at(s, n.parent, samples, cache), local);
    cache[index] = w;
    return w;
}

std::vector<Series> sample_series(const Scene& s, const Clip& c) {
    std::vector<std::string> order;
    std::map<std::string, Series> by_node;
    for (const Track& t : c.tracks) {
        if (t.channel == Channel::Weights) continue;
        if (!by_node.count(t.node)) {
            order.push_back(t.node);
            by_node[t.node].node = t.node;
        }
        Series& sr = by_node[t.node];
        if (t.channel == Channel::Location) sr.has_location = true;
        if (t.channel == Channel::Rotation) sr.has_rotation = true;
        if (t.channel == Channel::Scale) sr.has_scale = true;
    }
    for (int f = c.start(); f <= c.end(); ++f) {
        std::vector<std::pair<std::string, AnimSample>> raw;
        sample_clip_full(c, f, raw);
        std::map<std::string, AnimSample> samples(raw.begin(), raw.end());
        std::map<int, Mat4> cache;
        for (const std::string& name : order) {
            Series& sr = by_node[name];
            int ni = s.find_node(name);
            Vec3 w{0, 0, 0};
            if (ni >= 0)
                w = transform_point(world_at(s, ni, samples, cache), {0, 0, 0});
            else if (samples.count(name) && samples[name].has_location)
                w = samples[name].location;
            sr.world.push_back(w);
            AnimSample a = samples.count(name) ? samples[name] : AnimSample{};
            sr.location.push_back(a.has_location ? a.location : w);
            sr.rotation.push_back(a.rotation_deg);
            sr.scale.push_back(a.scale);
        }
    }
    std::vector<Series> out;
    for (const std::string& name : order) out.push_back(by_node[name]);
    return out;
}

struct Stats {
    double mean = 0, max = 0, min = 0, cv = 0, sum = 0;
    size_t n = 0;
};
Stats stats_of(const std::vector<double>& v) {
    Stats st;
    st.n = v.size();
    if (v.empty()) return st;
    st.min = st.max = v[0];
    for (double x : v) {
        st.sum += x;
        st.min = std::min(st.min, x);
        st.max = std::max(st.max, x);
    }
    st.mean = st.sum / static_cast<double>(v.size());
    double var = 0;
    for (double x : v) var += (x - st.mean) * (x - st.mean);
    var /= static_cast<double>(v.size());
    st.cv = st.mean > 1e-12 ? std::sqrt(var) / st.mean : 0.0;
    return st;
}
std::vector<double> steps_of(const std::vector<Vec3>& p) {
    std::vector<double> out;
    for (size_t i = 1; i < p.size(); ++i)
        out.push_back(length(p[i] - p[i - 1]));
    return out;
}
double path_length(const std::vector<Vec3>& p) {
    double s = 0;
    for (double x : steps_of(p)) s += x;
    return s;
}

// Per-series motion metrics shared by reports/gate/audit/repair.
struct Metrics {
    double path = 0, chord = 0, arc_dev_max = 0, arc_dev_mean = 0;
    double spacing_cv = 0, spacing_mean = 0;
    double vel_max = 0, accel_max = 0, jerk_max = 0;
    double anticipation_ratio = 0, followthrough_ratio = 0;
    double loop_delta = 0, loop_vel_delta = 0;
    bool even_spacing = false;
};
Metrics metrics_of(const Series& sr, double fps) {
    Metrics m;
    const auto& p = sr.world;
    if (p.size() < 2) return m;
    m.path = path_length(p);
    m.chord = length(p.back() - p.front());
    Vec3 axis = m.chord > 1e-9 ? (p.back() - p.front()) / static_cast<float>(m.chord)
                               : Vec3{1, 0, 0};
    double dev_sum = 0;
    for (const Vec3& q : p) {
        Vec3 rel = q - p.front();
        double along = dot(rel, axis);
        double dev = length(rel - axis * static_cast<float>(along));
        m.arc_dev_max = std::max(m.arc_dev_max, dev);
        dev_sum += dev;
    }
    m.arc_dev_mean = dev_sum / static_cast<double>(p.size());
    Stats sp = stats_of(steps_of(p));
    m.spacing_cv = sp.cv;
    m.spacing_mean = sp.mean;
    m.even_spacing = p.size() >= 8 && sp.mean > 1e-6 && sp.cv < 0.05;
    std::vector<Vec3> vel, acc;
    for (size_t i = 1; i < p.size(); ++i)
        vel.push_back((p[i] - p[i - 1]) * static_cast<float>(fps));
    for (size_t i = 1; i < vel.size(); ++i)
        acc.push_back((vel[i] - vel[i - 1]) * static_cast<float>(fps));
    for (const Vec3& v : vel) m.vel_max = std::max(m.vel_max, (double)length(v));
    for (const Vec3& a : acc) m.accel_max = std::max(m.accel_max, (double)length(a));
    for (size_t i = 1; i < acc.size(); ++i)
        m.jerk_max = std::max(m.jerk_max,
                              (double)length(acc[i] - acc[i - 1]) * fps);
    if (m.chord > 1e-9) {
        size_t quarter = std::max<size_t>(1, p.size() / 4);
        double counter = 0, over = 0;
        for (size_t i = 0; i < quarter && i < p.size(); ++i)
            counter = std::max(counter, -(double)dot(p[i] - p.front(), axis));
        for (const Vec3& q : p)
            over = std::max(over, (double)dot(q - p.back(), axis));
        m.anticipation_ratio = counter / m.chord;
        m.followthrough_ratio = over / m.chord;
    }
    m.loop_delta = length(p.back() - p.front());
    if (vel.size() >= 2)
        m.loop_vel_delta = length(vel.back() - vel.front());
    return m;
}

json metrics_json(const Series& sr, const Metrics& m) {
    return {{"node", sr.node},
            {"path_length", m.path},
            {"chord_length", m.chord},
            {"arc_deviation_max", m.arc_dev_max},
            {"arc_deviation_mean", m.arc_dev_mean},
            {"spacing_cv", m.spacing_cv},
            {"spacing_mean", m.spacing_mean},
            {"even_spacing", m.even_spacing},
            {"velocity_max", m.vel_max},
            {"acceleration_max", m.accel_max},
            {"jerk_max", m.jerk_max},
            {"anticipation_ratio", m.anticipation_ratio},
            {"followthrough_ratio", m.followthrough_ratio},
            {"loop_delta", m.loop_delta},
            {"loop_velocity_delta", m.loop_vel_delta}};
}

struct Quality {
    double score = 1.0;
    json findings = json::array();
    json nodes = json::array();
};
Quality quality_of(const Scene& s, const Clip& c, const json& op) {
    Quality q;
    const double loop_tol = num(op, "loop_tolerance", 0.05);
    const double jerk_tol = num(op, "jerk_tolerance", 500.0);
    double penalty = 0;
    for (const Series& sr : sample_series(s, c)) {
        Metrics m = metrics_of(sr, c.fps);
        q.nodes.push_back(metrics_json(sr, m));
        if (m.even_spacing) {
            q.findings.push_back({{"kind", "even_spacing_robotic"},
                                  {"node", sr.node},
                                  {"spacing_cv", m.spacing_cv}});
            penalty += 0.15;
        }
        if (m.loop_delta > loop_tol) {
            q.findings.push_back({{"kind", "loop_seam"},
                                  {"node", sr.node},
                                  {"loop_delta", m.loop_delta},
                                  {"loop_velocity_delta", m.loop_vel_delta}});
            penalty += 0.2;
        }
        if (m.jerk_max > jerk_tol) {
            q.findings.push_back({{"kind", "jerk_spike"},
                                  {"node", sr.node},
                                  {"jerk_max", m.jerk_max}});
            penalty += 0.1;
        }
        if (m.path > 0.1 && m.arc_dev_max < 0.005 * m.path) {
            q.findings.push_back({{"kind", "no_arc"},
                                  {"node", sr.node},
                                  {"arc_deviation_max", m.arc_dev_max},
                                  {"path_length", m.path}});
            penalty += 0.05;
        }
    }
    q.score = clampd(1.0 - penalty, 0.0, 1.0);
    return q;
}

bool load_clip(Scene& s, const json& op, const char* opn, Clip*& clip,
               std::string& err) {
    clip = resolve_clip(s, op, opn, err);
    return clip && check_span(*clip, opn, err);
}

}  // namespace

MotionResult motion_quality_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_quality_report", c, err)) return fail(err);
    Quality q = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"fps", c->fps},
               {"frames", c->end() - c->start() + 1},
               {"quality_score", q.score},
               {"nodes", q.nodes}, {"findings", q.findings},
               {"finding_count", q.findings.size()},
               {"model", "sampled world positions per frame; score = 1 - "
                         "stated penalties (even spacing .15, loop seam .2, "
                         "jerk .1, no arc .05), clamped"}},
              "motion quality " + std::to_string(q.score));
}

MotionResult motion_arc_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_arc_report", c, err)) return fail(err);
    json nodes = json::array();
    for (const Series& sr : sample_series(s, *c)) {
        Metrics m = metrics_of(sr, c->fps);
        double angle_sum = 0, angle_max = 0; size_t angles = 0;
        for (size_t i = 1; i + 1 < sr.world.size(); ++i) {
            Vec3 a = sr.world[i] - sr.world[i - 1];
            Vec3 b = sr.world[i + 1] - sr.world[i];
            if (length(a) < 1e-9f || length(b) < 1e-9f) continue;
            double cosang = clampd(dot(normalize(a), normalize(b)), -1, 1);
            double deg = std::acos(cosang) * 180.0 / 3.141592653589793;
            angle_sum += deg; angle_max = std::max(angle_max, deg); ++angles;
        }
        nodes.push_back({{"node", sr.node},
                         {"path_length", m.path},
                         {"chord_length", m.chord},
                         {"arc_deviation_max", m.arc_dev_max},
                         {"arc_deviation_mean", m.arc_dev_mean},
                         {"straightness", m.path > 1e-9 ? m.chord / m.path : 1.0},
                         {"turn_angle_mean_deg", angles ? angle_sum / angles : 0.0},
                         {"turn_angle_max_deg", angle_max},
                         {"has_arc", m.arc_dev_max > 0.005 * std::max(m.path, 1e-9)}});
    }
    return ok({{"clip", c->name}, {"nodes", nodes}});
}

MotionResult motion_spacing_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_spacing_report", c, err)) return fail(err);
    json nodes = json::array();
    for (const Series& sr : sample_series(s, *c)) {
        std::vector<double> steps = steps_of(sr.world);
        Stats st = stats_of(steps);
        size_t third = std::max<size_t>(1, steps.size() / 3);
        auto mean_range = [&](size_t a, size_t b) {
            if (a >= b || a >= steps.size()) return 0.0;
            b = std::min(b, steps.size());
            double sum = 0;
            for (size_t i = a; i < b; ++i) sum += steps[i];
            return sum / static_cast<double>(b - a);
        };
        double head = mean_range(0, third), mid = mean_range(third, 2 * third),
               tail = mean_range(2 * third, steps.size());
        nodes.push_back({{"node", sr.node},
                         {"spacing_mean", st.mean}, {"spacing_min", st.min},
                         {"spacing_max", st.max}, {"spacing_cv", st.cv},
                         {"even_spacing", metrics_of(sr, c->fps).even_spacing},
                         {"head_speed", head}, {"mid_speed", mid},
                         {"tail_speed", tail},
                         {"ease_ratio", mid > 1e-9 ? (head + tail) / (2 * mid) : 1.0},
                         {"steps", steps}});
    }
    return ok({{"clip", c->name}, {"nodes", nodes},
               {"model", "per-frame world step lengths; even_spacing = "
                         "CV<0.05 over >=8 frames with real travel"}});
}

MotionResult motion_velocity_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_velocity_report", c, err)) return fail(err);
    json nodes = json::array();
    for (const Series& sr : sample_series(s, *c)) {
        std::vector<double> speeds;
        int peak_frame = c->start();
        for (size_t i = 1; i < sr.world.size(); ++i) {
            double v = length(sr.world[i] - sr.world[i - 1]) * c->fps;
            speeds.push_back(v);
            if (v >= (speeds.empty() ? 0 : *std::max_element(speeds.begin(), speeds.end())))
                peak_frame = c->start() + static_cast<int>(i);
        }
        Stats st = stats_of(speeds);
        nodes.push_back({{"node", sr.node}, {"speed_mean", st.mean},
                         {"speed_max", st.max}, {"speed_min", st.min},
                         {"speed_cv", st.cv}, {"peak_frame", peak_frame},
                         {"units", "world units/second"}});
    }
    return ok({{"clip", c->name}, {"fps", c->fps}, {"nodes", nodes}});
}

MotionResult motion_acceleration_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_acceleration_report", c, err)) return fail(err);
    json nodes = json::array();
    for (const Series& sr : sample_series(s, *c)) {
        Metrics m = metrics_of(sr, c->fps);
        nodes.push_back({{"node", sr.node},
                         {"acceleration_max", m.accel_max},
                         {"jerk_max", m.jerk_max},
                         {"velocity_max", m.vel_max},
                         {"units", "world units/second^2 and /second^3"}});
    }
    return ok({{"clip", c->name}, {"fps", c->fps}, {"nodes", nodes}});
}

MotionResult motion_anticipation_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_anticipation_report", c, err)) return fail(err);
    json nodes = json::array();
    for (const Series& sr : sample_series(s, *c)) {
        Metrics m = metrics_of(sr, c->fps);
        nodes.push_back({{"node", sr.node},
                         {"anticipation_ratio", m.anticipation_ratio},
                         {"has_anticipation", m.anticipation_ratio > 0.02},
                         {"net_displacement", m.chord},
                         {"model", "max counter-displacement opposite net "
                                   "direction in first quarter / net"}});
    }
    return ok({{"clip", c->name}, {"nodes", nodes}});
}

MotionResult motion_followthrough_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_followthrough_report", c, err)) return fail(err);
    json nodes = json::array();
    for (const Series& sr : sample_series(s, *c)) {
        Metrics m = metrics_of(sr, c->fps);
        // Settle: frames after last excursion >2% of chord from final.
        int settle = 0;
        if (m.chord > 1e-9) {
            for (size_t i = sr.world.size(); i-- > 0;) {
                if (length(sr.world[i] - sr.world.back()) > 0.02 * m.chord) {
                    settle = static_cast<int>(sr.world.size() - 1 - i);
                    break;
                }
            }
        }
        nodes.push_back({{"node", sr.node},
                         {"followthrough_ratio", m.followthrough_ratio},
                         {"has_followthrough", m.followthrough_ratio > 0.02},
                         {"settle_frames", settle},
                         {"net_displacement", m.chord}});
    }
    return ok({{"clip", c->name}, {"nodes", nodes}});
}

namespace {

struct ContactInfo {
    std::string node;
    json intervals = json::array();
    double slide_total = 0, slide_max_speed = 0;
    int contact_frames = 0;
};
std::vector<Series> foot_series(const Scene& s, const Clip& c, const json& op,
                                std::string& err, const char* opn) {
    std::string target = str(op, "target");
    if (target.empty()) target = str(op, "foot");
    if (target.empty()) target = str(op, "node");
    std::vector<Series> all = sample_series(s, c);
    std::vector<Series> out;
    for (const Series& sr : all) {
        if (!target.empty()) {
            if (sr.node == target) out.push_back(sr);
        } else if (lower(sr.node).find("foot") != std::string::npos) {
            out.push_back(sr);
        }
    }
    if (out.empty()) {
        if (!target.empty())
            err = std::string(opn) + ": clip '" + c.name +
                  "' has no animated node '" + target + "'";
        else
            err = std::string(opn) + ": no node with 'foot' in its name is "
                  "animated by clip '" + c.name +
                  "' (fix: pass target=<node>)";
    }
    return out;
}
ContactInfo contact_of(const Series& sr, const Clip& c, double ground,
                       double threshold) {
    ContactInfo ci;
    ci.node = sr.node;
    int run_start = -1;
    double run_slide = 0;
    auto close_run = [&](int end_idx) {
        if (run_start < 0) return;
        ci.intervals.push_back(
            {{"start_frame", c.start() + run_start},
             {"end_frame", c.start() + end_idx},
             {"frames", end_idx - run_start + 1},
             {"slide_distance", run_slide}});
        run_start = -1;
        run_slide = 0;
    };
    for (size_t i = 0; i < sr.world.size(); ++i) {
        bool contact = sr.world[i].y <= ground + threshold;
        if (contact) {
            ++ci.contact_frames;
            if (run_start < 0) run_start = static_cast<int>(i);
            if (i > 0 && sr.world[i - 1].y <= ground + threshold) {
                double dx = sr.world[i].x - sr.world[i - 1].x;
                double dz = sr.world[i].z - sr.world[i - 1].z;
                double d = std::sqrt(dx * dx + dz * dz);
                run_slide += d;
                ci.slide_total += d;
                ci.slide_max_speed =
                    std::max(ci.slide_max_speed, d * c.fps);
            }
        } else {
            close_run(static_cast<int>(i) - 1);
        }
    }
    close_run(static_cast<int>(sr.world.size()) - 1);
    return ci;
}
json contact_json(const ContactInfo& ci, double ground, double threshold) {
    return {{"node", ci.node},
            {"contact_frames", ci.contact_frames},
            {"intervals", ci.intervals},
            {"slide_total", ci.slide_total},
            {"slide_max_speed", ci.slide_max_speed},
            {"ground_y", ground},
            {"contact_threshold", threshold},
            {"sliding", ci.slide_total > 0.01}};
}

}  // namespace

MotionResult foot_slide_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "foot_slide_report", c, err)) return fail(err);
    double ground = num(op, "ground_y", num(op, "ground", 0.0));
    double threshold = num(op, "contact_threshold", 0.03);
    if (!(threshold >= 0))
        return fail("foot_slide_report: contact_threshold must be >= 0");
    auto feet = foot_series(s, *c, op, err, "foot_slide_report");
    if (!err.empty()) return fail(err);
    json nodes = json::array();
    double worst = 0;
    for (const Series& sr : feet) {
        ContactInfo ci = contact_of(sr, *c, ground, threshold);
        worst = std::max(worst, ci.slide_total);
        nodes.push_back(contact_json(ci, ground, threshold));
    }
    return ok({{"clip", c->name}, {"nodes", nodes},
               {"slide_worst", worst},
               {"model", "world-space contact (y<=ground+threshold); slide "
                         "= horizontal path length while in contact; "
                         "generic node tracks, rig_foot_slide is the rig "
                         "root-shift repair"}},
              worst > 0.01 ? "foot slide detected" : "no foot slide");
}

MotionResult foot_contact_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "foot_contact_report", c, err)) return fail(err);
    double ground = num(op, "ground_y", num(op, "ground", 0.0));
    double threshold = num(op, "contact_threshold", 0.03);
    auto feet = foot_series(s, *c, op, err, "foot_contact_report");
    if (!err.empty()) return fail(err);
    json nodes = json::array();
    int total_frames = c->end() - c->start() + 1;
    for (const Series& sr : feet) {
        ContactInfo ci = contact_of(sr, *c, ground, threshold);
        double lift_max = 0;
        for (const Vec3& p : sr.world)
            lift_max = std::max(lift_max, (double)p.y - ground);
        json j = contact_json(ci, ground, threshold);
        j["contact_fraction"] =
            total_frames ? (double)ci.contact_frames / total_frames : 0.0;
        j["lift_max"] = lift_max;
        j["duty_factor"] = j["contact_fraction"];
        nodes.push_back(j);
    }
    return ok({{"clip", c->name}, {"frames", total_frames}, {"nodes", nodes}});
}

MotionResult loop_quality_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "loop_quality_report", c, err)) return fail(err);
    double tol = num(op, "tolerance", 0.05);
    json nodes = json::array();
    double worst = 0;
    for (const Series& sr : sample_series(s, *c)) {
        Metrics m = metrics_of(sr, c->fps);
        worst = std::max(worst, m.loop_delta);
        nodes.push_back({{"node", sr.node},
                         {"loop_delta", m.loop_delta},
                         {"loop_velocity_delta", m.loop_vel_delta},
                         {"seamless", m.loop_delta <= tol},
                         {"start", v3(sr.world.front())},
                         {"end", v3(sr.world.back())}});
    }
    return ok({{"clip", c->name}, {"nodes", nodes},
               {"loop_delta_worst", worst}, {"tolerance", tol},
               {"seamless", worst <= tol}});
}

MotionResult loop_seam_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "loop_seam_report", c, err)) return fail(err);
    json tracks = json::array();
    double worst = 0;
    for (const Track& t : c->tracks) {
        if (t.keys.size() < 2) continue;
        double delta = length(t.keys.back().value - t.keys.front().value);
        worst = std::max(worst, delta);
        tracks.push_back({{"node", t.node},
                          {"channel", channel_name(t.channel)},
                          {"keys", t.keys.size()},
                          {"first_frame", t.keys.front().frame},
                          {"last_frame", t.keys.back().frame},
                          {"value_delta", delta},
                          {"first_value", v3(t.keys.front().value)},
                          {"last_value", v3(t.keys.back().value)}});
    }
    if (tracks.empty())
        return fail("loop_seam_report: clip '" + c->name +
                    "' has no track with >=2 keys");
    return ok({{"clip", c->name}, {"tracks", tracks},
               {"value_delta_worst", worst}});
}

namespace {

json compare_clips(const Scene& s, const Clip& a, const Clip& b,
                   double& score_out,
                   const std::map<std::string, std::string>& name_map = {}) {
    auto sa = sample_series(s, a);
    auto sb = sample_series(s, b);
    std::map<std::string, const Series*> bmap;
    for (const Series& sr : sb) bmap[sr.node] = &sr;
    json nodes = json::array();
    json missing = json::array();
    double dev_sum = 0;
    size_t compared = 0;
    size_t frames = std::min(
        sa.empty() ? size_t(0) : sa[0].world.size(),
        sb.empty() ? size_t(0) : sb[0].world.size());
    for (const Series& sr : sa) {
        std::string want = sr.node;
        auto mit = name_map.find(sr.node);
        if (mit != name_map.end()) want = mit->second;
        auto it = bmap.find(want);
        if (it == bmap.end()) { missing.push_back(sr.node); continue; }
        double dev_max = 0, dev_mean = 0;
        size_t n = std::min(frames, std::min(sr.world.size(),
                                             it->second->world.size()));
        for (size_t i = 0; i < n; ++i) {
            double d = length(sr.world[i] - it->second->world[i]);
            dev_max = std::max(dev_max, d);
            dev_mean += d;
        }
        dev_mean = n ? dev_mean / static_cast<double>(n) : 0;
        double range = std::max(path_length(sr.world), 1e-9);
        double normalized = dev_mean / range;
        dev_sum += normalized;
        ++compared;
        nodes.push_back({{"node", sr.node},
                         {"deviation_mean", dev_mean},
                         {"deviation_max", dev_max},
                         {"deviation_normalized", normalized},
                         {"source_path_length", range}});
    }
    score_out = compared ? clampd(1.0 - dev_sum / compared, 0.0, 1.0) : 0.0;
    return {{"nodes", nodes}, {"missing_in_target", missing},
            {"compared_nodes", compared}, {"frames_compared", frames}};
}

}  // namespace

MotionResult retarget_fidelity_report_op(Scene& s, const json& op) {
    Clip* src; std::string err;
    if (!load_clip(s, op, "retarget_fidelity_report", src, err)) return fail(err);
    std::string target_name = str(op, "target_clip");
    if (target_name.empty()) target_name = str(op, "other");
    if (target_name.empty())
        return fail("retarget_fidelity_report: 'target_clip' is required "
                    "(the retargeted clip to score against 'clip')");
    Clip* dst = nullptr;
    for (auto& c : s.clips)
        if (c.name == target_name) dst = &c;
    if (!dst)
        return fail("retarget_fidelity_report: no clip named '" +
                    target_name + "'");
    if (!check_span(*dst, "retarget_fidelity_report", err)) return fail(err);
    double score = 0;
    json cmp = compare_clips(s, *src, *dst, score);
    cmp["clip"] = src->name;
    cmp["target_clip"] = dst->name;
    cmp["fidelity_score"] = score;
    cmp["model"] = "sampled world deviation over common nodes, normalized "
                   "by source path length; missing nodes named, score 0 "
                   "when nothing is comparable";
    return ok(cmp, "retarget fidelity " + std::to_string(score));
}

MotionResult motion_compare_op(Scene& s, const json& op) {
    Clip* a; std::string err;
    if (!load_clip(s, op, "motion_compare", a, err)) return fail(err);
    std::string other_name = str(op, "other");
    if (other_name.empty()) other_name = str(op, "target_clip");
    if (other_name.empty())
        return fail("motion_compare: 'other' clip name is required");
    Clip* b = nullptr;
    for (auto& c : s.clips)
        if (c.name == other_name) b = &c;
    if (!b) return fail("motion_compare: no clip named '" + other_name + "'");
    double score = 0;
    json cmp = compare_clips(s, *a, *b, score);
    cmp["clip"] = a->name;
    cmp["other"] = b->name;
    cmp["similarity_score"] = score;
    return ok(cmp);
}

MotionResult timing_chart_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "timing_chart_report", c, err)) return fail(err);
    json tracks = json::array();
    bool any_robotic = false;
    for (const Track& t : c->tracks) {
        if (t.keys.size() < 2) continue;
        std::vector<double> intervals, spacings;
        json keys = json::array();
        int holds = 0;
        for (size_t i = 0; i < t.keys.size(); ++i) {
            keys.push_back({{"frame", t.keys[i].frame},
                            {"value", v3(t.keys[i].value)}});
            if (i > 0) {
                intervals.push_back(t.keys[i].frame - t.keys[i - 1].frame);
                double d = length(t.keys[i].value - t.keys[i - 1].value);
                spacings.push_back(d);
                if (d < 1e-6 && intervals.back() >= 3) ++holds;
            }
        }
        Stats iv = stats_of(intervals), sp = stats_of(spacings);
        bool robotic = t.keys.size() >= 5 && sp.mean > 1e-6 &&
                       iv.cv < 0.05 && sp.cv < 0.05;
        any_robotic = any_robotic || robotic;
        tracks.push_back({{"node", t.node},
                          {"channel", channel_name(t.channel)},
                          {"keys", keys},
                          {"key_count", t.keys.size()},
                          {"interval_mean", iv.mean},
                          {"interval_cv", iv.cv},
                          {"key_spacing_mean", sp.mean},
                          {"key_spacing_cv", sp.cv},
                          {"holds", holds},
                          {"even_spacing_robotic", robotic}});
    }
    if (tracks.empty())
        return fail("timing_chart_report: clip '" + c->name +
                    "' has no track with >=2 keys");
    return ok({{"clip", c->name}, {"fps", c->fps}, {"tracks", tracks},
               {"even_spacing_robotic", any_robotic},
               {"model", "robotic = >=5 keys with interval CV and key "
                         "spacing CV both <0.05 (metronome timing)"}});
}

MotionResult motion_hold_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_hold_report", c, err)) return fail(err);
    double speed_tol = num(op, "speed_tolerance", 0.01);
    json nodes = json::array();
    for (const Series& sr : sample_series(s, *c)) {
        json holds = json::array();
        int run = -1;
        for (size_t i = 1; i <= sr.world.size(); ++i) {
            bool still = i < sr.world.size() &&
                         length(sr.world[i] - sr.world[i - 1]) * c->fps <=
                             speed_tol;
            if (still && run < 0) run = static_cast<int>(i) - 1;
            if (!still && run >= 0) {
                int end = static_cast<int>(i) - 1;
                if (end - run >= 2)
                    holds.push_back({{"start_frame", c->start() + run},
                                     {"end_frame", c->start() + end},
                                     {"frames", end - run + 1}});
                run = -1;
            }
        }
        nodes.push_back({{"node", sr.node}, {"holds", holds},
                         {"hold_count", holds.size()}});
    }
    return ok({{"clip", c->name}, {"speed_tolerance", speed_tol},
               {"nodes", nodes}});
}

MotionResult motion_symmetry_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_symmetry_report", c, err)) return fail(err);
    auto series = sample_series(s, *c);
    std::map<std::string, const Series*> by_name;
    for (const Series& sr : series) by_name[sr.node] = &sr;
    auto partner = [](const std::string& n) -> std::string {
        const std::pair<std::string, std::string> swaps[] = {
            {".L", ".R"}, {"_L", "_R"}, {"Left", "Right"}, {"left", "right"}};
        for (const auto& sw : swaps) {
            size_t pos = n.rfind(sw.first);
            if (pos != std::string::npos)
                return n.substr(0, pos) + sw.second +
                       n.substr(pos + sw.first.size());
        }
        return "";
    };
    json pairs = json::array();
    std::set<std::string> done;
    for (const Series& sr : series) {
        std::string p = partner(sr.node);
        if (p.empty() || !by_name.count(p) || done.count(sr.node)) continue;
        done.insert(sr.node);
        done.insert(p);
        const Series& other = *by_name[p];
        std::vector<double> sa = steps_of(sr.world), sb = steps_of(other.world);
        size_t n = std::min(sa.size(), sb.size());
        int best_lag = 0;
        double best_corr = -2;
        for (int lag = -12; lag <= 12; ++lag) {
            double num_sum = 0, da = 0, db = 0;
            for (size_t i = 0; i < n; ++i) {
                long j = static_cast<long>(i) + lag;
                if (j < 0 || j >= static_cast<long>(n)) continue;
                num_sum += sa[i] * sb[static_cast<size_t>(j)];
                da += sa[i] * sa[i];
                db += sb[static_cast<size_t>(j)] * sb[static_cast<size_t>(j)];
            }
            double corr = (da > 1e-12 && db > 1e-12)
                              ? num_sum / std::sqrt(da * db) : 0.0;
            if (corr > best_corr) { best_corr = corr; best_lag = lag; }
        }
        double pa = path_length(sr.world), pb = path_length(other.world);
        pairs.push_back({{"left", sr.node}, {"right", p},
                         {"phase_lag_frames", best_lag},
                         {"speed_correlation", best_corr},
                         {"path_left", pa}, {"path_right", pb},
                         {"amplitude_ratio", pa > 1e-9 ? pb / pa : 0.0}});
    }
    if (pairs.empty())
        return fail("motion_symmetry_report: clip '" + c->name +
                    "' has no L/R node pair (.L/.R, _L/_R, Left/Right)");
    return ok({{"clip", c->name}, {"pairs", pairs},
               {"model", "speed-series cross-correlation, lag search "
                         "+/-12 frames"}});
}

MotionResult motion_energy_report_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_energy_report", c, err)) return fail(err);
    json nodes = json::array();
    double total = 0;
    for (const Series& sr : sample_series(s, *c)) {
        std::vector<double> energy;
        for (size_t i = 1; i < sr.world.size(); ++i) {
            double v = length(sr.world[i] - sr.world[i - 1]) * c->fps;
            energy.push_back(0.5 * v * v);
        }
        Stats st = stats_of(energy);
        total += st.mean;
        nodes.push_back({{"node", sr.node}, {"energy_mean", st.mean},
                         {"energy_peak", st.max}, {"energy_cv", st.cv}});
    }
    return ok({{"clip", c->name}, {"nodes", nodes},
               {"energy_total_mean", total},
               {"model", "unit-mass kinetic proxy 0.5|v|^2 per node, "
                         "not joules"}});
}

MotionResult motion_audit_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_audit", c, err)) return fail(err);
    Quality q = quality_of(s, *c, op);
    double ground = num(op, "ground_y", 0.0);
    double threshold = num(op, "contact_threshold", 0.03);
    std::string ferr;
    double slide_worst = 0;
    for (const Series& sr : foot_series(s, *c, op, ferr, "motion_audit")) {
        ContactInfo ci = contact_of(sr, *c, ground, threshold);
        slide_worst = std::max(slide_worst, ci.slide_total);
        if (ci.slide_total > 0.01)
            q.findings.push_back({{"kind", "foot_slide"},
                                  {"node", sr.node},
                                  {"slide_total", ci.slide_total}});
    }
    return ok({{"clip", c->name}, {"quality_score", q.score},
               {"nodes", q.nodes}, {"findings", q.findings},
               {"finding_count", q.findings.size()},
               {"foot_slide_worst", slide_worst},
               {"tracks", c->track_count()}, {"keys", c->key_count()},
               {"frames", c->end() - c->start() + 1}, {"fps", c->fps}});
}

MotionResult motion_gate_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_gate", c, err)) return fail(err);
    double min_score = num(op, "min_score", 0.8);
    if (!(min_score >= 0 && min_score <= 1))
        return fail("motion_gate: min_score must be in [0,1]");
    Quality q = quality_of(s, *c, op);
    bool pass = q.score >= min_score;
    return ok({{"clip", c->name}, {"pass", pass},
               {"quality_score", q.score}, {"min_score", min_score},
               {"findings", q.findings},
               {"finding_count", q.findings.size()}},
              pass ? "motion gate pass" : "motion gate FAIL");
}

namespace {

Track* find_track(Clip& c, const std::string& node, Channel ch) {
    for (auto& t : c.tracks)
        if (t.node == node && t.channel == ch) return &t;
    return nullptr;
}
// Insert or replace a key at frame (linear interp, ease none).
void upsert_key(Track& t, int frame, Vec3 value) {
    for (auto& k : t.keys) {
        if (k.frame == frame) {
            k.value = value;
            k.in_tan = {0, 0, 0};
            k.out_tan = {0, 0, 0};
            return;
        }
    }
    Keyframe k;
    k.frame = frame;
    k.value = value;
    k.interp = Interp::Linear;
    t.keys.push_back(k);
    std::sort(t.keys.begin(), t.keys.end(),
              [](const Keyframe& a, const Keyframe& b) {
                  return a.frame < b.frame;
              });
}
// Sampled channel values for one track via a one-track clip.
std::vector<Vec3> track_samples(const Clip& c, const Track& t) {
    Clip one;
    one.name = c.name;
    one.fps = c.fps;
    one.tracks = {t};
    std::vector<Vec3> out;
    for (int f = c.start(); f <= c.end(); ++f) {
        std::vector<std::pair<std::string, AnimSample>> raw;
        sample_clip_full(one, f, raw);
        Vec3 v{0, 0, 0};
        if (!raw.empty()) {
            const AnimSample& a = raw[0].second;
            v = t.channel == Channel::Location ? a.location
                : t.channel == Channel::Rotation ? a.rotation_deg : a.scale;
        }
        out.push_back(v);
    }
    return out;
}
std::string target_node(const json& op) {
    std::string t = str(op, "target");
    if (t.empty()) t = str(op, "node");
    return t;
}

}  // namespace

MotionResult motion_smooth_repair_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_smooth_repair", c, err)) return fail(err);
    int window = static_cast<int>(num(op, "window", 5));
    if (window < 3 || window % 2 == 0 || window > 31)
        return fail("motion_smooth_repair: window must be odd, 3..31");
    std::string target = target_node(op);
    Quality before = quality_of(s, *c, op);
    int baked = 0;
    for (auto& t : c->tracks) {
        if (t.channel == Channel::Weights) continue;
        if (!target.empty() && t.node != target) continue;
        std::vector<Vec3> vals = track_samples(*c, t);
        if (vals.size() < 3) continue;
        std::vector<Vec3> smooth = vals;
        int half = window / 2;
        for (size_t i = 0; i < vals.size(); ++i) {
            Vec3 sum{0, 0, 0};
            int n = 0;
            for (int j = -half; j <= half; ++j) {
                long idx = static_cast<long>(i) + j;
                if (idx < 0 || idx >= static_cast<long>(vals.size())) continue;
                sum += vals[static_cast<size_t>(idx)];
                ++n;
            }
            smooth[i] = sum / static_cast<float>(n);
        }
        smooth.front() = vals.front();
        smooth.back() = vals.back();
        t.keys.clear();
        for (size_t i = 0; i < smooth.size(); ++i) {
            Keyframe k;
            k.frame = c->start() + static_cast<int>(i);
            k.value = smooth[i];
            k.interp = Interp::Linear;
            t.keys.push_back(k);
        }
        ++baked;
    }
    if (baked == 0)
        return fail("motion_smooth_repair: no track matched" +
                    (target.empty() ? std::string("")
                                    : " target '" + target + "'"));
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"window", window},
               {"tracks_baked", baked},
               {"before", {{"quality_score", before.score},
                           {"findings", before.findings}}},
               {"after", {{"quality_score", after.score},
                          {"findings", after.findings}}},
               {"model", "moving-average bake at every frame, endpoints "
                         "preserved exactly"}});
}

MotionResult motion_arc_repair_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_arc_repair", c, err)) return fail(err);
    double amount = num(op, "amount", 0.15);
    if (!(amount > 0 && amount <= 1))
        return fail("motion_arc_repair: amount must be in (0,1] "
                    "(fraction of chord length)");
    std::string target = target_node(op);
    Quality before = quality_of(s, *c, op);
    int lifted = 0;
    for (auto& t : c->tracks) {
        if (t.channel != Channel::Location || t.keys.size() < 2) continue;
        if (!target.empty() && t.node != target) continue;
        Vec3 a = t.keys.front().value, b = t.keys.back().value;
        double chord = length(b - a);
        if (chord < 1e-9) continue;
        int start = t.keys.front().frame, end = t.keys.back().frame;
        if (end - start < 2) continue;
        // Lift sampled mid-path along +Y by amount*chord*sin(pi*u),
        // baked at every frame so the arc is real geometry of motion.
        std::vector<Vec3> vals = track_samples(*c, t);
        t.keys.clear();
        for (size_t i = 0; i < vals.size(); ++i) {
            double u = vals.size() > 1
                           ? (double)i / (double)(vals.size() - 1) : 0;
            Vec3 v = vals[i];
            v.y += static_cast<float>(amount * chord *
                                      std::sin(3.141592653589793 * u));
            Keyframe k;
            k.frame = c->start() + static_cast<int>(i);
            k.value = v;
            k.interp = Interp::Linear;
            t.keys.push_back(k);
        }
        ++lifted;
    }
    if (lifted == 0)
        return fail("motion_arc_repair: no location track with travel "
                    "matched" +
                    (target.empty() ? std::string("")
                                    : " target '" + target + "'"));
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"amount", amount},
               {"tracks_lifted", lifted},
               {"before", {{"quality_score", before.score},
                           {"nodes", before.nodes}}},
               {"after", {{"quality_score", after.score},
                          {"nodes", after.nodes}}}});
}

MotionResult motion_spacing_repair_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_spacing_repair", c, err)) return fail(err);
    std::string ease_name_in = str(op, "ease", "sine_inout");
    Ease ease;
    if (!parse_ease(ease_name_in, ease) || ease == Ease::None)
        return fail("motion_spacing_repair: unknown or none easing '" +
                    ease_name_in + "' (fix: sine_inout, cubic_inout, ...)");
    Quality before = quality_of(s, *c, op);
    int segments = 0;
    for (auto& t : c->tracks) {
        if (t.channel == Channel::Weights) continue;
        for (size_t i = 0; i + 1 < t.keys.size(); ++i) {
            t.keys[i].ease = ease;
            if (t.keys[i].interp == Interp::Step)
                t.keys[i].interp = Interp::Linear;
            ++segments;
        }
    }
    if (segments == 0)
        return fail("motion_spacing_repair: clip '" + c->name +
                    "' has no segment to ease");
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"ease", ease_name(ease)},
               {"segments_eased", segments},
               {"before", {{"quality_score", before.score},
                           {"nodes", before.nodes}}},
               {"after", {{"quality_score", after.score},
                          {"nodes", after.nodes}}}});
}

MotionResult motion_ease_apply_op(Scene& s, const json& op) {
    // Same mechanism as spacing repair, named for direct authoring;
    // ease "none" is allowed here (removing easing is authoring).
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_ease_apply", c, err)) return fail(err);
    std::string ease_name_in = str(op, "ease");
    if (ease_name_in.empty())
        return fail("motion_ease_apply: 'ease' is required");
    Ease ease;
    if (!parse_ease(ease_name_in, ease))
        return fail("motion_ease_apply: unknown easing '" + ease_name_in + "'");
    std::string target = target_node(op);
    int segments = 0;
    for (auto& t : c->tracks) {
        if (t.channel == Channel::Weights) continue;
        if (!target.empty() && t.node != target) continue;
        for (size_t i = 0; i + 1 < t.keys.size(); ++i) {
            t.keys[i].ease = ease;
            ++segments;
        }
    }
    if (segments == 0)
        return fail("motion_ease_apply: no segment matched");
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"ease", ease_name(ease)},
               {"segments_eased", segments},
               {"after", {{"quality_score", after.score},
                          {"nodes", after.nodes}}}});
}

MotionResult motion_anticipation_add_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_anticipation_add", c, err)) return fail(err);
    double amount = num(op, "amount", 0.1);
    int frames = static_cast<int>(num(op, "frames", 4));
    if (!(amount > 0 && amount <= 0.5))
        return fail("motion_anticipation_add: amount must be in (0,0.5]");
    if (frames < 1 || frames > 240)
        return fail("motion_anticipation_add: frames must be in [1,240]");
    std::string target = target_node(op);
    int start = c->start();
    int added = 0;
    for (auto& t : c->tracks) {
        if (t.channel != Channel::Location || t.keys.size() < 2) continue;
        if (!target.empty() && t.node != target) continue;
        Vec3 dir = t.keys.back().value - t.keys.front().value;
        double chord = length(dir);
        if (chord < 1e-9) continue;
        Vec3 counter = t.keys.front().value -
                       dir / static_cast<float>(chord) *
                           static_cast<float>(amount * chord);
        Vec3 first_value = t.keys.front().value;
        for (auto& k : t.keys)
            if (k.frame > start) k.frame += 2 * frames;
        upsert_key(t, start + frames, counter);
        upsert_key(t, start + 2 * frames, first_value);
        ++added;
    }
    if (added == 0)
        return fail("motion_anticipation_add: no location track with "
                    "travel matched");
    // Shift non-location tracks too so the clip stays in sync.
    for (auto& t : c->tracks) {
        if (t.channel == Channel::Location) continue;
        if (!target.empty() && t.node != target) continue;
        for (auto& k : t.keys)
            if (k.frame > start) k.frame += 2 * frames;
    }
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"amount", amount}, {"frames", frames},
               {"tracks", added},
               {"after", {{"quality_score", after.score},
                          {"nodes", after.nodes}}},
               {"model", "counter-move dip inserted after the first "
                         "key, later keys shifted to stay in sync"}});
}

MotionResult motion_followthrough_add_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_followthrough_add", c, err)) return fail(err);
    double amount = num(op, "amount", 0.08);
    int frames = static_cast<int>(num(op, "frames", 4));
    if (!(amount > 0 && amount <= 0.5))
        return fail("motion_followthrough_add: amount must be in (0,0.5]");
    if (frames < 1 || frames > 240)
        return fail("motion_followthrough_add: frames must be in [1,240]");
    std::string target = target_node(op);
    int end = c->end();
    int added = 0;
    for (auto& t : c->tracks) {
        if (t.channel != Channel::Location || t.keys.size() < 2) continue;
        if (!target.empty() && t.node != target) continue;
        Vec3 dir = t.keys.back().value - t.keys.front().value;
        double chord = length(dir);
        if (chord < 1e-9) continue;
        Vec3 over = t.keys.back().value +
                    dir / static_cast<float>(chord) *
                        static_cast<float>(amount * chord);
        Vec3 settle = t.keys.back().value;
        upsert_key(t, end + frames, over);
        upsert_key(t, end + 2 * frames, settle);
        ++added;
    }
    if (added == 0)
        return fail("motion_followthrough_add: no location track with "
                    "travel matched");
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"amount", amount}, {"frames", frames},
               {"tracks", added},
               {"after", {{"quality_score", after.score},
                          {"nodes", after.nodes}}}});
}

MotionResult foot_slide_repair_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "foot_slide_repair", c, err)) return fail(err);
    double ground = num(op, "ground_y", num(op, "ground", 0.0));
    double threshold = num(op, "contact_threshold", 0.03);
    auto feet = foot_series(s, *c, op, err, "foot_slide_repair");
    if (!err.empty()) return fail(err);
    json before_nodes = json::array(), after_nodes = json::array();
    int pinned = 0;
    for (const Series& sr : feet) {
        ContactInfo ci = contact_of(sr, *c, ground, threshold);
        before_nodes.push_back(contact_json(ci, ground, threshold));
        Track* t = find_track(*c, sr.node, Channel::Location);
        if (!t)
            return fail("foot_slide_repair: node '" + sr.node +
                        "' has no location track to pin (world motion "
                        "comes from a parent; fix: rig_foot_slide)");
        // Pin x/z of the location track across each contact interval
        // to the interval's first sampled location value. Exact for
        // parentless nodes; stated model, re-measured after.
        for (const auto& iv : ci.intervals) {
            int a = iv["start_frame"].get<int>();
            int b = iv["end_frame"].get<int>();
            Vec3 pin = sr.location[static_cast<size_t>(a - c->start())];
            for (int f = a; f <= b; ++f) {
                Vec3 v = sr.location[static_cast<size_t>(f - c->start())];
                v.x = pin.x;
                v.z = pin.z;
                upsert_key(*t, f, v);
                ++pinned;
            }
        }
    }
    for (const Series& sr : foot_series(s, *c, op, err, "foot_slide_repair")) {
        ContactInfo ci = contact_of(sr, *c, ground, threshold);
        after_nodes.push_back(contact_json(ci, ground, threshold));
    }
    return ok({{"clip", c->name}, {"keys_pinned", pinned},
               {"before", before_nodes}, {"after", after_nodes},
               {"model", "location x/z pinned to contact-start value "
                         "across each contact interval; re-measured in "
                         "world space"}});
}

MotionResult loop_repair_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "loop_repair", c, err)) return fail(err);
    int blend = static_cast<int>(num(op, "blend_frames", 6));
    if (blend < 1 || blend > 1000)
        return fail("loop_repair: blend_frames must be in [1,1000]");
    Quality before = quality_of(s, *c, op);
    int repaired = 0;
    for (auto& t : c->tracks) {
        if (t.channel == Channel::Weights || t.keys.size() < 2) continue;
        Vec3 delta = t.keys.back().value - t.keys.front().value;
        if (length(delta) < 1e-9f) continue;
        int end = t.keys.back().frame;
        int span = std::min(blend, end - t.keys.front().frame);
        if (span < 1) continue;
        std::vector<Vec3> vals = track_samples(*c, t);
        for (int i = 0; i <= span; ++i) {
            int f = end - span + i;
            double u = span ? (double)i / span : 1.0;
            double ramp = u * u * (3 - 2 * u);  // smoothstep
            Vec3 v = vals[static_cast<size_t>(f - c->start())] -
                     delta * static_cast<float>(ramp);
            upsert_key(t, f, v);
        }
        ++repaired;
    }
    if (repaired == 0)
        return fail("loop_repair: clip '" + c->name +
                    "' already loops (no track delta to repair)");
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"blend_frames", blend},
               {"tracks_repaired", repaired},
               {"before", {{"quality_score", before.score},
                           {"nodes", before.nodes}}},
               {"after", {{"quality_score", after.score},
                          {"nodes", after.nodes}}},
               {"model", "smoothstep-ramped delta subtraction over the "
                         "last blend_frames; final value equals first "
                         "exactly"}});
}

MotionResult motion_retarget_apply_op(Scene& s, const json& op) {
    Clip* src; std::string err;
    if (!load_clip(s, op, "motion_retarget_apply", src, err)) return fail(err);
    std::string new_name = str(op, "new_name");
    if (new_name.empty()) new_name = str(op, "target_clip");
    if (new_name.empty())
        return fail("motion_retarget_apply: 'new_name' is required");
    double scale = num(op, "scale", 1.0);
    if (!(scale > 0 && scale <= 100))
        return fail("motion_retarget_apply: scale must be in (0,100]");
    bool overwrite = boolean(op, "overwrite", false);
    for (auto& c : s.clips) {
        if (c.name == new_name && !overwrite)
            return fail("motion_retarget_apply: clip '" + new_name +
                        "' already exists (fix: overwrite=true)");
    }
    std::map<std::string, std::string> mapping;
    if (op.contains("map")) {
        if (!op["map"].is_object())
            return fail("motion_retarget_apply: 'map' must be an object "
                        "of source node -> target node");
        for (auto it = op["map"].begin(); it != op["map"].end(); ++it) {
            if (!it.value().is_string())
                return fail("motion_retarget_apply: map value for '" +
                            it.key() + "' must be a string");
            mapping[it.key()] = it.value().get<std::string>();
        }
    }
    Clip out = *src;
    out.name = new_name;
    json dropped = json::array();
    std::vector<Track> kept;
    for (auto& t : out.tracks) {
        if (!mapping.empty()) {
            auto it = mapping.find(t.node);
            if (it == mapping.end()) {
                dropped.push_back(t.node);
                continue;
            }
            t.node = it->second;
        }
        if (t.channel == Channel::Location)
            for (auto& k : t.keys) k.value = k.value * static_cast<float>(scale);
        kept.push_back(t);
    }
    if (kept.empty())
        return fail("motion_retarget_apply: no track survived the map");
    out.tracks = kept;
    Clip src_copy = *src;  // push_back may reallocate s.clips
    bool replaced = false;
    for (auto& c : s.clips)
        if (c.name == new_name) { c = out; replaced = true; }
    if (!replaced) s.clips.push_back(out);
    Clip* dst = nullptr;
    for (auto& c : s.clips)
        if (c.name == new_name) dst = &c;
    double score = 0;
    json cmp = compare_clips(s, src_copy, *dst, score, mapping);
    return ok({{"clip", src_copy.name}, {"new_clip", new_name},
               {"scale", scale}, {"tracks", kept.size()},
               {"dropped_nodes", dropped},
               {"fidelity_score", score},
               {"comparison", cmp},
               {"model", "tracks renamed through map (unmapped dropped "
                         "and named), location scaled; fidelity measured "
                         "against source in world space"}});
}

MotionResult timing_retime_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "timing_retime", c, err)) return fail(err);
    double factor = num(op, "factor", 0.0);
    if (!(factor > 0 && factor <= 100))
        return fail("timing_retime: factor must be in (0,100] "
                    "(>1 slower, <1 faster)");
    int start = c->start();
    // Validate monotonicity on a copy first: refuse, never collapse.
    for (const auto& t : c->tracks) {
        int prev = -1000000000;
        for (const auto& k : t.keys) {
            int nf = start + static_cast<int>(std::llround(
                                 (k.frame - start) * factor));
            if (nf <= prev)
                return fail("timing_retime: factor " +
                            std::to_string(factor) +
                            " collapses keys on track '" + t.node +
                            "' (fix: larger factor or motion_key_reduce "
                            "first)");
            prev = nf;
        }
    }
    for (auto& t : c->tracks)
        for (auto& k : t.keys)
            k.frame = start + static_cast<int>(std::llround(
                                  (k.frame - start) * factor));
    return ok({{"clip", c->name}, {"factor", factor},
               {"start_frame", c->start()}, {"end_frame", c->end()},
               {"frames", c->end() - c->start() + 1}});
}

MotionResult motion_hold_add_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_hold_add", c, err)) return fail(err);
    int frame = static_cast<int>(num(op, "frame", c->start()));
    int hold = static_cast<int>(num(op, "hold_frames", 6));
    if (hold < 1 || hold > 10000)
        return fail("motion_hold_add: hold_frames must be in [1,10000]");
    if (frame < c->start() || frame > c->end())
        return fail("motion_hold_add: frame " + std::to_string(frame) +
                    " outside clip range [" + std::to_string(c->start()) +
                    "," + std::to_string(c->end()) + "]");
    std::string target = target_node(op);
    int held = 0;
    for (auto& t : c->tracks) {
        if (t.channel == Channel::Weights || t.keys.empty()) continue;
        if (!target.empty() && t.node != target) continue;
        std::vector<Vec3> vals = track_samples(*c, t);
        Vec3 v = vals[static_cast<size_t>(frame - c->start())];
        for (auto& k : t.keys)
            if (k.frame > frame) k.frame += hold;
        upsert_key(t, frame, v);
        upsert_key(t, frame + hold, v);
        ++held;
    }
    if (held == 0) return fail("motion_hold_add: no track matched");
    return ok({{"clip", c->name}, {"frame", frame},
               {"hold_frames", hold}, {"tracks_held", held},
               {"end_frame", c->end()}});
}

MotionResult motion_key_reduce_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_key_reduce", c, err)) return fail(err);
    double tolerance = num(op, "tolerance", 0.001);
    if (!(tolerance >= 0))
        return fail("motion_key_reduce: tolerance must be >= 0");
    int removed = 0, kept_total = 0;
    for (auto& t : c->tracks) {
        if (t.channel == Channel::Weights || t.keys.size() <= 2) {
            kept_total += static_cast<int>(t.keys.size());
            continue;
        }
        std::vector<Vec3> original = track_samples(*c, t);
        bool changed = true;
        while (changed && t.keys.size() > 2) {
            changed = false;
            for (size_t i = 1; i + 1 < t.keys.size(); ++i) {
                Track trial = t;
                trial.keys.erase(trial.keys.begin() +
                                 static_cast<long>(i));
                std::vector<Vec3> vals = track_samples(*c, trial);
                double worst = 0;
                for (size_t f = 0; f < vals.size(); ++f)
                    worst = std::max(worst,
                                     (double)length(vals[f] - original[f]));
                if (worst <= tolerance) {
                    t = trial;
                    ++removed;
                    changed = true;
                    break;
                }
            }
        }
        kept_total += static_cast<int>(t.keys.size());
    }
    return ok({{"clip", c->name}, {"tolerance", tolerance},
               {"keys_removed", removed}, {"keys_kept", kept_total},
               {"model", "greedy removal; a key goes only if sampled "
                         "deviation stays within tolerance everywhere"}});
}

MotionResult motion_bake_sampled_op(Scene& s, const json& op) {
    Clip* src; std::string err;
    if (!load_clip(s, op, "motion_bake_sampled", src, err)) return fail(err);
    std::string new_name = str(op, "new_name");
    if (new_name.empty())
        return fail("motion_bake_sampled: 'new_name' is required");
    int step = static_cast<int>(num(op, "step", 1));
    if (step < 1 || step > 1000)
        return fail("motion_bake_sampled: step must be in [1,1000]");
    bool overwrite = boolean(op, "overwrite", false);
    for (auto& c : s.clips)
        if (c.name == new_name && !overwrite)
            return fail("motion_bake_sampled: clip '" + new_name +
                        "' already exists (fix: overwrite=true)");
    Clip out;
    out.name = new_name;
    out.fps = src->fps;
    for (const auto& t : src->tracks) {
        if (t.channel == Channel::Weights) continue;
        Track nt;
        nt.node = t.node;
        nt.channel = t.channel;
        std::vector<Vec3> vals = track_samples(*src, t);
        for (size_t i = 0; i < vals.size(); i += static_cast<size_t>(step)) {
            Keyframe k;
            k.frame = src->start() + static_cast<int>(i);
            k.value = vals[i];
            k.interp = Interp::Linear;
            nt.keys.push_back(k);
        }
        if ((vals.size() - 1) % static_cast<size_t>(step) != 0) {
            Keyframe k;
            k.frame = src->end();
            k.value = vals.back();
            k.interp = Interp::Linear;
            nt.keys.push_back(k);
        }
        out.tracks.push_back(nt);
    }
    if (out.tracks.empty())
        return fail("motion_bake_sampled: clip '" + src->name +
                    "' has no transform track to bake");
    std::string src_name = src->name;  // push_back may reallocate
    bool replaced = false;
    for (auto& c : s.clips)
        if (c.name == new_name) { c = out; replaced = true; }
    if (!replaced) s.clips.push_back(out);
    return ok({{"clip", src_name}, {"new_clip", new_name},
               {"step", step}, {"tracks", out.tracks.size()},
               {"keys", out.key_count()}});
}

MotionResult motion_mirror_clip_op(Scene& s, const json& op) {
    Clip* src; std::string err;
    if (!load_clip(s, op, "motion_mirror_clip", src, err)) return fail(err);
    std::string new_name = str(op, "new_name");
    if (new_name.empty())
        return fail("motion_mirror_clip: 'new_name' is required");
    bool overwrite = boolean(op, "overwrite", false);
    for (auto& c : s.clips)
        if (c.name == new_name && !overwrite)
            return fail("motion_mirror_clip: clip '" + new_name +
                        "' already exists (fix: overwrite=true)");
    auto mirror_name = [](const std::string& n) {
        const std::pair<std::string, std::string> swaps[] = {
            {".L", ".R"}, {".R", ".L"}, {"_L", "_R"}, {"_R", "_L"},
            {"Left", "Right"}, {"Right", "Left"},
            {"left", "right"}, {"right", "left"}};
        for (const auto& sw : swaps) {
            size_t pos = n.rfind(sw.first);
            if (pos != std::string::npos)
                return n.substr(0, pos) + sw.second +
                       n.substr(pos + sw.first.size());
        }
        return n;
    };
    Clip out = *src;
    out.name = new_name;
    int renamed = 0;
    for (auto& t : out.tracks) {
        std::string mn = mirror_name(t.node);
        if (mn != t.node) ++renamed;
        t.node = mn;
        for (auto& k : t.keys) {
            if (t.channel == Channel::Location) k.value.x = -k.value.x;
            if (t.channel == Channel::Rotation) {
                k.value.y = -k.value.y;
                k.value.z = -k.value.z;
            }
        }
    }
    std::string src_name = src->name;  // push_back may reallocate
    bool replaced = false;
    for (auto& c : s.clips)
        if (c.name == new_name) { c = out; replaced = true; }
    if (!replaced) s.clips.push_back(out);
    return ok({{"clip", src_name}, {"new_clip", new_name},
               {"tracks", out.tracks.size()},
               {"tracks_renamed", renamed},
               {"model", "L/R names swapped; location x negated, "
                         "rotation y/z negated (sagittal mirror "
                         "convention, stated)"}});
}

MotionResult motion_repair_pass_op(Scene& s, const json& op) {
    Clip* c; std::string err;
    if (!load_clip(s, op, "motion_repair_pass", c, err)) return fail(err);
    Quality before = quality_of(s, *c, op);
    json actions = json::array();
    // Foot slide first (contact pinning changes loop/spacing reads).
    {
        std::string ferr;
        auto feet = foot_series(s, *c, op, ferr, "motion_repair_pass");
        bool sliding = false;
        double ground = num(op, "ground_y", 0.0);
        double threshold = num(op, "contact_threshold", 0.03);
        for (const Series& sr : feet)
            if (contact_of(sr, *c, ground, threshold).slide_total > 0.01)
                sliding = true;
        if (sliding) {
            MotionResult r = foot_slide_repair_op(s, op);
            if (r.ok) actions.push_back("foot_slide_repair");
        }
    }
    {
        Quality q = quality_of(s, *c, op);
        bool seam = false, robotic = false;
        for (const auto& f : q.findings) {
            if (f["kind"] == "loop_seam") seam = true;
            if (f["kind"] == "even_spacing_robotic") robotic = true;
        }
        if (seam && boolean(op, "fix_loop", true)) {
            MotionResult r = loop_repair_op(s, op);
            if (r.ok) actions.push_back("loop_repair");
        }
        if (robotic && boolean(op, "fix_spacing", true)) {
            MotionResult r = motion_spacing_repair_op(s, op);
            if (r.ok) actions.push_back("motion_spacing_repair");
        }
    }
    Quality after = quality_of(s, *c, op);
    return ok({{"clip", c->name}, {"actions", actions},
               {"before", {{"quality_score", before.score},
                           {"findings", before.findings}}},
               {"after", {{"quality_score", after.score},
                          {"findings", after.findings}}}});
}

}  // namespace kiln
