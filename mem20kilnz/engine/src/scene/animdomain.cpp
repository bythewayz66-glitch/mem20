#include "animdomain.hpp"

#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

AnimDomainResult fail(const std::string& m) {
    AnimDomainResult r;
    r.ok = false;
    r.message = m;
    return r;
}
AnimDomainResult ok(json data, const std::string& m = "") {
    AnimDomainResult r;
    r.ok = true;
    r.message = m;
    r.data = std::move(data);
    return r;
}
std::string str(const json& op, const char* k, const std::string& d = "") {
    return op.contains(k) && op[k].is_string() ? op[k].get<std::string>() : d;
}
double num(const json& op, const char* k, double d) {
    return op.contains(k) && op[k].is_number() ? op[k].get<double>() : d;
}
bool boolean(const json& op, const char* k, bool d) {
    return op.contains(k) && op[k].is_boolean() ? op[k].get<bool>() : d;
}
const char* kModel =
    "static analysis over stored clips/drivers/strips, plus real "
    "sampling through the clip evaluator where behaviour is claimed; "
    "evaluation clamps outside the key range (measured); envelope "
    "keying takes a declared numeric envelope, it does not decode audio";

std::string clip_name(const json& op) {
    std::string n = str(op, "clip");
    if (n.empty()) n = str(op, "name");
    if (n.empty()) n = str(op, "target");
    return n;
}
const Clip* need_clip(const Scene& s, const json& op, std::string& err) {
    const std::string n = clip_name(op);
    if (n.empty()) {
        if (const Clip* a = s.active()) return a;
        err = "clip: name the clip to inspect (no active clip)";
        return nullptr;
    }
    const Clip* c = s.clip_named(n);
    if (!c) err = "clip: no clip named '" + n + "'";
    return c;
}
Clip* need_clip_mut(Scene& s, const json& op, std::string& err) {
    const std::string n = clip_name(op);
    if (n.empty()) {
        if (Clip* a = s.active()) return a;
        err = "clip: name the clip (no active clip)";
        return nullptr;
    }
    Clip* c = s.clip_named(n);
    if (!c) err = "clip: no clip named '" + n + "'";
    return c;
}
const char* channel_name(Channel c) {
    switch (c) {
        case Channel::Location: return "location";
        case Channel::Rotation: return "rotation";
        case Channel::Scale: return "scale";
        case Channel::Weights: return "weights";
    }
    return "location";
}
bool parse_channel(const std::string& s, Channel& out) {
    if (s == "location") { out = Channel::Location; return true; }
    if (s == "rotation") { out = Channel::Rotation; return true; }
    if (s == "scale") { out = Channel::Scale; return true; }
    if (s == "weights") { out = Channel::Weights; return true; }
    return false;
}
bool finite3(Vec3 v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
double len3(Vec3 v) {
    return std::sqrt(double(v.x) * v.x + double(v.y) * v.y + double(v.z) * v.z);
}

// Structural defects of one clip, counted the same way by census,
// audit and repair so before/after numbers are comparable.
struct ClipDefects {
    int empty_tracks = 0;
    int duplicate_tracks = 0;   // same node+channel as an earlier track
    int duplicate_keys = 0;     // same frame twice in one track
    int unsorted_tracks = 0;
    int missing_node_tracks = 0;
    int nonfinite_keys = 0;
    int total() const {
        return empty_tracks + duplicate_tracks + duplicate_keys +
               unsorted_tracks + missing_node_tracks + nonfinite_keys;
    }
};
ClipDefects clip_defects(const Scene& s, const Clip& c) {
    ClipDefects d;
    std::set<std::pair<std::string, int>> seen;
    for (const Track& t : c.tracks) {
        if (t.keys.empty()) ++d.empty_tracks;
        if (!seen.insert({t.node, static_cast<int>(t.channel)}).second)
            ++d.duplicate_tracks;
        if (s.find_node(t.node) < 0) ++d.missing_node_tracks;
        std::set<int> frames;
        for (size_t i = 0; i < t.keys.size(); ++i) {
            if (!frames.insert(t.keys[i].frame).second) ++d.duplicate_keys;
            if (i && t.keys[i].frame < t.keys[i - 1].frame) {
                ++d.unsorted_tracks;
                break;
            }
        }
        for (const Keyframe& k : t.keys)
            if (!finite3(k.value)) ++d.nonfinite_keys;
    }
    return d;
}
json defects_json(const ClipDefects& d) {
    return {{"empty_tracks", d.empty_tracks},
            {"duplicate_tracks", d.duplicate_tracks},
            {"duplicate_keys", d.duplicate_keys},
            {"unsorted_tracks", d.unsorted_tracks},
            {"missing_node_tracks", d.missing_node_tracks},
            {"nonfinite_keys", d.nonfinite_keys},
            {"total", d.total()}};
}

// Sort keys, drop duplicate frames keeping the last authored key
// (evaluation already lets the later key win at a shared frame),
// drop empty tracks, merge duplicate node+channel tracks into the
// first (later track's keys win per frame, matching sample order
// where the later track overwrites). Returns keys removed.
int clean_clip(Clip& c, int& tracks_removed) {
    int keys_removed = 0;
    tracks_removed = 0;
    std::vector<Track> out;
    for (Track t : c.tracks) {
        if (t.keys.empty()) { ++tracks_removed; continue; }
        std::stable_sort(t.keys.begin(), t.keys.end(),
                         [](const Keyframe& a, const Keyframe& b) {
                             return a.frame < b.frame;
                         });
        std::vector<Keyframe> dedup;
        for (const Keyframe& k : t.keys) {
            if (!dedup.empty() && dedup.back().frame == k.frame) {
                dedup.back() = k;
                ++keys_removed;
            } else {
                dedup.push_back(k);
            }
        }
        t.keys = std::move(dedup);
        Track* existing = nullptr;
        for (Track& o : out)
            if (o.node == t.node && o.channel == t.channel) existing = &o;
        if (!existing) {
            out.push_back(std::move(t));
        } else {
            ++tracks_removed;
            for (const Keyframe& k : t.keys) {
                bool replaced = false;
                for (Keyframe& e : existing->keys)
                    if (e.frame == k.frame) { e = k; replaced = true; }
                if (replaced) ++keys_removed;
                else existing->keys.push_back(k);
            }
            std::stable_sort(existing->keys.begin(), existing->keys.end(),
                             [](const Keyframe& a, const Keyframe& b) {
                                 return a.frame < b.frame;
                             });
        }
    }
    c.tracks = std::move(out);
    return keys_removed;
}

}  // namespace

AnimDomainResult clip_census_report_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* c = need_clip(s, op, err);
    if (!c) return fail("clip_census_report: " + err);
    std::map<std::string, int> channels, interp;
    std::set<std::string> nodes;
    int keys = 0;
    for (const Track& t : c->tracks) {
        channels[channel_name(t.channel)]++;
        nodes.insert(t.node);
        keys += static_cast<int>(t.keys.size());
        for (const Keyframe& k : t.keys)
            interp[k.interp == Interp::Step ? "step"
                   : k.interp == Interp::Linear ? "linear" : "bezier"]++;
    }
    const ClipDefects d = clip_defects(s, *c);
    json data = {{"clip", c->name},
                 {"fps", c->fps},
                 {"tracks", static_cast<int>(c->tracks.size())},
                 {"keys", keys},
                 {"nodes", static_cast<int>(nodes.size())},
                 {"start", c->tracks.empty() ? json(nullptr) : json(c->start())},
                 {"end", c->tracks.empty() ? json(nullptr) : json(c->end())},
                 {"channels", channels},
                 {"interp", interp},
                 {"defects", defects_json(d)},
                 {"healthy", d.total() == 0},
                 {"model", kModel}};
    return ok(data, "clip census measured");
}

AnimDomainResult track_key_audit_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* c = need_clip(s, op, err);
    if (!c) return fail("track_key_audit: " + err);
    const std::string only_node = str(op, "node");
    json tracks = json::array();
    int issues = 0;
    for (const Track& t : c->tracks) {
        if (!only_node.empty() && t.node != only_node) continue;
        std::vector<Keyframe> ks = t.keys;
        std::stable_sort(ks.begin(), ks.end(),
                         [](const Keyframe& a, const Keyframe& b) {
                             return a.frame < b.frame;
                         });
        int dup = 0, nonfinite = 0, max_gap = 0;
        double max_step = 0.0;
        bool constant = ks.size() > 1;
        for (size_t i = 0; i < ks.size(); ++i) {
            if (!finite3(ks[i].value)) ++nonfinite;
            if (i) {
                if (ks[i].frame == ks[i - 1].frame) ++dup;
                max_gap = std::max(max_gap, ks[i].frame - ks[i - 1].frame);
                max_step = std::max(max_step, len3(ks[i].value - ks[i - 1].value));
                if (len3(ks[i].value - ks[0].value) > 1e-9) constant = false;
            }
        }
        const bool missing = s.find_node(t.node) < 0;
        if (dup || nonfinite || missing || ks.empty()) ++issues;
        tracks.push_back({{"node", t.node},
                          {"channel", channel_name(t.channel)},
                          {"keys", static_cast<int>(ks.size())},
                          {"start", ks.empty() ? json(nullptr) : json(ks.front().frame)},
                          {"end", ks.empty() ? json(nullptr) : json(ks.back().frame)},
                          {"duplicate_keys", dup},
                          {"nonfinite_keys", nonfinite},
                          {"missing_node", missing},
                          {"constant", constant},
                          {"max_gap_frames", max_gap},
                          {"max_value_step", max_step}});
    }
    if (!only_node.empty() && tracks.empty())
        return fail("track_key_audit: clip '" + c->name +
                    "' has no track for node '" + only_node + "'");
    return ok({{"clip", c->name},
               {"tracks", tracks},
               {"tracks_with_issues", issues},
               {"model", kModel}},
              "track keys audited");
}

AnimDomainResult clip_timing_report_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* c = need_clip(s, op, err);
    if (!c) return fail("clip_timing_report: " + err);
    if (c->tracks.empty())
        return fail("clip_timing_report: clip '" + c->name + "' has no tracks");
    const int start = c->start(), end = c->end();
    const int span = std::max(0, end - start);
    std::set<int> keyed_frames;
    int keys = 0, holds = 0, longest_hold = 0;
    for (const Track& t : c->tracks) {
        std::vector<Keyframe> ks = t.keys;
        std::stable_sort(ks.begin(), ks.end(),
                         [](const Keyframe& a, const Keyframe& b) {
                             return a.frame < b.frame;
                         });
        keys += static_cast<int>(ks.size());
        for (size_t i = 0; i < ks.size(); ++i) {
            keyed_frames.insert(ks[i].frame);
            if (i && len3(ks[i].value - ks[i - 1].value) <= 1e-9 &&
                ks[i].frame > ks[i - 1].frame) {
                ++holds;
                longest_hold =
                    std::max(longest_hold, ks[i].frame - ks[i - 1].frame);
            }
        }
    }
    int max_unkeyed = 0, run = 0;
    for (int f = start; f <= end; ++f) {
        if (keyed_frames.count(f)) run = 0;
        else max_unkeyed = std::max(max_unkeyed, ++run);
    }
    const double fps = c->fps > 0 ? c->fps : 24.0;
    return ok({{"clip", c->name},
               {"fps", c->fps},
               {"start", start},
               {"end", end},
               {"span_frames", span},
               {"duration_seconds", span / fps},
               {"keys", keys},
               {"keyed_frames", static_cast<int>(keyed_frames.size())},
               {"frame_coverage",
                span + 1 > 0 ? double(keyed_frames.size()) / (span + 1) : 0.0},
               {"keys_per_second", span > 0 ? keys * fps / span : 0.0},
               {"max_unkeyed_run_frames", max_unkeyed},
               {"hold_segments", holds},
               {"longest_hold_frames", longest_hold},
               {"model", kModel}},
              "clip timing measured");
}

AnimDomainResult clip_extrapolation_report_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* c = need_clip(s, op, err);
    if (!c) return fail("clip_extrapolation_report: " + err);
    if (c->tracks.empty())
        return fail("clip_extrapolation_report: clip '" + c->name +
                    "' has no tracks");
    const int probe = static_cast<int>(num(op, "probe_frames", 24));
    if (probe < 1 || probe > 10000)
        return fail("clip_extrapolation_report: probe_frames must be in [1,10000]");
    auto sample = [&](int frame) {
        std::vector<std::pair<std::string, AnimSample>> out;
        sample_clip_full(*c, frame, out);
        return out;
    };
    auto deviation = [](const std::vector<std::pair<std::string, AnimSample>>& a,
                        const std::vector<std::pair<std::string, AnimSample>>& b) {
        double m = 0.0;
        for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
            m = std::max(m, len3(a[i].second.location - b[i].second.location));
            m = std::max(m, len3(a[i].second.rotation_deg - b[i].second.rotation_deg));
            m = std::max(m, len3(a[i].second.scale - b[i].second.scale));
        }
        return m;
    };
    const int start = c->start(), end = c->end();
    const double before = deviation(sample(start - probe), sample(start));
    const double after = deviation(sample(end + probe), sample(end));
    return ok({{"clip", c->name},
               {"start", start},
               {"end", end},
               {"probe_frames", probe},
               {"deviation_before_range", before},
               {"deviation_after_range", after},
               {"behaviour", (before <= 1e-9 && after <= 1e-9)
                                 ? "clamped_hold"
                                 : "moves_outside_range"},
               {"model", kModel}},
              "extrapolation measured by sampling outside the key range");
}

AnimDomainResult driver_graph_audit_op(const Scene& s, const json& op) {
    const int start = static_cast<int>(num(op, "start", 1));
    const int end = static_cast<int>(num(op, "end", 48));
    if (end < start || end - start > 10000)
        return fail("driver_graph_audit: frame range must span [0,10000] frames");
    json drivers = json::array();
    int issues = 0;
    // Cycle detection over enabled drivers: edge target -> source
    // component; a driver is in a cycle if following sources from its
    // target returns to its own target component.
    auto comp = [](const std::string& node, Channel ch, int axis) {
        return node + "|" + channel_name(ch) + "|" + std::to_string(axis);
    };
    std::map<std::string, std::vector<std::string>> edges;
    for (const Driver& d : s.drivers)
        if (d.enabled)
            edges[comp(d.target_node, d.target_channel, d.target_axis)].push_back(
                comp(d.source_node, d.source_channel, d.source_axis));
    auto in_cycle = [&](const Driver& d) {
        const std::string goal = comp(d.target_node, d.target_channel, d.target_axis);
        std::vector<std::string> stack = edges[goal];
        std::set<std::string> seen;
        while (!stack.empty()) {
            const std::string cur = stack.back();
            stack.pop_back();
            if (cur == goal) return true;
            if (!seen.insert(cur).second) continue;
            for (const std::string& n : edges[cur]) stack.push_back(n);
        }
        return false;
    };
    for (const Driver& d : s.drivers) {
        const bool missing_source = s.find_node(d.source_node) < 0;
        const bool missing_target = s.find_node(d.target_node) < 0;
        const bool cycle = d.enabled && in_cycle(d);
        // Clamp saturation measured over the declared frame range:
        // source value sampled from the animation stack, falling back
        // to the live node value, exactly as apply_drivers reads it.
        int saturated = 0, sampled = 0;
        if (d.enabled && d.clamp && !missing_source) {
            for (int f = start; f <= end; ++f) {
                std::vector<std::pair<std::string, AnimSample>> samples;
                sample_animation(s, f, samples);
                double x = 0.0;
                bool found = false;
                for (const auto& kv : samples) {
                    if (kv.first != d.source_node) continue;
                    const AnimSample& a = kv.second;
                    Vec3 v;
                    bool has = false;
                    if (d.source_channel == Channel::Location) { v = a.location; has = a.has_location; }
                    else if (d.source_channel == Channel::Rotation) { v = a.rotation_deg; has = a.has_rotation; }
                    else if (d.source_channel == Channel::Scale) { v = a.scale; has = a.has_scale; }
                    if (has) {
                        x = d.source_axis == 0 ? v.x : d.source_axis == 1 ? v.y : v.z;
                        found = true;
                    }
                }
                if (!found) {
                    if (const Node* n = s.node_by_name(d.source_node)) {
                        const Vec3 v = d.source_channel == Channel::Location
                                           ? n->translation
                                           : d.source_channel == Channel::Rotation
                                                 ? n->rotation_deg
                                                 : n->scale;
                        x = d.source_axis == 0 ? v.x : d.source_axis == 1 ? v.y : v.z;
                        found = true;
                    }
                }
                if (!found) continue;
                ++sampled;
                const double raw = driver_expression(
                    [&] { Driver u = d; u.clamp = false; return u; }(), x);
                if (raw < d.min_value || raw > d.max_value) ++saturated;
            }
        }
        if (missing_source || missing_target || cycle) ++issues;
        drivers.push_back({{"name", d.name},
                           {"enabled", d.enabled},
                           {"source", d.source_node},
                           {"target", d.target_node},
                           {"mode", d.mode},
                           {"missing_source", missing_source},
                           {"missing_target", missing_target},
                           {"in_cycle", cycle},
                           {"clamp", d.clamp},
                           {"clamp_saturated_frames", saturated},
                           {"clamp_sampled_frames", sampled}});
    }
    return ok({{"drivers", drivers},
               {"driver_count", static_cast<int>(s.drivers.size())},
               {"drivers_with_issues", issues},
               {"healthy", issues == 0},
               {"model", kModel}},
              "driver graph audited");
}

AnimDomainResult nla_stack_audit_op(const Scene& s, const json& op) {
    const int frame = static_cast<int>(num(op, "frame", 1));
    json strips = json::array();
    int issues = 0;
    std::vector<std::pair<int, int>> ranges;
    for (const NlaStrip& st : s.nla_strips) {
        const Clip* c = s.clip_named(st.clip);
        const int end = nla_strip_end(s, st);
        const int length = c ? std::max(0, end - st.start) : 0;
        const bool missing = c == nullptr;
        const bool bad_weight = st.weight < 0.0 || st.weight > 1.0;
        const bool bad_repeat = st.repeat <= 0.0;
        const bool fade_too_long =
            c && (st.fade_in + st.fade_out > length) && length > 0;
        int overlaps = 0;
        if (c)
            for (const auto& r : ranges)
                if (st.start <= r.second && r.first <= end) ++overlaps;
        if (c) ranges.emplace_back(st.start, end);
        if (missing || bad_weight || bad_repeat || fade_too_long) ++issues;
        strips.push_back({{"name", st.name},
                          {"clip", st.clip},
                          {"enabled", st.enabled},
                          {"additive", st.additive},
                          {"start", st.start},
                          {"end", c ? json(end) : json(nullptr)},
                          {"length_frames", length},
                          {"weight", st.weight},
                          {"repeat", st.repeat},
                          {"fade_in", st.fade_in},
                          {"fade_out", st.fade_out},
                          {"missing_clip", missing},
                          {"weight_out_of_range", bad_weight},
                          {"repeat_not_positive", bad_repeat},
                          {"fades_exceed_length", fade_too_long},
                          {"overlaps_earlier_strips", overlaps},
                          {"influence_at_frame",
                           nla_strip_influence(s, st, frame, nullptr)}});
    }
    return ok({{"strips", strips},
               {"strip_count", static_cast<int>(s.nla_strips.size())},
               {"strips_with_issues", issues},
               {"frame", frame},
               {"healthy", issues == 0},
               {"model", kModel}},
              "NLA stack audited");
}

AnimDomainResult clip_coverage_report_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* c = need_clip(s, op, err);
    if (!c) return fail("clip_coverage_report: " + err);
    std::map<std::string, std::set<std::string>> animated;
    for (const Track& t : c->tracks)
        if (!t.keys.empty()) animated[t.node].insert(channel_name(t.channel));
    json missing = json::array(), unanimated = json::array(), covered = json::array();
    for (const auto& kv : animated) {
        if (s.find_node(kv.first) < 0) missing.push_back(kv.first);
        else covered.push_back({{"node", kv.first},
                                {"channels", std::vector<std::string>(
                                                 kv.second.begin(), kv.second.end())}});
    }
    for (const Node& n : s.nodes)
        if (!animated.count(n.name)) unanimated.push_back(n.name);
    return ok({{"clip", c->name},
               {"covered_nodes", covered},
               {"animated_missing_nodes", missing},
               {"unanimated_scene_nodes", unanimated},
               {"scene_nodes", static_cast<int>(s.nodes.size())},
               {"coverage_frac",
                s.nodes.empty()
                    ? 0.0
                    : double(covered.size()) / double(s.nodes.size())},
               {"model", kModel}},
              "clip coverage measured against the scene");
}

namespace {
json domain_audit_data(const Scene& s) {
    json clips = json::array();
    int clip_issues = 0, total_keys = 0;
    std::set<std::string> referenced;
    for (const NlaStrip& st : s.nla_strips) referenced.insert(st.clip);
    if (const Clip* a = s.active()) referenced.insert(a->name);
    json unreferenced = json::array();
    for (const Clip& c : s.clips) {
        const ClipDefects d = clip_defects(s, c);
        clip_issues += d.total();
        total_keys += c.key_count();
        if (!referenced.count(c.name)) unreferenced.push_back(c.name);
        clips.push_back({{"clip", c.name},
                         {"tracks", static_cast<int>(c.tracks.size())},
                         {"keys", c.key_count()},
                         {"defects", defects_json(d)}});
    }
    int driver_issues = 0;
    for (const Driver& d : s.drivers)
        if (s.find_node(d.source_node) < 0 || s.find_node(d.target_node) < 0)
            ++driver_issues;
    int strip_issues = 0;
    for (const NlaStrip& st : s.nla_strips) {
        const Clip* c = s.clip_named(st.clip);
        if (!c || st.weight < 0.0 || st.weight > 1.0 || st.repeat <= 0.0)
            ++strip_issues;
    }
    const int issues = clip_issues + driver_issues + strip_issues;
    return {{"clips", clips},
            {"clip_count", static_cast<int>(s.clips.size())},
            {"total_keys", total_keys},
            {"driver_count", static_cast<int>(s.drivers.size())},
            {"strip_count", static_cast<int>(s.nla_strips.size())},
            {"unreferenced_clips", unreferenced},
            {"clip_defects", clip_issues},
            {"driver_issues", driver_issues},
            {"strip_issues", strip_issues},
            {"issues", issues},
            {"healthy", issues == 0},
            {"model", kModel}};
}
}  // namespace

AnimDomainResult anim_domain_audit_op(const Scene& s, const json& /*op*/) {
    return ok(domain_audit_data(s), "animation domain audited");
}

AnimDomainResult clip_key_clean_op(Scene& s, const json& op) {
    std::string err;
    Clip* c = need_clip_mut(s, op, err);
    if (!c) return fail("clip_key_clean: " + err);
    const ClipDefects before = clip_defects(s, *c);
    const int keys_before = c->key_count();
    int tracks_removed = 0;
    const int keys_removed = clean_clip(*c, tracks_removed);
    const ClipDefects after = clip_defects(s, *c);
    return ok({{"clip", c->name},
               {"keys_before", keys_before},
               {"keys_after", c->key_count()},
               {"keys_removed", keys_removed},
               {"tracks_removed", tracks_removed},
               {"defects_before", defects_json(before)},
               {"defects_after", defects_json(after)},
               {"model", kModel}},
              "clip keys cleaned structurally (sort/dedupe/merge); "
              "deviation key reduction is motion_key_reduce");
}

AnimDomainResult clip_track_transfer_op(Scene& s, const json& op) {
    const std::string from = str(op, "from", str(op, "source"));
    const std::string to = str(op, "to", str(op, "destination"));
    const std::string node = str(op, "node", str(op, "target"));
    if (from.empty() || to.empty() || node.empty())
        return fail("clip_track_transfer: name from, to and node");
    Clip* src = s.clip_named(from);
    Clip* dst = s.clip_named(to);
    if (!src) return fail("clip_track_transfer: no clip named '" + from + "'");
    if (!dst) return fail("clip_track_transfer: no clip named '" + to + "'");
    Channel only;
    const bool filter = op.contains("channel") && op["channel"].is_string();
    if (filter && !parse_channel(str(op, "channel"), only))
        return fail("clip_track_transfer: channel must be "
                    "location|rotation|scale|weights");
    const bool replace = boolean(op, "replace", false);
    const std::string rename = str(op, "rename_node", node);
    int transferred = 0, skipped = 0, keys = 0;
    json skipped_names = json::array();
    // Copy first: src and dst may be the same clip.
    std::vector<Track> moving;
    for (const Track& t : src->tracks)
        if (t.node == node && (!filter || t.channel == only)) moving.push_back(t);
    if (moving.empty())
        return fail("clip_track_transfer: clip '" + from +
                    "' has no track for node '" + node + "'");
    for (Track t : moving) {
        t.node = rename;
        Track* existing = dst->track_for(t.node, t.channel);
        if (existing && !replace) {
            ++skipped;
            skipped_names.push_back(std::string(channel_name(t.channel)));
            continue;
        }
        if (existing) *existing = t;
        else dst->tracks.push_back(t);
        ++transferred;
        keys += static_cast<int>(t.keys.size());
    }
    return ok({{"from", from},
               {"to", to},
               {"node", node},
               {"rename_node", rename},
               {"tracks_transferred", transferred},
               {"tracks_skipped_existing", skipped},
               {"skipped_channels", skipped_names},
               {"keys_transferred", keys},
               {"model", kModel}},
              "tracks transferred with conflicts named");
}

AnimDomainResult clip_merge_op(Scene& s, const json& op) {
    const std::string from = str(op, "from", str(op, "source"));
    const std::string to = str(op, "to", str(op, "destination"));
    if (from.empty() || to.empty())
        return fail("clip_merge: name from and to");
    if (from == to) return fail("clip_merge: from and to are the same clip");
    Clip* src = s.clip_named(from);
    Clip* dst = s.clip_named(to);
    if (!src) return fail("clip_merge: no clip named '" + from + "'");
    if (!dst) return fail("clip_merge: no clip named '" + to + "'");
    const bool replace = boolean(op, "replace", false);
    const int keys_before = dst->key_count();
    int merged = 0, skipped = 0;
    json conflicts = json::array();
    const std::vector<Track> moving = src->tracks;
    for (const Track& t : moving) {
        Track* existing = dst->track_for(t.node, t.channel);
        if (existing && !replace) {
            ++skipped;
            conflicts.push_back(t.node + ":" + channel_name(t.channel));
            continue;
        }
        if (existing) *existing = t;
        else dst->tracks.push_back(t);
        ++merged;
    }
    return ok({{"from", from},
               {"to", to},
               {"tracks_merged", merged},
               {"tracks_skipped_conflict", skipped},
               {"conflicts", conflicts},
               {"keys_before", keys_before},
               {"keys_after", dst->key_count()},
               {"model", kModel}},
              "clips merged with conflicts named");
}

AnimDomainResult clip_envelope_key_op(Scene& s, const json& op) {
    std::string err;
    Clip* c = need_clip_mut(s, op, err);
    if (!c) return fail("clip_envelope_key: " + err);
    const std::string node = str(op, "node", str(op, "target"));
    if (node.empty()) return fail("clip_envelope_key: name the node");
    if (s.find_node(node) < 0)
        return fail("clip_envelope_key: no node named '" + node + "'");
    Channel channel = Channel::Location;
    if (op.contains("channel") && op["channel"].is_string() &&
        !parse_channel(str(op, "channel"), channel))
        return fail("clip_envelope_key: channel must be location|rotation|scale");
    if (channel == Channel::Weights)
        return fail("clip_envelope_key: weights channel is not envelope-keyed");
    const int axis = static_cast<int>(num(op, "axis", 1));
    if (axis < 0 || axis > 2)
        return fail("clip_envelope_key: axis must be 0, 1 or 2");
    if (!op.contains("samples") || !op["samples"].is_array() ||
        op["samples"].empty())
        return fail("clip_envelope_key: samples must be a non-empty "
                    "declared numeric envelope array");
    const json& samples = op["samples"];
    if (samples.size() > 100000)
        return fail("clip_envelope_key: samples capped at 100000");
    const int start = static_cast<int>(num(op, "start", 1));
    const int step = static_cast<int>(num(op, "step", 1));
    if (step < 1 || step > 10000)
        return fail("clip_envelope_key: step must be in [1,10000]");
    const double scale = num(op, "scale", 1.0);
    const double offset = num(op, "offset", 0.0);
    if (!std::isfinite(scale) || !std::isfinite(offset))
        return fail("clip_envelope_key: scale/offset must be finite");
    std::vector<double> values;
    double peak = 0.0, sum = 0.0;
    for (const json& v : samples) {
        if (!v.is_number() || !std::isfinite(v.get<double>()))
            return fail("clip_envelope_key: every sample must be a finite number");
        values.push_back(v.get<double>());
        peak = std::max(peak, std::fabs(v.get<double>()));
        sum += std::fabs(v.get<double>());
    }
    Track* track = c->track_for(node, channel);
    const bool created = track == nullptr;
    if (!track) {
        c->tracks.push_back(Track{node, channel, {}});
        track = &c->tracks.back();
    }
    const int keys_before = static_cast<int>(track->keys.size());
    // Preserve the other axes from the track's current sampled value
    // at each keyed frame so envelope keying one axis does not zero
    // the rest of the channel.
    const Track prior = *track;
    std::map<int, Keyframe> by_frame;
    for (const Keyframe& k : prior.keys) by_frame[k.frame] = k;
    for (size_t i = 0; i < values.size(); ++i) {
        const int frame = start + static_cast<int>(i) * step;
        Keyframe k;
        auto it = by_frame.find(frame);
        if (it != by_frame.end()) k = it->second;
        k.frame = frame;
        k.interp = Interp::Linear;
        const float v = static_cast<float>(offset + scale * values[i]);
        if (axis == 0) k.value.x = v;
        else if (axis == 1) k.value.y = v;
        else k.value.z = v;
        by_frame[frame] = k;
    }
    track->keys.clear();
    for (const auto& kv : by_frame) track->keys.push_back(kv.second);
    return ok({{"clip", c->name},
               {"node", node},
               {"channel", channel_name(channel)},
               {"axis", axis},
               {"samples", static_cast<int>(values.size())},
               {"start", start},
               {"end", start + static_cast<int>(values.size() - 1) * step},
               {"peak_amplitude", peak},
               {"mean_amplitude", sum / double(values.size())},
               {"track_created", created},
               {"keys_before", keys_before},
               {"keys_after", static_cast<int>(track->keys.size())},
               {"model", kModel}},
              "declared envelope keyed; no audio decoded");
}

AnimDomainResult nla_strip_repair_op(Scene& s, const json& /*op*/) {
    int dropped = 0, clamped = 0, fades_fixed = 0, repeat_fixed = 0;
    json dropped_names = json::array();
    std::vector<NlaStrip> kept;
    for (NlaStrip st : s.nla_strips) {
        const Clip* c = s.clip_named(st.clip);
        if (!c) {
            ++dropped;
            dropped_names.push_back(st.name);
            continue;
        }
        if (st.weight < 0.0 || st.weight > 1.0) {
            st.weight = std::clamp(st.weight, 0.0, 1.0);
            ++clamped;
        }
        if (st.repeat <= 0.0) { st.repeat = 1.0; ++repeat_fixed; }
        const int length = std::max(0, nla_strip_end(s, st) - st.start);
        if (length > 0 && st.fade_in + st.fade_out > length) {
            const double total = double(st.fade_in + st.fade_out);
            st.fade_in = static_cast<int>(std::floor(st.fade_in * length / total));
            st.fade_out = length - st.fade_in;
            ++fades_fixed;
        }
        if (st.fade_in < 0) st.fade_in = 0;
        if (st.fade_out < 0) st.fade_out = 0;
        kept.push_back(st);
    }
    s.nla_strips = std::move(kept);
    return ok({{"strips_dropped_missing_clip", dropped},
               {"dropped_names", dropped_names},
               {"weights_clamped", clamped},
               {"repeats_fixed", repeat_fixed},
               {"fades_scaled_to_length", fades_fixed},
               {"strips_after", static_cast<int>(s.nla_strips.size())},
               {"model", kModel}},
              "NLA strips repaired mechanically");
}

AnimDomainResult driver_repair_op(Scene& s, const json& /*op*/) {
    int disabled_missing = 0, disabled_cycle = 0, clamp_fixed = 0;
    json disabled_names = json::array();
    for (Driver& d : s.drivers) {
        if (d.clamp && d.min_value > d.max_value) {
            std::swap(d.min_value, d.max_value);
            ++clamp_fixed;
        }
        if (!d.enabled) continue;
        if (s.find_node(d.source_node) < 0 || s.find_node(d.target_node) < 0) {
            d.enabled = false;
            ++disabled_missing;
            disabled_names.push_back(d.name);
        }
    }
    // Break cycles one driver at a time: a driver that closes a cycle
    // among the still-enabled set is disabled and named. Disabled,
    // not deleted — the agent may re-enable after fixing the graph.
    for (Driver& d : s.drivers) {
        if (!d.enabled) continue;
        Driver probe = d;
        d.enabled = false;
        if (driver_creates_cycle(s, probe)) {
            ++disabled_cycle;
            disabled_names.push_back(d.name);
        } else {
            d.enabled = true;
        }
    }
    return ok({{"drivers_disabled_missing_node", disabled_missing},
               {"drivers_disabled_cycle", disabled_cycle},
               {"disabled_names", disabled_names},
               {"clamp_ranges_fixed", clamp_fixed},
               {"drivers_total", static_cast<int>(s.drivers.size())},
               {"model", kModel}},
              "drivers repaired by disabling, not deleting");
}

AnimDomainResult anim_domain_repair_pass_op(Scene& s, const json& op) {
    const json before = domain_audit_data(s);
    int keys_removed = 0, tracks_removed = 0;
    for (Clip& c : s.clips) {
        int tr = 0;
        keys_removed += clean_clip(c, tr);
        tracks_removed += tr;
    }
    const AnimDomainResult strips = nla_strip_repair_op(s, op);
    const AnimDomainResult drivers = driver_repair_op(s, op);
    const json after = domain_audit_data(s);
    return ok({{"issues_before", before["issues"]},
               {"issues_after", after["issues"]},
               {"healthy_after", after["healthy"]},
               {"keys_removed", keys_removed},
               {"tracks_removed", tracks_removed},
               {"strips", strips.data},
               {"drivers", drivers.data},
               {"unreferenced_clips_named_not_deleted",
                after["unreferenced_clips"]},
               {"model", kModel}},
              "animation domain repair pass complete");
}


// ---- v8 slice 8: animation round 2 ----------------------------------
// Bake deviation/adaptive bake (channels_bake territory judged, not
// rebranded: anim_bake/motion_bake_sampled already bake), clip
// reference audit/replace (replace_action territory), track
// overshoot, NLA blend sampling, driver sensitivity (the f-modifier
// territory: drivers are the expression layer, measured), and clip
// time reversal with tangents/eases mirrored and deviation measured.
// All behaviour claims are sampled through sample_clip_full /
// sample_animation / nla_strip_influence / driver_expression at
// integer frames; weights tracks are named and excluded from value
// sampling (sample_clip_full does not carry morph weights).
namespace {

const char* kModel2 =
    "measured by sampling the real clip/NLA/driver evaluators at "
    "integer frames (sample_clip_full, sample_animation, "
    "nla_strip_influence, driver_expression); reconstruction is "
    "piecewise-linear between declared/adaptive knots; weights "
    "tracks are named and excluded from value sampling";

Track sorted_track(const Track& t) {
    Track out = t;
    std::stable_sort(out.keys.begin(), out.keys.end(),
                     [](const Keyframe& a, const Keyframe& b) {
                         return a.frame < b.frame;
                     });
    std::vector<Keyframe> dedup;
    for (const Keyframe& k : out.keys) {
        if (!dedup.empty() && dedup.back().frame == k.frame)
            dedup.back() = k;
        else
            dedup.push_back(k);
    }
    out.keys = std::move(dedup);
    return out;
}

// True sampled values of one sorted non-weights track over its own
// key range, one entry per integer frame.
std::vector<Vec3> track_samples(const Track& t) {
    std::vector<Vec3> out;
    if (t.keys.empty()) return out;
    Clip one;
    one.name = "probe";
    one.tracks.push_back(t);
    const int a = t.keys.front().frame, b = t.keys.back().frame;
    out.reserve(static_cast<size_t>(b - a + 1));
    for (int f = a; f <= b; ++f) {
        std::vector<std::pair<std::string, AnimSample>> s;
        sample_clip_full(one, f, s);
        Vec3 v{0, 0, 0};
        if (!s.empty()) {
            if (t.channel == Channel::Location) v = s[0].second.location;
            else if (t.channel == Channel::Rotation) v = s[0].second.rotation_deg;
            else v = s[0].second.scale;
        }
        out.push_back(v);
    }
    return out;
}

struct DevStats {
    double max_err = 0.0;
    double sum_sq = 0.0;
    long long count = 0;
    int worst_frame = 0;
    double rms() const {
        return count ? std::sqrt(sum_sq / static_cast<double>(count)) : 0.0;
    }
    void add(double e, int frame) {
        if (e > max_err) { max_err = e; worst_frame = frame; }
        sum_sq += e * e;
        ++count;
    }
    void merge(const DevStats& o) {
        if (o.max_err > max_err) { max_err = o.max_err; worst_frame = o.worst_frame; }
        sum_sq += o.sum_sq;
        count += o.count;
    }
};

// Deviation of piecewise-linear reconstruction through `knots`
// (frame offsets into samples, ascending, covering both ends).
DevStats knot_deviation(const std::vector<Vec3>& samples, int first_frame,
                        const std::vector<int>& knots) {
    DevStats d;
    if (samples.empty() || knots.size() < 2) {
        if (samples.size() == 1) d.add(0.0, first_frame);
        return d;
    }
    size_t k = 0;
    for (size_t i = 0; i < samples.size(); ++i) {
        while (k + 1 < knots.size() &&
               static_cast<int>(i) > knots[k + 1])
            ++k;
        const int a = knots[k];
        const int b = knots[std::min(k + 1, knots.size() - 1)];
        Vec3 recon = samples[static_cast<size_t>(a)];
        if (b > a && static_cast<int>(i) > a) {
            const float u = static_cast<float>(static_cast<int>(i) - a) /
                            static_cast<float>(b - a);
            recon = lerp(samples[static_cast<size_t>(a)],
                         samples[static_cast<size_t>(b)], u);
        }
        d.add(len3(samples[i] - recon), first_frame + static_cast<int>(i));
    }
    return d;
}

std::vector<int> uniform_knots(int span, int step) {
    std::vector<int> knots;
    for (int i = 0; i < span; i += step) knots.push_back(i);
    if (knots.empty() || knots.back() != span) knots.push_back(span);
    return knots;
}

}  // namespace

AnimDomainResult clip_bake_deviation_report_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* c = need_clip(s, op, err);
    if (!c) return fail("clip_bake_deviation_report: " + err);
    const int step = static_cast<int>(num(op, "step", num(op, "bake_step", 4)));
    if (step < 1 || step > 10000)
        return fail("clip_bake_deviation_report: step must be in [1,10000]");
    json tracks = json::array();
    DevStats total;
    std::string worst_track;
    int weights_skipped = 0, empty_skipped = 0;
    long long sampled = 0;
    for (const Track& raw : c->tracks) {
        if (raw.keys.empty()) { ++empty_skipped; continue; }
        if (raw.channel == Channel::Weights) { ++weights_skipped; continue; }
        const Track t = sorted_track(raw);
        const int span = t.keys.back().frame - t.keys.front().frame;
        sampled += span + 1;
        if (sampled > 200000)
            return fail("clip_bake_deviation_report: clip spans too many "
                        "sampled frames (cap 200000)");
        const std::vector<Vec3> samples = track_samples(t);
        const std::vector<int> knots = uniform_knots(span, step);
        const DevStats d = knot_deviation(samples, t.keys.front().frame, knots);
        if (d.max_err > total.max_err)
            worst_track = t.node + ":" + channel_name(t.channel);
        total.merge(d);
        tracks.push_back({{"node", t.node},
                          {"channel", channel_name(t.channel)},
                          {"keys", static_cast<int>(t.keys.size())},
                          {"bake_keys", static_cast<int>(knots.size())},
                          {"start", t.keys.front().frame},
                          {"end", t.keys.back().frame},
                          {"max_deviation", d.max_err},
                          {"rms_deviation", d.rms()},
                          {"worst_frame", d.worst_frame}});
    }
    if (tracks.empty())
        return fail("clip_bake_deviation_report: clip '" + c->name +
                    "' has no usable (non-empty, non-weights) tracks");
    return ok({{"clip", c->name},
               {"step", step},
               {"tracks", tracks},
               {"max_deviation", total.max_err},
               {"rms_deviation", total.rms()},
               {"worst_track", worst_track},
               {"worst_frame", total.worst_frame},
               {"sampled_frames", sampled},
               {"weights_tracks_skipped", weights_skipped},
               {"empty_tracks_skipped", empty_skipped},
               {"model", kModel2}},
              "uniform bake deviation measured against the true curve");
}

AnimDomainResult clip_adaptive_bake_solve_op(Scene& s, const json& op) {
    std::string err;
    const Clip* src = need_clip(s, op, err);
    if (!src) return fail("clip_adaptive_bake_solve: " + err);
    const double tol = num(op, "tolerance", 0.01);
    if (!std::isfinite(tol) || tol <= 0.0)
        return fail("clip_adaptive_bake_solve: tolerance must be positive");
    const int uniform_step = static_cast<int>(num(op, "uniform_step", 4));
    if (uniform_step < 1 || uniform_step > 10000)
        return fail("clip_adaptive_bake_solve: uniform_step must be in [1,10000]");
    std::string into = str(op, "into", str(op, "to"));
    if (into.empty()) into = src->name + "_adaptive";
    if (into == src->name)
        return fail("clip_adaptive_bake_solve: into names the source clip '" +
                    into + "'; bake into a new clip");
    const bool replace = boolean(op, "replace", false);
    const int existing = s.find_clip(into);
    if (existing >= 0 && !replace)
        return fail("clip_adaptive_bake_solve: a clip named '" + into +
                    "' exists; pass replace=true to overwrite it");
    const std::string src_name = src->name;
    Clip baked;
    baked.name = into;
    baked.fps = src->fps;
    DevStats total, uniform_total;
    int keys_before = 0, weights_copied = 0, empty_dropped = 0;
    long long sampled = 0;
    json track_rows = json::array();
    for (const Track& raw : src->tracks) {
        keys_before += static_cast<int>(raw.keys.size());
        if (raw.keys.empty()) { ++empty_dropped; continue; }
        if (raw.channel == Channel::Weights) {
            baked.tracks.push_back(sorted_track(raw));
            ++weights_copied;
            continue;
        }
        const Track t = sorted_track(raw);
        const int first = t.keys.front().frame;
        const int span = t.keys.back().frame - first;
        sampled += span + 1;
        if (sampled > 200000)
            return fail("clip_adaptive_bake_solve: clip spans too many "
                        "sampled frames (cap 200000)");
        const std::vector<Vec3> samples = track_samples(t);
        // Adaptive subdivision: an interval is accepted when the
        // linear chord stays within tolerance of the true curve at
        // every integer frame inside it.
        std::set<int> knot_set{0, span};
        std::vector<std::pair<int, int>> stack{{0, span}};
        while (!stack.empty()) {
            const auto [a, b] = stack.back();
            stack.pop_back();
            if (b - a <= 1) continue;
            double worst = 0.0;
            for (int i = a + 1; i < b; ++i) {
                const float u = static_cast<float>(i - a) /
                                static_cast<float>(b - a);
                const Vec3 recon = lerp(samples[static_cast<size_t>(a)],
                                        samples[static_cast<size_t>(b)], u);
                worst = std::max(worst, len3(samples[static_cast<size_t>(i)] - recon));
            }
            if (worst > tol) {
                const int mid = a + (b - a) / 2;
                knot_set.insert(mid);
                stack.emplace_back(a, mid);
                stack.emplace_back(mid, b);
            }
        }
        const std::vector<int> knots(knot_set.begin(), knot_set.end());
        const DevStats d = knot_deviation(samples, first, knots);
        total.merge(d);
        const std::vector<int> uknots = uniform_knots(span, uniform_step);
        uniform_total.merge(knot_deviation(samples, first, uknots));
        Track out;
        out.node = t.node;
        out.channel = t.channel;
        for (int k : knots) {
            Keyframe key;
            key.frame = first + k;
            key.value = samples[static_cast<size_t>(k)];
            key.interp = Interp::Linear;
            out.keys.push_back(key);
        }
        track_rows.push_back({{"node", t.node},
                              {"channel", channel_name(t.channel)},
                              {"keys_before", static_cast<int>(t.keys.size())},
                              {"keys_after", static_cast<int>(out.keys.size())},
                              {"uniform_keys", static_cast<int>(uknots.size())},
                              {"max_deviation", d.max_err}});
        baked.tracks.push_back(std::move(out));
    }
    if (baked.tracks.empty())
        return fail("clip_adaptive_bake_solve: clip '" + src->name +
                    "' has no usable tracks to bake");
    const int keys_after = baked.key_count();
    if (existing >= 0) s.clips[static_cast<size_t>(existing)] = baked;
    else s.clips.push_back(baked);
    return ok({{"clip", src_name},
               {"into", into},
               {"tolerance", tol},
               {"tracks", track_rows},
               {"keys_before", keys_before},
               {"keys_after", keys_after},
               {"max_deviation", total.max_err},
               {"rms_deviation", total.rms()},
               {"within_tolerance", total.max_err <= tol},
               {"uniform_step", uniform_step},
               {"uniform_max_deviation", uniform_total.max_err},
               {"uniform_rms_deviation", uniform_total.rms()},
               {"weights_tracks_copied_unbaked", weights_copied},
               {"empty_tracks_dropped", empty_dropped},
               {"replaced_existing", existing >= 0},
               {"model", kModel2}},
              "adaptive bake solved to the declared tolerance; "
              "deviation measured at every integer frame");
}

AnimDomainResult clip_reference_audit_op(const Scene& s, const json& op) {
    const std::string only = clip_name(op);
    if (!only.empty() && !s.clip_named(only))
        return fail("clip_reference_audit: no clip named '" + only + "'");
    const Clip* active = s.active();
    std::map<std::string, int> name_count;
    for (const Clip& c : s.clips) ++name_count[c.name];
    json duplicates = json::array(), rows = json::array(),
         unreferenced = json::array(), dangling = json::array();
    for (const auto& kv : name_count)
        if (kv.second > 1) duplicates.push_back(kv.first);
    for (const NlaStrip& st : s.nla_strips)
        if (!s.clip_named(st.clip))
            dangling.push_back({{"strip", st.name},
                                {"clip", st.clip},
                                {"enabled", st.enabled}});
    for (const Clip& c : s.clips) {
        json users = json::array();
        for (const NlaStrip& st : s.nla_strips)
            if (st.clip == c.name)
                users.push_back({{"strip", st.name},
                                 {"enabled", st.enabled},
                                 {"additive", st.additive}});
        const bool is_active = active && active->name == c.name;
        const bool referenced = is_active || !users.empty();
        if (!referenced) unreferenced.push_back(c.name);
        if (!only.empty() && c.name != only) continue;
        rows.push_back({{"clip", c.name},
                        {"active", is_active},
                        {"strip_users", users},
                        {"user_count", static_cast<int>(users.size())},
                        {"referenced", referenced},
                        {"tracks", static_cast<int>(c.tracks.size())},
                        {"keys", c.key_count()}});
    }
    return ok({{"clips", rows},
               {"clip_count", static_cast<int>(s.clips.size())},
               {"active_clip", active ? json(active->name) : json(nullptr)},
               {"unreferenced_clips", unreferenced},
               {"dangling_strips", dangling},
               {"duplicate_clip_names", duplicates},
               {"healthy", dangling.empty() && duplicates.empty()},
               {"model", kModel2}},
              "clip references audited; unreferenced named, not deleted");
}

AnimDomainResult clip_reference_replace_solve_op(Scene& s, const json& op) {
    const std::string from =
        str(op, "from", str(op, "old", str(op, "clip")));
    const std::string to = str(op, "to", str(op, "new", str(op, "node")));
    if (from.empty() || to.empty())
        return fail("clip_reference_replace_solve: name from (old clip) "
                    "and to (new clip)");
    if (from == to)
        return fail("clip_reference_replace_solve: from and to are the "
                    "same clip '" + from + "'");
    if (!s.clip_named(to))
        return fail("clip_reference_replace_solve: no clip named '" + to +
                    "' to replace with");
    const bool replace_active = boolean(op, "replace_active", false);
    int referencing = 0;
    for (const NlaStrip& st : s.nla_strips)
        if (st.clip == from) ++referencing;
    const Clip* active = s.active();
    const bool active_is_from = active && active->name == from;
    if (referencing == 0 && !(replace_active && active_is_from))
        return fail("clip_reference_replace_solve: no NLA strip "
                    "references clip '" + from + "'" +
                    (active_is_from
                         ? " (it is the active clip; pass "
                           "replace_active=true to swap that too)"
                         : ""));
    auto dangling_count = [&] {
        int n = 0;
        for (const NlaStrip& st : s.nla_strips)
            if (!s.clip_named(st.clip)) ++n;
        return n;
    };
    const int dangling_before = dangling_count();
    json replaced = json::array();
    for (NlaStrip& st : s.nla_strips)
        if (st.clip == from) {
            st.clip = to;
            replaced.push_back(st.name);
        }
    bool active_replaced = false;
    if (replace_active && active_is_from) {
        s.active_clip = s.find_clip(to);
        active_replaced = true;
    }
    return ok({{"from", from},
               {"to", to},
               {"strips_replaced", static_cast<int>(replaced.size())},
               {"replaced_strips", replaced},
               {"active_replaced", active_replaced},
               {"active_clip",
                s.active() ? json(s.active()->name) : json(nullptr)},
               {"dangling_strips_before", dangling_before},
               {"dangling_strips_after", dangling_count()},
               {"model", kModel2}},
              "clip references replaced and counted");
}

AnimDomainResult track_overshoot_report_op(const Scene& s, const json& op) {
    std::string err;
    const Clip* c = need_clip(s, op, err);
    if (!c) return fail("track_overshoot_report: " + err);
    json tracks = json::array(), segments = json::array();
    double worst = 0.0;
    std::string worst_track;
    int weights_skipped = 0, segment_total = 0;
    long long sampled = 0;
    auto axis_of = [](Vec3 v, int a) { return a == 0 ? v.x : a == 1 ? v.y : v.z; };
    for (const Track& raw : c->tracks) {
        if (raw.keys.empty()) continue;
        if (raw.channel == Channel::Weights) { ++weights_skipped; continue; }
        const Track t = sorted_track(raw);
        const int first = t.keys.front().frame;
        const int span = t.keys.back().frame - first;
        sampled += span + 1;
        if (sampled > 200000)
            return fail("track_overshoot_report: clip spans too many "
                        "sampled frames (cap 200000)");
        const std::vector<Vec3> samples = track_samples(t);
        double key_min[3], key_max[3], samp_min[3], samp_max[3];
        for (int a = 0; a < 3; ++a) {
            key_min[a] = samp_min[a] = 1e300;
            key_max[a] = samp_max[a] = -1e300;
        }
        for (const Keyframe& k : t.keys)
            for (int a = 0; a < 3; ++a) {
                key_min[a] = std::min(key_min[a], double(axis_of(k.value, a)));
                key_max[a] = std::max(key_max[a], double(axis_of(k.value, a)));
            }
        for (Vec3 v : samples)
            for (int a = 0; a < 3; ++a) {
                samp_min[a] = std::min(samp_min[a], double(axis_of(v, a)));
                samp_max[a] = std::max(samp_max[a], double(axis_of(v, a)));
            }
        double over = 0.0;
        json over_axis = json::array();
        for (int a = 0; a < 3; ++a) {
            const double o = std::max({0.0, samp_max[a] - key_max[a],
                                       key_min[a] - samp_min[a]});
            over_axis.push_back(o);
            over = std::max(over, o);
        }
        if (over > worst) {
            worst = over;
            worst_track = t.node + ":" + channel_name(t.channel);
        }
        tracks.push_back(
            {{"node", t.node},
             {"channel", channel_name(t.channel)},
             {"key_min", json::array({key_min[0], key_min[1], key_min[2]})},
             {"key_max", json::array({key_max[0], key_max[1], key_max[2]})},
             {"sampled_min",
              json::array({samp_min[0], samp_min[1], samp_min[2]})},
             {"sampled_max",
              json::array({samp_max[0], samp_max[1], samp_max[2]})},
             {"overshoot_per_axis", over_axis},
             {"max_overshoot", over}});
        for (size_t i = 0; i + 1 < t.keys.size(); ++i) {
            const Keyframe& ka = t.keys[i];
            const Keyframe& kb = t.keys[i + 1];
            double seg_over = 0.0;
            int seg_axis = 0, seg_frame = ka.frame;
            for (int f = ka.frame + 1; f < kb.frame; ++f) {
                const Vec3 v = samples[static_cast<size_t>(f - first)];
                for (int a = 0; a < 3; ++a) {
                    const double lo = std::min(double(axis_of(ka.value, a)),
                                               double(axis_of(kb.value, a)));
                    const double hi = std::max(double(axis_of(ka.value, a)),
                                               double(axis_of(kb.value, a)));
                    const double o = std::max({0.0, double(axis_of(v, a)) - hi,
                                               lo - double(axis_of(v, a))});
                    if (o > seg_over) { seg_over = o; seg_axis = a; seg_frame = f; }
                }
            }
            if (seg_over > 1e-9) {
                ++segment_total;
                if (segments.size() < 200)
                    segments.push_back(
                        {{"node", t.node},
                         {"channel", channel_name(t.channel)},
                         {"from_frame", ka.frame},
                         {"to_frame", kb.frame},
                         {"interp", ka.interp == Interp::Step ? "step"
                                    : ka.interp == Interp::Linear ? "linear"
                                                                  : "bezier"},
                         {"ease", ease_name(ka.ease)},
                         {"max_overshoot", seg_over},
                         {"axis", seg_axis},
                         {"worst_frame", seg_frame}});
            }
        }
    }
    if (tracks.empty())
        return fail("track_overshoot_report: clip '" + c->name +
                    "' has no usable (non-empty, non-weights) tracks");
    return ok({{"clip", c->name},
               {"tracks", tracks},
               {"overshoot_segments", segments},
               {"overshoot_segment_count", segment_total},
               {"max_overshoot", worst},
               {"worst_track", worst_track},
               {"weights_tracks_skipped", weights_skipped},
               {"model", kModel2}},
              "sampled range judged against key range; overshoot "
              "segments named");
}

AnimDomainResult nla_blend_sample_report_op(const Scene& s, const json& op) {
    if (s.nla_strips.empty() && !s.active())
        return fail("nla_blend_sample_report: no NLA strips and no "
                    "active clip; nothing to blend");
    int start = static_cast<int>(num(op, "start", 0));
    int end = static_cast<int>(num(op, "end", 0));
    if (!op.contains("start") || !op.contains("end")) {
        int lo = 0, hi = 0;
        bool have = false;
        for (const NlaStrip& st : s.nla_strips) {
            const int e = nla_strip_end(s, st);
            if (!have) { lo = st.start; hi = std::max(st.start, e); have = true; }
            lo = std::min(lo, st.start);
            hi = std::max(hi, e);
        }
        if (!have && s.active()) {
            lo = s.active()->start();
            hi = s.active()->end();
            have = true;
        }
        if (!op.contains("start")) start = lo;
        if (!op.contains("end")) end = hi;
    }
    if (end < start || end - start > 511)
        return fail("nla_blend_sample_report: frame range must span "
                    "[0,511] frames; declare start/end for a window");
    json rows = json::array();
    std::map<std::string, double> max_influence;
    std::map<std::string, int> active_frames;
    std::map<std::string, std::pair<double, double>> channel_range;
    for (int f = start; f <= end; ++f) {
        json influences = json::object();
        for (const NlaStrip& st : s.nla_strips) {
            const double inf = nla_strip_influence(s, st, f, nullptr);
            influences[st.name] = inf;
            max_influence[st.name] = std::max(max_influence[st.name], inf);
            if (inf > 0.0) ++active_frames[st.name];
        }
        std::vector<std::pair<std::string, AnimSample>> samples;
        sample_animation(s, f, samples);
        json blended = json::array();
        for (const auto& kv : samples) {
            json row = {{"node", kv.first}};
            auto add_channel = [&](const char* name, Vec3 v, bool has) {
                if (!has) return;
                row[name] = json::array({v.x, v.y, v.z});
                const std::string key = kv.first + ":" + name;
                const double mag = len3(v);
                auto it = channel_range.find(key);
                if (it == channel_range.end())
                    channel_range[key] = {mag, mag};
                else {
                    it->second.first = std::min(it->second.first, mag);
                    it->second.second = std::max(it->second.second, mag);
                }
            };
            add_channel("location", kv.second.location, kv.second.has_location);
            add_channel("rotation", kv.second.rotation_deg, kv.second.has_rotation);
            add_channel("scale", kv.second.scale, kv.second.has_scale);
            blended.push_back(row);
        }
        rows.push_back({{"frame", f},
                        {"influences", influences},
                        {"blended", blended}});
    }
    json strips = json::array();
    for (const NlaStrip& st : s.nla_strips)
        strips.push_back({{"strip", st.name},
                          {"clip", st.clip},
                          {"enabled", st.enabled},
                          {"additive", st.additive},
                          {"max_influence", max_influence[st.name]},
                          {"active_frames", active_frames[st.name]}});
    json ranges = json::array();
    for (const auto& kv : channel_range)
        ranges.push_back({{"channel", kv.first},
                          {"magnitude_min", kv.second.first},
                          {"magnitude_max", kv.second.second},
                          {"magnitude_range", kv.second.second - kv.second.first}});
    return ok({{"start", start},
               {"end", end},
               {"frames", rows},
               {"strips", strips},
               {"blended_channel_ranges", ranges},
               {"active_clip",
                s.active() ? json(s.active()->name) : json(nullptr)},
               {"model", kModel2}},
              "per-frame strip influences and blended values measured "
              "(active clip is the base layer)");
}

namespace {

// Source values of one driver over a frame range, read exactly as
// apply_drivers reads them: animation stack first, live node fallback.
std::vector<double> driver_source_values(const Scene& s, const Driver& d,
                                         int start, int end) {
    std::vector<double> xs;
    for (int f = start; f <= end; ++f) {
        std::vector<std::pair<std::string, AnimSample>> samples;
        sample_animation(s, f, samples);
        double x = 0.0;
        bool found = false;
        for (const auto& kv : samples) {
            if (kv.first != d.source_node) continue;
            const AnimSample& a = kv.second;
            Vec3 v;
            bool has = false;
            if (d.source_channel == Channel::Location) { v = a.location; has = a.has_location; }
            else if (d.source_channel == Channel::Rotation) { v = a.rotation_deg; has = a.has_rotation; }
            else if (d.source_channel == Channel::Scale) { v = a.scale; has = a.has_scale; }
            if (has) {
                x = d.source_axis == 0 ? v.x : d.source_axis == 1 ? v.y : v.z;
                found = true;
            }
        }
        if (!found) {
            if (const Node* n = s.node_by_name(d.source_node)) {
                const Vec3 v = d.source_channel == Channel::Location
                                   ? n->translation
                                   : d.source_channel == Channel::Rotation
                                         ? n->rotation_deg
                                         : n->scale;
                x = d.source_axis == 0 ? v.x : d.source_axis == 1 ? v.y : v.z;
                found = true;
            }
        }
        if (found) xs.push_back(x);
    }
    return xs;
}

}  // namespace

AnimDomainResult driver_sensitivity_report_op(const Scene& s, const json& op) {
    const double delta = num(op, "delta", 0.1);
    if (!std::isfinite(delta) || delta <= 0.0)
        return fail("driver_sensitivity_report: delta must be positive");
    const int start = static_cast<int>(num(op, "start", 1));
    const int end = static_cast<int>(num(op, "end", 48));
    if (end < start || end - start > 10000)
        return fail("driver_sensitivity_report: frame range must span "
                    "[0,10000] frames");
    const std::string only = str(op, "driver", str(op, "name", str(op, "clip")));
    if (!only.empty()) {
        bool found = false;
        for (const Driver& d : s.drivers) found = found || d.name == only;
        if (!found)
            return fail("driver_sensitivity_report: no driver named '" +
                        only + "'");
    }
    json rows = json::array(), dead = json::array();
    for (const Driver& d : s.drivers) {
        if (!only.empty() && d.name != only) continue;
        const bool missing_source = s.find_node(d.source_node) < 0;
        const bool missing_target = s.find_node(d.target_node) < 0;
        const std::vector<double> xs =
            missing_source ? std::vector<double>{}
                           : driver_source_values(s, d, start, end);
        double gain_sum = 0.0, abs_sum = 0.0, max_abs = 0.0;
        double out_min = 0.0, out_max = 0.0;
        int saturated = 0, sign_changes = 0, prev_sign = 0;
        Driver unclamped = d;
        unclamped.clamp = false;
        for (size_t i = 0; i < xs.size(); ++i) {
            const double x = xs[i];
            const double gain =
                (driver_expression(d, x + delta) -
                 driver_expression(d, x - delta)) /
                (2.0 * delta);
            gain_sum += gain;
            abs_sum += std::fabs(gain);
            max_abs = std::max(max_abs, std::fabs(gain));
            const int sign = gain > 1e-12 ? 1 : gain < -1e-12 ? -1 : 0;
            if (sign && prev_sign && sign != prev_sign) ++sign_changes;
            if (sign) prev_sign = sign;
            const double y = driver_expression(d, x);
            if (i == 0) out_min = out_max = y;
            out_min = std::min(out_min, y);
            out_max = std::max(out_max, y);
            if (d.clamp) {
                const double raw = driver_expression(unclamped, x);
                if (raw < d.min_value || raw > d.max_value) ++saturated;
            }
        }
        const bool is_dead = !xs.empty() && max_abs <= 1e-12;
        if (is_dead) dead.push_back(d.name);
        const double n = xs.empty() ? 1.0 : static_cast<double>(xs.size());
        rows.push_back({{"name", d.name},
                        {"enabled", d.enabled},
                        {"source", d.source_node},
                        {"target", d.target_node},
                        {"mode", d.mode},
                        {"missing_source", missing_source},
                        {"missing_target", missing_target},
                        {"sampled_frames", static_cast<int>(xs.size())},
                        {"mean_gain", gain_sum / n},
                        {"mean_abs_gain", abs_sum / n},
                        {"max_abs_gain", max_abs},
                        {"gain_sign_changes", sign_changes},
                        {"output_min", out_min},
                        {"output_max", out_max},
                        {"clamp", d.clamp},
                        {"clamp_saturated_frac",
                         xs.empty() ? 0.0 : saturated / n},
                        {"dead", is_dead}});
    }
    return ok({{"delta", delta},
               {"start", start},
               {"end", end},
               {"drivers", rows},
               {"driver_count", static_cast<int>(rows.size())},
               {"dead_drivers", dead},
               {"model", kModel2}},
              "driver gain measured by central difference at the "
              "declared delta; dead drivers named");
}

namespace {

Ease reversed_ease(Ease e) {
    switch (e) {
        case Ease::SineIn: return Ease::SineOut;
        case Ease::SineOut: return Ease::SineIn;
        case Ease::QuadIn: return Ease::QuadOut;
        case Ease::QuadOut: return Ease::QuadIn;
        case Ease::CubicIn: return Ease::CubicOut;
        case Ease::CubicOut: return Ease::CubicIn;
        case Ease::QuartIn: return Ease::QuartOut;
        case Ease::QuartOut: return Ease::QuartIn;
        case Ease::ExpoIn: return Ease::ExpoOut;
        case Ease::ExpoOut: return Ease::ExpoIn;
        case Ease::CircIn: return Ease::CircOut;
        case Ease::CircOut: return Ease::CircIn;
        case Ease::BackIn: return Ease::BackOut;
        case Ease::BackOut: return Ease::BackIn;
        case Ease::BounceIn: return Ease::BounceOut;
        case Ease::BounceOut: return Ease::BounceIn;
        case Ease::ElasticIn: return Ease::ElasticOut;
        case Ease::ElasticOut: return Ease::ElasticIn;
        default: return e;  // None and every *InOut are self-reverse
    }
}

}  // namespace

AnimDomainResult clip_time_reverse_solve_op(Scene& s, const json& op) {
    std::string err;
    const Clip* src = need_clip(s, op, err);
    if (!src) return fail("clip_time_reverse_solve: " + err);
    if (src->key_count() == 0)
        return fail("clip_time_reverse_solve: clip '" + src->name +
                    "' has no keys to reverse");
    std::string into = str(op, "into", str(op, "to", str(op, "node")));
    if (into.empty()) into = src->name + "_reversed";
    if (into == src->name)
        return fail("clip_time_reverse_solve: into names the source "
                    "clip '" + into + "'; reverse into a new clip");
    const bool replace = boolean(op, "replace", false);
    const int existing = s.find_clip(into);
    if (existing >= 0 && !replace)
        return fail("clip_time_reverse_solve: a clip named '" + into +
                    "' exists; pass replace=true to overwrite it");
    const int start = src->start(), end = src->end();
    if (end - start > 20000)
        return fail("clip_time_reverse_solve: clip span exceeds 20000 frames");
    Clip reversed;
    reversed.name = into;
    reversed.fps = src->fps;
    int step_inserted = 0, weights_tracks = 0;
    for (const Track& raw : src->tracks) {
        const Track t = sorted_track(raw);
        if (t.channel == Channel::Weights) ++weights_tracks;
        Track out;
        out.node = t.node;
        out.channel = t.channel;
        const int n = static_cast<int>(t.keys.size());
        for (int i = n - 1; i >= 0; --i) {
            const Keyframe& k = t.keys[static_cast<size_t>(i)];
            Keyframe rk;
            rk.frame = start + end - k.frame;
            rk.value = k.value;
            rk.weights = k.weights;
            // Segment leaving rk mirrors the original segment that
            // arrived at k; tangents swap sides and negate. A zero
            // (auto) tangent stays zero and the evaluator's
            // Catmull-Rom slope mirrors itself.
            rk.in_tan = -k.out_tan;
            rk.out_tan = -k.in_tan;
            if (i > 0) {
                rk.interp = t.keys[static_cast<size_t>(i - 1)].interp;
                rk.ease = reversed_ease(t.keys[static_cast<size_t>(i - 1)].ease);
            } else {
                rk.interp = Interp::Linear;
                rk.ease = Ease::None;
            }
            out.keys.push_back(rk);
            // A reversed step segment holds the earlier value from
            // one frame after rk; without the inserted key the
            // reversed clip would hold the later value instead.
            if (i > 0 &&
                t.keys[static_cast<size_t>(i - 1)].interp == Interp::Step &&
                k.frame - t.keys[static_cast<size_t>(i - 1)].frame > 1) {
                Keyframe hold;
                hold.frame = rk.frame + 1;
                hold.value = t.keys[static_cast<size_t>(i - 1)].value;
                hold.weights = t.keys[static_cast<size_t>(i - 1)].weights;
                hold.interp = Interp::Step;
                out.keys.push_back(hold);
                ++step_inserted;
            }
        }
        reversed.tracks.push_back(std::move(out));
    }
    // Measured deviation: reversed(f) against original(start+end-f)
    // at every integer frame, matched by node and channel presence.
    DevStats dev;
    for (int f = start; f <= end; ++f) {
        std::vector<std::pair<std::string, AnimSample>> a, b;
        sample_clip_full(*src, start + end - f, a);
        sample_clip_full(reversed, f, b);
        for (const auto& kv : a) {
            const AnimSample* match = nullptr;
            for (const auto& other : b)
                if (other.first == kv.first) match = &other.second;
            if (!match) continue;
            if (kv.second.has_location && match->has_location)
                dev.add(len3(kv.second.location - match->location), f);
            if (kv.second.has_rotation && match->has_rotation)
                dev.add(len3(kv.second.rotation_deg - match->rotation_deg), f);
            if (kv.second.has_scale && match->has_scale)
                dev.add(len3(kv.second.scale - match->scale), f);
        }
    }
    const std::string src_name = src->name;
    const int keys_before = src->key_count();
    const int keys_after = reversed.key_count();
    if (existing >= 0) s.clips[static_cast<size_t>(existing)] = reversed;
    else s.clips.push_back(reversed);
    return ok({{"clip", src_name},
               {"into", into},
               {"start", start},
               {"end", end},
               {"keys_before", keys_before},
               {"keys_after", keys_after},
               {"step_keys_inserted", step_inserted},
               {"weights_tracks_reversed_unmeasured", weights_tracks},
               {"max_deviation", dev.max_err},
               {"rms_deviation", dev.rms()},
               {"replaced_existing", existing >= 0},
               {"model", kModel2}},
              "clip reversed with mirrored tangents/eases; deviation "
              "against reversed sampling measured");
}

}  // namespace kiln
