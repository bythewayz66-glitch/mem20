#include "seqdomain.hpp"

#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

SeqDomainResult fail(const std::string& msg) {
    SeqDomainResult r;
    r.ok = false;
    r.message = msg;
    return r;
}
SeqDomainResult ok(const std::string& msg, json data) {
    SeqDomainResult r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

bool str_param(const json& op, const char* k, std::string& out,
               const std::string& dflt = "") {
    out = dflt;
    auto it = op.find(k);
    if (it == op.end()) return true;
    if (!it->is_string()) return false;
    out = it->get<std::string>();
    return true;
}
bool num_param(const json& op, const char* k, double& out, double dflt) {
    out = dflt;
    auto it = op.find(k);
    if (it == op.end()) return true;
    if (!it->is_number() || !std::isfinite(it->get<double>())) return false;
    out = it->get<double>();
    return true;
}
bool bool_param(const json& op, const char* k, bool& out, bool dflt) {
    out = dflt;
    auto it = op.find(k);
    if (it == op.end()) return true;
    if (!it->is_boolean()) return false;
    out = it->get<bool>();
    return true;
}
double jnum(const json& j, const char* k, double dflt) {
    auto it = j.find(k);
    if (it != j.end() && it->is_number() &&
        std::isfinite(it->get<double>()))
        return it->get<double>();
    return dflt;
}
std::string jstr(const json& j, const char* k,
                 const std::string& dflt = "") {
    auto it = j.find(k);
    if (it != j.end() && it->is_string()) return it->get<std::string>();
    return dflt;
}

// ---------------------------------------------------------------- strips

struct StripJ {
    std::string name, kind = "scene", camera, texture, path, mask, group;
    int channel = 0, start = 1, duration = 24, source_in = 1;
    int fade_in = 0, fade_out = 0;
    double speed = 1.0, opacity = 1.0, gain = 1.0;
    double scale = 1.0, offset_x = 0.0, offset_y = 0.0;
    json retiming = json::array();
    int end() const { return start + duration - 1; }
    bool covers(int f) const { return f >= start && f <= end(); }
    bool visual() const { return kind != "audio"; }
    double fade_factor(int f) const {
        double a = 1.0;
        if (fade_in > 0 && f - start < fade_in)
            a *= double(f - start + 1) / fade_in;
        if (fade_out > 0 && end() - f < fade_out)
            a *= double(end() - f + 1) / fade_out;
        return std::max(0.0, std::min(1.0, a));
    }
    double alpha_at(int f) const {
        return std::max(0.0, std::min(1.0, opacity * fade_factor(f)));
    }
    double speed_at_step(int step) const {
        if (!retiming.is_array() || retiming.empty()) return speed;
        int at = 0;
        double last = speed;
        for (const json& seg : retiming) {
            if (!seg.is_object()) continue;
            const int d = int(std::llround(jnum(seg, "duration", 0)));
            const double sp = jnum(seg, "speed", 0);
            if (d <= 0 || !(sp > 0)) continue;
            last = sp;
            if (step < at + d) return sp;
            at += d;
        }
        return last;
    }
    int scene_frame(int f) const {
        const int d = f - start;
        if (!retiming.is_array() || retiming.empty())
            return source_in + int(std::llround(d * speed));
        double acc = 0.0;
        int remaining = d;
        double last = speed;
        for (const json& seg : retiming) {
            if (remaining <= 0) break;
            if (!seg.is_object()) continue;
            const int sd = int(std::llround(jnum(seg, "duration", 0)));
            const double sp = jnum(seg, "speed", 0);
            if (sd <= 0 || !(sp > 0)) continue;
            last = sp;
            const int take = std::min(remaining, sd);
            acc += take * sp;
            remaining -= take;
        }
        if (remaining > 0) acc += remaining * last;
        return source_in + int(std::llround(acc));
    }
};

std::vector<StripJ> strips_of(const Scene& s) {
    std::vector<StripJ> out;
    if (!s.seq.strips.is_array()) return out;
    for (const json& j : s.seq.strips) {
        if (!j.is_object()) continue;
        StripJ st;
        st.name = jstr(j, "name");
        st.kind = jstr(j, "kind", "scene");
        st.camera = jstr(j, "camera");
        st.texture = jstr(j, "texture");
        st.path = jstr(j, "path");
        st.mask = jstr(j, "mask");
        st.group = jstr(j, "group");
        st.channel = int(std::llround(jnum(j, "channel", 0)));
        st.start = int(std::llround(jnum(j, "start", 1)));
        st.duration = int(std::llround(jnum(j, "duration", 24)));
        st.source_in = int(std::llround(jnum(j, "source_in", 1)));
        st.fade_in = int(std::llround(jnum(j, "fade_in", 0)));
        st.fade_out = int(std::llround(jnum(j, "fade_out", 0)));
        st.speed = jnum(j, "speed", 1.0);
        st.opacity = jnum(j, "opacity", 1.0);
        st.gain = jnum(j, "gain", 1.0);
        st.scale = jnum(j, "scale", 1.0);
        st.offset_x = jnum(j, "offset_x", 0.0);
        st.offset_y = jnum(j, "offset_y", 0.0);
        if (j.contains("retiming") && j["retiming"].is_array())
            st.retiming = j["retiming"];
        out.push_back(st);
    }
    return out;
}

int find_strip(const std::vector<StripJ>& v, const std::string& name) {
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].name == name) return int(i);
    return -1;
}
json* strip_json(Scene& s, const std::string& name) {
    if (!s.seq.strips.is_array()) return nullptr;
    for (json& j : s.seq.strips)
        if (j.is_object() && jstr(j, "name") == name) return &j;
    return nullptr;
}
int timeline_frames(const std::vector<StripJ>& v) {
    int t = 0;
    for (const StripJ& st : v) t = std::max(t, st.end());
    return t;
}

json retiming_stats(const StripJ& st) {
    int repeats = 0, skips = 0;
    int prev = st.scene_frame(st.start);
    for (int f = st.start + 1; f <= st.end(); ++f) {
        const int cur = st.scene_frame(f);
        if (cur == prev) ++repeats;
        if (cur > prev + 1) skips += cur - prev - 1;
        prev = cur;
    }
    double mn = 1e30, mx = 0.0, max_step = 0.0;
    double prev_speed = st.speed_at_step(0);
    for (int step = 0; step < st.duration; ++step) {
        const double sp = st.speed_at_step(step);
        mn = std::min(mn, sp);
        mx = std::max(mx, sp);
        if (step > 0)
            max_step = std::max(max_step, std::fabs(sp - prev_speed));
        prev_speed = sp;
    }
    if (st.duration <= 0) { mn = 0; mx = 0; }
    const int source_out = st.scene_frame(st.end());
    return {{"strip", st.name},
            {"kind", st.kind},
            {"start", st.start},
            {"duration", st.duration},
            {"source_in", st.source_in},
            {"source_out", source_out},
            {"source_span", source_out - st.source_in},
            {"mean_speed",
             st.duration > 1
                 ? double(source_out - st.source_in) / (st.duration - 1)
                 : st.speed},
            {"min_speed", mn},
            {"max_speed", mx},
            {"max_speed_step", max_step},
            {"repeated_source_frames", repeats},
            {"skipped_source_frames", skips},
            {"segments", st.retiming},
            {"segment_count",
             st.retiming.is_array() ? int(st.retiming.size()) : 0},
            {"model",
             "piecewise-constant speed per timeline frame; source "
             "frame = source_in + round(integral of segment speeds)"}};
}

}  // namespace

SeqDomainResult seq_retiming_report_op(const Scene& s, const json& op) {
    std::string name;
    if (!str_param(op, "strip", name))
        return fail("seq_retiming_report: 'strip' must be a string");
    const auto v = strips_of(s);
    json arr = json::array();
    if (!name.empty()) {
        const int i = find_strip(v, name);
        if (i < 0)
            return fail("seq_retiming_report: no strip named '" + name + "'");
        if (v[size_t(i)].kind != "scene")
            return fail("seq_retiming_report: strip '" + name + "' is " +
                        v[size_t(i)].kind +
                        "; retiming maps scene frames, scene strips only");
        arr.push_back(retiming_stats(v[size_t(i)]));
    } else {
        for (const StripJ& st : v)
            if (st.kind == "scene") arr.push_back(retiming_stats(st));
    }
    return ok("retiming measured for " + std::to_string(arr.size()) +
                  " scene strips",
              {{"strips", arr}, {"strip_count", int(arr.size())}});
}

SeqDomainResult seq_retiming_solve_op(Scene& s, const json& op) {
    std::string name;
    double from = 0, to = 0, tstart = 0, tframes = 0;
    bool clear = false;
    if (!str_param(op, "strip", name) || name.empty())
        return fail("seq_retiming_solve: needs a strip 'strip' name");
    if (!bool_param(op, "clear", clear, false))
        return fail("seq_retiming_solve: 'clear' must be a boolean");
    const auto v = strips_of(s);
    const int i = find_strip(v, name);
    if (i < 0) return fail("seq_retiming_solve: no strip named '" + name + "'");
    const StripJ st = v[size_t(i)];
    if (st.kind != "scene")
        return fail("seq_retiming_solve: strip '" + name + "' is " + st.kind +
                    "; retiming maps scene frames, scene strips only");
    json* sj = strip_json(s, name);
    const json before = retiming_stats(st);
    if (clear) {
        (*sj)["retiming"] = json::array();
        StripJ after_st = st;
        after_st.retiming = json::array();
        return ok("retiming cleared on '" + name + "'; constant speed " +
                      std::to_string(st.speed),
                  {{"strip", name}, {"cleared", true},
                   {"before", before}, {"after", retiming_stats(after_st)}});
    }
    if (!num_param(op, "from_speed", from, st.speed) ||
        !num_param(op, "to_speed", to, st.speed) ||
        !num_param(op, "transition_start", tstart, 0) ||
        !num_param(op, "transition_frames", tframes, 0))
        return fail("seq_retiming_solve: speed/transition fields must be numbers");
    const int start_off = int(std::llround(tstart));
    const int frames = int(std::llround(tframes));
    if (!(from > 0) || from > 16 || !(to > 0) || to > 16)
        return fail("seq_retiming_solve: speeds must be in (0, 16]");
    if (frames < 1)
        return fail("seq_retiming_solve: 'transition_frames' must be >= 1");
    if (start_off < 0 || start_off + frames > st.duration)
        return fail("seq_retiming_solve: transition [" +
                    std::to_string(start_off) + ", " +
                    std::to_string(start_off + frames) +
                    ") exceeds strip duration " +
                    std::to_string(st.duration) + " frames");
    json segs = json::array();
    auto push_seg = [&](int dur, double sp) {
        if (dur <= 0) return;
        if (!segs.empty() &&
            std::fabs(jnum(segs.back(), "speed", 0) - sp) < 1e-12) {
            segs.back()["duration"] =
                int(std::llround(jnum(segs.back(), "duration", 0))) + dur;
            return;
        }
        segs.push_back({{"duration", dur}, {"speed", sp}});
    };
    push_seg(start_off, from);
    for (int k = 0; k < frames; ++k)
        push_seg(1, from + (to - from) * double(k + 1) / frames);
    push_seg(st.duration - start_off - frames, to);
    (*sj)["retiming"] = segs;
    (*sj)["speed"] = from;
    StripJ after_st = st;
    after_st.retiming = segs;
    after_st.speed = from;
    const json after = retiming_stats(after_st);
    return ok("retiming transition solved on '" + name + "': " +
                  std::to_string(from) + " -> " + std::to_string(to) +
                  " over " + std::to_string(frames) + " frames",
              {{"strip", name}, {"from_speed", from}, {"to_speed", to},
               {"transition_start", start_off},
               {"transition_frames", frames},
               {"before", before}, {"after", after},
               {"model",
                "linear speed ramp discretized per frame; last "
                "transition frame reaches to_speed"}});
}

namespace {

json transition_pair(const StripJ& a, const StripJ& b) {
    const int lo = std::max(a.start, b.start);
    const int hi = std::min(a.end(), b.end());
    const int overlap = hi >= lo ? hi - lo + 1 : 0;
    const int gap = b.start - a.end() - 1;
    std::string kind;
    if (overlap > 0 && b.fade_in > 0 && a.fade_out > 0)
        kind = "crossfade_both_ramps";
    else if (overlap > 0 && b.fade_in > 0)
        kind = "crossfade_in_over";
    else if (overlap > 0)
        kind = "overlap_hard";
    else if (gap == 0 && a.fade_out > 0 && b.fade_in > 0)
        kind = "dip_adjacent";
    else if (gap == 0)
        kind = "hard_cut";
    else if (gap > 0)
        kind = "gap";
    else
        kind = "separated";
    double sum_min = 0, sum_max = 0, sum_mean = 0;
    if (overlap > 0) {
        sum_min = 1e30;
        for (int f = lo; f <= hi; ++f) {
            const double va = a.visual() ? a.alpha_at(f)
                                         : a.gain * a.fade_factor(f);
            const double vb = b.visual() ? b.alpha_at(f)
                                         : b.gain * b.fade_factor(f);
            sum_min = std::min(sum_min, va + vb);
            sum_max = std::max(sum_max, va + vb);
            sum_mean += va + vb;
        }
        sum_mean /= overlap;
    }
    return {{"a", a.name}, {"b", b.name},
            {"a_kind", a.kind}, {"b_kind", b.kind},
            {"transition", kind},
            {"overlap_frames", overlap},
            {"gap_frames", std::max(0, gap)},
            {"a_fade_out", a.fade_out}, {"b_fade_in", b.fade_in},
            {"a_channel", a.channel}, {"b_channel", b.channel},
            {"profile_sum_min", overlap ? json(sum_min) : json(nullptr)},
            {"profile_sum_max", overlap ? json(sum_max) : json(nullptr)},
            {"profile_sum_mean", overlap ? json(sum_mean) : json(nullptr)},
            {"dip_below_one",
             overlap && a.visual() ? json(std::max(0.0, 1.0 - sum_min))
                                   : json(nullptr)}};
}

}  // namespace

SeqDomainResult seq_transition_report_op(const Scene& s, const json& op) {
    std::string an, bn;
    if (!str_param(op, "a", an) || !str_param(op, "b", bn))
        return fail("seq_transition_report: 'a'/'b' must be strings");
    const auto v = strips_of(s);
    json arr = json::array();
    if (!an.empty() || !bn.empty()) {
        const int ia = find_strip(v, an), ib = find_strip(v, bn);
        if (ia < 0 || ib < 0)
            return fail("seq_transition_report: no strip named '" +
                        (ia < 0 ? an : bn) + "'");
        arr.push_back(transition_pair(v[size_t(ia)], v[size_t(ib)]));
    } else {
        for (size_t i = 0; i < v.size(); ++i)
            for (size_t k = 0; k < v.size(); ++k) {
                if (i == k) continue;
                const StripJ& a = v[i];
                const StripJ& b = v[k];
                if (a.visual() != b.visual()) continue;
                // b starts during a, or right after a ends (cut/gap
                // boundary): the transitions an editor can judge.
                if (b.start > a.start && b.start <= a.end() + 1)
                    arr.push_back(transition_pair(a, b));
            }
    }
    std::map<std::string, int> counts;
    double worst_dip = 0;
    for (const json& t : arr) {
        counts[jstr(t, "transition")]++;
        if (!t["dip_below_one"].is_null())
            worst_dip = std::max(worst_dip, t["dip_below_one"].get<double>());
    }
    json cj = json::object();
    for (auto& kv : counts) cj[kv.first] = kv.second;
    return ok(std::to_string(arr.size()) + " transitions measured",
              {{"transitions", arr},
               {"transition_count", int(arr.size())},
               {"by_kind", cj},
               {"worst_dip_below_one", worst_dip},
               {"model",
                "visual profile is alpha_a+alpha_b over the overlap; "
                "audio profile is gain*fade factor summed"}});
}

SeqDomainResult seq_transition_solve_op(Scene& s, const json& op) {
    std::string an, bn;
    double frames_d = 0;
    if (!str_param(op, "a", an) || !str_param(op, "b", bn) ||
        an.empty() || bn.empty())
        return fail("seq_transition_solve: needs strip names 'a' and 'b'");
    if (!num_param(op, "frames", frames_d, 0))
        return fail("seq_transition_solve: 'frames' must be a number");
    const int frames = int(std::llround(frames_d));
    if (frames < 1)
        return fail("seq_transition_solve: 'frames' must be >= 1");
    const auto v = strips_of(s);
    const int ia = find_strip(v, an), ib = find_strip(v, bn);
    if (ia < 0 || ib < 0)
        return fail("seq_transition_solve: no strip named '" +
                    (ia < 0 ? an : bn) + "'");
    StripJ a = v[size_t(ia)], b = v[size_t(ib)];
    if (a.visual() != b.visual())
        return fail("seq_transition_solve: '" + an + "' (" + a.kind +
                    ") and '" + bn + "' (" + b.kind +
                    ") are different classes; visual with visual, "
                    "audio with audio");
    const int overlap =
        std::min(a.end(), b.end()) - std::max(a.start, b.start) + 1;
    if (overlap < frames)
        return fail("seq_transition_solve: strips overlap " +
                    std::to_string(std::max(0, overlap)) +
                    " frames; a " + std::to_string(frames) +
                    "-frame transition needs that much overlap — move "
                    "the strips first (seq_group_shift_solve), fades "
                    "are not stretched past the overlap");
    const json before = transition_pair(a, b);
    json* aj = strip_json(s, an);
    json* bj = strip_json(s, bn);
    bool channel_moved = false;
    if (a.visual() && b.channel <= a.channel) {
        (*bj)["channel"] = a.channel + 1;
        b.channel = a.channel + 1;
        channel_moved = true;
    }
    (*aj)["fade_out"] = frames;
    (*bj)["fade_in"] = frames;
    a.fade_out = frames;
    b.fade_in = frames;
    return ok("transition solved " + an + " -> " + bn + " over " +
                  std::to_string(frames) + " frames",
              {{"a", an}, {"b", bn}, {"frames", frames},
               {"channel_moved", channel_moved},
               {"before", before}, {"after", transition_pair(a, b)}});
}

namespace {

bool polygon_of(const Scene& s, const std::string& mask,
                std::vector<std::pair<double, double>>& poly,
                double& feather) {
    feather = 0;
    if (!s.seq.masks.is_object() || !s.seq.masks.contains(mask))
        return false;
    const json& jm = s.seq.masks[mask];
    if (!jm.is_object() || !jm.contains("points") ||
        !jm["points"].is_array())
        return false;
    feather = jnum(jm, "feather", 0);
    for (const json& jp : jm["points"])
        if (jp.is_array() && jp.size() == 2 && jp[0].is_number() &&
            jp[1].is_number())
            poly.push_back({jp[0].get<double>(), jp[1].get<double>()});
    return poly.size() >= 3;
}
double polygon_area(const std::vector<std::pair<double, double>>& p) {
    double a = 0;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        a += (p[j].first + p[i].first) * (p[j].second - p[i].second);
    return std::fabs(a) / 2.0;
}

}  // namespace

SeqDomainResult seq_mask_attach_op(Scene& s, const json& op) {
    std::string name, mask;
    if (!str_param(op, "strip", name) || name.empty() ||
        !str_param(op, "mask", mask))
        return fail("seq_mask_attach: needs 'strip' and 'mask' "
                    "(empty mask detaches)");
    const auto v = strips_of(s);
    const int i = find_strip(v, name);
    if (i < 0) return fail("seq_mask_attach: no strip named '" + name + "'");
    const StripJ st = v[size_t(i)];
    if (!st.visual())
        return fail("seq_mask_attach: strip '" + name +
                    "' is audio; masks composite picture only");
    json* sj = strip_json(s, name);
    if (mask.empty()) {
        const std::string before = st.mask;
        (*sj)["mask"] = "";
        return ok("mask detached from '" + name + "'",
                  {{"strip", name}, {"mask_before", before},
                   {"mask_after", ""}, {"coverage_fraction", 1.0}});
    }
    std::vector<std::pair<double, double>> poly;
    double feather = 0;
    if (!polygon_of(s, mask, poly, feather))
        return fail("seq_mask_attach: no declared mask named '" + mask +
                    "'; declare one with mask_declare");
    (*sj)["mask"] = mask;
    const double area = polygon_area(poly);
    return ok("mask '" + mask + "' attached to '" + name + "'",
              {{"strip", name}, {"mask_before", st.mask},
               {"mask_after", mask},
               {"coverage_fraction", area},
               {"polygon_points", int(poly.size())},
               {"feather_declared", feather},
               {"frames_affected", st.duration},
               {"model",
                "compositing multiplies strip alpha by binary "
                "point-in-polygon at pixel centres; feather is "
                "declared on the mask, not rendered"}});
}

namespace {
json transform_stats(const StripJ& st) {
    const double x0 = 0.5 + st.offset_x - 0.5 * st.scale;
    const double x1 = 0.5 + st.offset_x + 0.5 * st.scale;
    const double y0 = 0.5 + st.offset_y - 0.5 * st.scale;
    const double y1 = 0.5 + st.offset_y + 0.5 * st.scale;
    const double cw = std::max(0.0, std::min(1.0, x1) - std::max(0.0, x0));
    const double ch = std::max(0.0, std::min(1.0, y1) - std::max(0.0, y0));
    return {{"scale", st.scale}, {"offset_x", st.offset_x},
            {"offset_y", st.offset_y},
            {"frame_coverage_fraction", cw * ch},
            {"source_visible_fraction",
             std::min(1.0, (cw / st.scale) * (ch / st.scale))}};
}
}  // namespace

SeqDomainResult seq_strip_transform_solve_op(Scene& s, const json& op) {
    std::string name;
    if (!str_param(op, "strip", name) || name.empty())
        return fail("seq_strip_transform_solve: needs a strip 'strip' name");
    const auto v = strips_of(s);
    const int i = find_strip(v, name);
    if (i < 0)
        return fail("seq_strip_transform_solve: no strip named '" + name + "'");
    StripJ st = v[size_t(i)];
    if (!st.visual())
        return fail("seq_strip_transform_solve: strip '" + name +
                    "' is audio; the picture transform does not apply");
    double scale, ox, oy;
    if (!num_param(op, "scale", scale, st.scale) ||
        !num_param(op, "offset_x", ox, st.offset_x) ||
        !num_param(op, "offset_y", oy, st.offset_y))
        return fail("seq_strip_transform_solve: scale/offset fields must be numbers");
    if (!(scale > 0) || scale > 8)
        return fail("seq_strip_transform_solve: 'scale' must be in (0, 8]");
    if (ox < -2 || ox > 2 || oy < -2 || oy > 2)
        return fail("seq_strip_transform_solve: offsets must be in [-2, 2]");
    const json before = transform_stats(st);
    json* sj = strip_json(s, name);
    (*sj)["scale"] = scale;
    (*sj)["offset_x"] = ox;
    (*sj)["offset_y"] = oy;
    st.scale = scale;
    st.offset_x = ox;
    st.offset_y = oy;
    return ok("transform solved on '" + name + "'",
              {{"strip", name}, {"before", before},
               {"after", transform_stats(st)},
               {"model",
                "nearest-neighbour sampling through scale about the "
                "frame centre plus normalized offsets; alpha zero "
                "outside the source rectangle"}});
}

SeqDomainResult seq_render_plan_report_op(const Scene& s, const json& op) {
    double target_aspect = 0;
    if (!num_param(op, "target_aspect", target_aspect, 0))
        return fail("seq_render_plan_report: 'target_aspect' must be a number");
    const json& cfg = s.seq.config;
    const int fps = int(std::llround(jnum(cfg, "fps", 24)));
    const int width = int(std::llround(jnum(cfg, "width", 320)));
    const int height = int(std::llround(jnum(cfg, "height", 180)));
    const int sample_rate =
        int(std::llround(jnum(cfg, "sample_rate", 48000)));
    const auto v = strips_of(s);
    const int total = timeline_frames(v);
    json issues = json::array();
    json strip_plans = json::array();
    std::map<std::string, int> by_kind;
    for (const StripJ& st : v) {
        by_kind[st.kind]++;
        json plan = {{"strip", st.name}, {"kind", st.kind},
                     {"channel", st.channel}, {"start", st.start},
                     {"end", st.end()}};
        if (st.kind == "scene" && !st.camera.empty()) {
            const int idx = s.find_node(st.camera);
            if (idx < 0 ||
                s.nodes[size_t(idx)].type != NodeType::Camera) {
                issues.push_back({{"issue", "dangling_camera"},
                                  {"strip", st.name},
                                  {"camera", st.camera}});
                plan["camera_ok"] = false;
            } else
                plan["camera_ok"] = true;
        }
        if (st.kind == "image") {
            const Texture* tex = nullptr;
            for (const Texture& t : s.textures)
                if (t.name == st.texture) tex = &t;
            if (!tex) {
                issues.push_back({{"issue", "dangling_texture"},
                                  {"strip", st.name},
                                  {"texture", st.texture}});
            } else {
                plan["texture_width"] = tex->width;
                plan["texture_height"] = tex->height;
                if (tex->mime_type != "image/png")
                    issues.push_back({{"issue", "non_png_image"},
                                      {"strip", st.name},
                                      {"mime_type", tex->mime_type}});
                if (tex->width > 0 && tex->height > 0 && height > 0) {
                    const double tex_aspect =
                        double(tex->width) / tex->height;
                    const double cfg_aspect = double(width) / height;
                    plan["texture_aspect"] = tex_aspect;
                    plan["stretch_distortion"] = cfg_aspect / tex_aspect;
                    // Letterbox: fit texture aspect inside config.
                    double fit_w = width, fit_h = width / tex_aspect;
                    if (fit_h > height) {
                        fit_h = height;
                        fit_w = height * tex_aspect;
                    }
                    plan["letterbox_fit"] = {fit_w, fit_h};
                    plan["letterbox_bar_fraction"] =
                        1.0 - (fit_w * fit_h) / (double(width) * height);
                }
            }
        }
        if (st.kind == "audio") {
            std::ifstream f(st.path, std::ios::binary);
            plan["path_readable"] = bool(f);
            if (!f)
                issues.push_back({{"issue", "audio_path_unreadable"},
                                  {"strip", st.name}, {"path", st.path}});
        }
        if (!st.mask.empty()) {
            std::vector<std::pair<double, double>> poly;
            double feather = 0;
            if (!polygon_of(s, st.mask, poly, feather))
                issues.push_back({{"issue", "dangling_mask"},
                                  {"strip", st.name}, {"mask", st.mask}});
            else
                plan["mask_coverage_fraction"] = polygon_area(poly);
        }
        strip_plans.push_back(plan);
    }
    if (total == 0)
        issues.push_back({{"issue", "empty_timeline"}, {"strip", nullptr}});
    json kinds = json::object();
    for (auto& kv : by_kind) kinds[kv.first] = kv.second;
    json data = {{"fps", fps}, {"width", width}, {"height", height},
                 {"config_aspect", height ? double(width) / height : 0},
                 {"width_even", width % 2 == 0},
                 {"height_even", height % 2 == 0},
                 {"timeline_frames", total},
                 {"duration_s", fps ? double(total) / fps : 0},
                 {"strips_by_kind", kinds},
                 {"strip_plans", strip_plans},
                 {"issues", issues},
                 {"ready", issues.empty()},
                 {"raw_rgb_bytes",
                  int64_t(total) * width * height * 3},
                 {"audio_samples_per_frame",
                  fps ? double(sample_rate) / fps : 0},
                 {"audio_sample_grid_exact",
                  fps > 0 && sample_rate % fps == 0},
                 {"model",
                  "structural plan only; does not render. Image "
                  "strips stretch to the frame in seq_render, so "
                  "stretch_distortion is measured against that; "
                  "letterbox numbers are the preserve-aspect fit"}};
    if (target_aspect > 0) {
        int suggested_h = int(std::llround(width / target_aspect));
        if (suggested_h % 2) ++suggested_h;
        data["target_aspect"] = target_aspect;
        data["suggested_height_for_width"] = suggested_h;
        data["suggested_aspect"] =
            suggested_h ? double(width) / suggested_h : 0;
    }
    return ok(std::string("render plan: ") +
                  (issues.empty() ? "ready" : "issues named"),
              data);
}

SeqDomainResult seq_group_shift_solve_op(Scene& s, const json& op) {
    std::string group;
    double delta_d = 0;
    bool clear = false;
    if (!str_param(op, "group", group) || group.empty())
        return fail("seq_group_shift_solve: needs a 'group' name");
    if (!num_param(op, "delta", delta_d, 0) ||
        !bool_param(op, "clear", clear, false))
        return fail("seq_group_shift_solve: 'delta'/'clear' wrong type");
    const int delta = int(std::llround(delta_d));
    std::vector<std::string> listed;
    if (op.contains("strips")) {
        if (!op["strips"].is_array())
            return fail("seq_group_shift_solve: 'strips' must be an array of names");
        for (const json& j : op["strips"]) {
            if (!j.is_string())
                return fail("seq_group_shift_solve: 'strips' must be names");
            listed.push_back(j.get<std::string>());
        }
    }
    auto v = strips_of(s);
    for (const std::string& n : listed)
        if (find_strip(v, n) < 0)
            return fail("seq_group_shift_solve: no strip named '" + n + "'");
    if (clear) {
        int cleared = 0;
        if (s.seq.strips.is_array())
            for (json& j : s.seq.strips)
                if (j.is_object() && jstr(j, "group") == group) {
                    j["group"] = "";
                    ++cleared;
                }
        return ok("group '" + group + "' cleared",
                  {{"group", group}, {"cleared", cleared}});
    }
    // Prospective members: existing group plus listed strips.
    // Nothing is assigned until every refusal check has passed,
    // so a refused shift leaves the timeline untouched.
    std::set<std::string> listed_set(listed.begin(), listed.end());
    std::vector<StripJ> members;
    for (StripJ st : v) {
        if (listed_set.count(st.name)) st.group = group;
        if (st.group == group) members.push_back(st);
    }
    if (members.size() < 2)
        return fail("seq_group_shift_solve: group '" + group + "' has " +
                    std::to_string(members.size()) +
                    " member(s); a meta group needs at least 2 strips "
                    "(pass 'strips' to declare it)");
    for (const StripJ& m : members)
        if (m.start + delta < 1)
            return fail("seq_group_shift_solve: shifting '" + m.name +
                        "' by " + std::to_string(delta) +
                        " puts its start at " +
                        std::to_string(m.start + delta) +
                        " (< 1); refused, nothing moved");
    std::set<std::string> member_names;
    for (const StripJ& m : members) member_names.insert(m.name);
    auto member_vs_outside_overlaps = [&](int d) {
        std::set<std::string> out;
        for (const StripJ& m : members)
            for (const StripJ& o : v) {
                if (member_names.count(o.name) ||
                    o.channel != m.channel)
                    continue;
                const int lo = std::max(m.start + d, o.start);
                const int hi = std::min(m.end() + d, o.end());
                if (lo <= hi) out.insert(m.name + "|" + o.name);
            }
        return out;
    };
    const auto before_ov = member_vs_outside_overlaps(0);
    const auto after_ov = member_vs_outside_overlaps(delta);
    json new_ov = json::array();
    for (const std::string& k : after_ov)
        if (!before_ov.count(k)) new_ov.push_back(k);
    if (!new_ov.empty())
        return fail("seq_group_shift_solve: shift would create " +
                    std::to_string(new_ov.size()) +
                    " new same-channel overlap(s) with non-members (" +
                    new_ov[0].get<std::string>() +
                    "); refused, nothing moved");
    int span_lo = members[0].start, span_hi = members[0].end();
    json names = json::array();
    for (const StripJ& m : members) {
        span_lo = std::min(span_lo, m.start);
        span_hi = std::max(span_hi, m.end());
        names.push_back(m.name);
        if (json* sj = strip_json(s, m.name)) {
            (*sj)["group"] = group;
            if (delta != 0) (*sj)["start"] = m.start + delta;
        }
    }
    return ok("group '" + group + "' shifted by " +
                  std::to_string(delta) + " frames",
              {{"group", group}, {"members", names},
               {"member_count", int(members.size())},
               {"delta", delta},
               {"span_before", {span_lo, span_hi}},
               {"span_after", {span_lo + delta, span_hi + delta}},
               {"timeline_frames_after", timeline_frames(strips_of(s))}});
}

namespace {

json seq_issues(const Scene& s) {
    const auto v = strips_of(s);
    json issues = json::array();
    auto add = [&](const std::string& issue, const std::string& strip,
                   const std::string& detail) {
        issues.push_back({{"issue", issue},
                          {"strip", strip.empty() ? json(nullptr)
                                                  : json(strip)},
                          {"detail", detail}});
    };
    if (v.empty()) add("empty_timeline", "", "no strips placed");
    std::map<std::string, int> names, groups;
    for (const StripJ& st : v) {
        names[st.name]++;
        if (!st.group.empty()) groups[st.group]++;
    }
    for (auto& kv : names)
        if (kv.second > 1)
            add("duplicate_strip_name", kv.first,
                std::to_string(kv.second) + " strips share the name");
    for (auto& kv : groups)
        if (kv.second == 1)
            add("group_singleton", "",
                "group '" + kv.first + "' has one member");
    const int total = timeline_frames(v);
    int gap = 0;
    std::map<std::string, int> top_frames;
    for (int f = 1; f <= total; ++f) {
        const StripJ* top = nullptr;
        for (const StripJ& st : v)
            if (st.visual() && st.covers(f) &&
                (!top || st.channel >= top->channel))
                top = &st;
        if (!top) ++gap;
        else top_frames[top->name]++;
    }
    if (gap > 0)
        add("timeline_gap", "",
            std::to_string(gap) + " frames with no visual strip");
    for (size_t i = 0; i < v.size(); ++i)
        for (size_t k = i + 1; k < v.size(); ++k) {
            const StripJ& a = v[i];
            const StripJ& b = v[k];
            if (a.channel != b.channel) continue;
            const int lo = std::max(a.start, b.start);
            const int hi = std::min(a.end(), b.end());
            if (lo <= hi)
                add("same_channel_overlap", a.name,
                    a.name + " and " + b.name + " overlap frames " +
                        std::to_string(lo) + ".." + std::to_string(hi) +
                        " on channel " + std::to_string(a.channel));
        }
    for (const StripJ& st : v) {
        if (st.fade_in > st.duration || st.fade_out > st.duration)
            add("fade_exceeds_duration", st.name,
                "fade_in " + std::to_string(st.fade_in) + " fade_out " +
                    std::to_string(st.fade_out) + " duration " +
                    std::to_string(st.duration));
        if (st.visual() && st.opacity == 0)
            add("invisible_strip", st.name, "opacity 0");
        if (!st.visual() && st.gain == 0)
            add("invisible_strip", st.name, "audio gain 0");
        if (st.visual() && st.duration > 0 && !top_frames.count(st.name))
            add("hidden_strip", st.name,
                "never the top strip on any frame");
        if (st.kind == "scene" && !st.camera.empty()) {
            const int idx = s.find_node(st.camera);
            if (idx < 0 || s.nodes[size_t(idx)].type != NodeType::Camera)
                add("dangling_camera", st.name, st.camera);
        }
        if (st.kind == "image") {
            bool found = false;
            for (const Texture& t : s.textures)
                if (t.name == st.texture) found = true;
            if (!found) add("dangling_texture", st.name, st.texture);
        }
        if (!st.mask.empty()) {
            std::vector<std::pair<double, double>> poly;
            double feather = 0;
            if (!polygon_of(s, st.mask, poly, feather))
                add("dangling_mask", st.name, st.mask);
            if (!st.visual())
                add("mask_on_audio", st.name, st.mask);
        }
        if (!st.retiming.empty() && st.kind != "scene")
            add("retiming_on_non_scene", st.name, st.kind);
        if (!st.visual() &&
            (st.scale != 1.0 || st.offset_x != 0 || st.offset_y != 0))
            add("transform_on_audio", st.name, "picture transform set");
    }
    return issues;
}

}  // namespace

SeqDomainResult seq_domain_audit_op(const Scene& s, const json&) {
    const json issues = seq_issues(s);
    std::map<std::string, int> counts;
    for (const json& i : issues) counts[jstr(i, "issue")]++;
    json cj = json::object();
    for (auto& kv : counts) cj[kv.first] = kv.second;
    const auto v = strips_of(s);
    return ok("sequencer audit: " + std::to_string(issues.size()) +
                  " issues",
              {{"issues", issues},
               {"issue_count", int(issues.size())},
               {"by_issue", cj},
               {"healthy", issues.empty()},
               {"strip_count", int(v.size())},
               {"timeline_frames", timeline_frames(v)},
               {"stroke_count",
                s.seq.strokes.is_object() ? int(s.seq.strokes.size()) : 0}});
}

SeqDomainResult seq_domain_repair_pass_op(Scene& s, const json&) {
    const json before = seq_issues(s);
    json repairs = json::array();
    if (s.seq.strips.is_array()) {
        // Duplicate names: keep the first, remove later copies
        // (addressing by name is ambiguous otherwise).
        std::set<std::string> seen;
        json kept = json::array();
        for (json& j : s.seq.strips) {
            const std::string n = jstr(j, "name");
            if (!n.empty() && seen.count(n)) {
                repairs.push_back("removed duplicate strip '" + n + "'");
                continue;
            }
            seen.insert(n);
            kept.push_back(j);
        }
        s.seq.strips = kept;
        std::map<std::string, int> groups;
        for (const StripJ& st : strips_of(s))
            if (!st.group.empty()) groups[st.group]++;
        for (json& j : s.seq.strips) {
            if (!j.is_object()) continue;
            const std::string n = jstr(j, "name");
            const std::string kind = jstr(j, "kind", "scene");
            const int dur = int(std::llround(jnum(j, "duration", 24)));
            for (const char* fk : {"fade_in", "fade_out"}) {
                const int fv = int(std::llround(jnum(j, fk, 0)));
                if (fv > dur) {
                    j[fk] = dur;
                    repairs.push_back("clamped " + std::string(fk) +
                                      " on '" + n + "' " +
                                      std::to_string(fv) + " -> " +
                                      std::to_string(dur));
                }
            }
            const std::string mask = jstr(j, "mask");
            if (!mask.empty()) {
                std::vector<std::pair<double, double>> poly;
                double feather = 0;
                if (!polygon_of(s, mask, poly, feather) ||
                    kind == "audio") {
                    j["mask"] = "";
                    repairs.push_back("cleared mask '" + mask +
                                      "' on '" + n + "'");
                }
            }
            const std::string camera = jstr(j, "camera");
            if (kind == "scene" && !camera.empty()) {
                const int idx = s.find_node(camera);
                if (idx < 0 ||
                    s.nodes[size_t(idx)].type != NodeType::Camera) {
                    j["camera"] = "";
                    repairs.push_back("cleared dangling camera '" +
                                      camera + "' on '" + n +
                                      "' (active camera applies)");
                }
            }
            if (kind != "scene" && j.contains("retiming") &&
                j["retiming"].is_array() && !j["retiming"].empty()) {
                j["retiming"] = json::array();
                repairs.push_back("cleared retiming on non-scene '" + n + "'");
            }
            if (kind == "audio" &&
                (jnum(j, "scale", 1) != 1.0 || jnum(j, "offset_x", 0) != 0 ||
                 jnum(j, "offset_y", 0) != 0)) {
                j["scale"] = 1.0;
                j["offset_x"] = 0.0;
                j["offset_y"] = 0.0;
                repairs.push_back("reset picture transform on audio '" + n + "'");
            }
            const std::string group = jstr(j, "group");
            if (!group.empty() && groups[group] == 1) {
                j["group"] = "";
                repairs.push_back("cleared singleton group '" + group +
                                  "' on '" + n + "'");
            }
        }
    }
    const json after = seq_issues(s);
    return ok("sequencer repair: " + std::to_string(repairs.size()) +
                  " repairs, issues " + std::to_string(before.size()) +
                  " -> " + std::to_string(after.size()),
              {{"repairs", repairs},
               {"repair_count", int(repairs.size())},
               {"issues_before", int(before.size())},
               {"issues_after", int(after.size())},
               {"remaining_issues", after},
               {"note",
                "gaps, overlaps, hidden/invisible strips are "
                "editorial and named, not repaired away"}});
}

// ---------------------------------------------------------------- strokes

namespace {

struct Stroke {
    std::string name, layer = "main", cap = "round";
    int frame = 1;
    bool closed = false;
    double width = 0.02;
    json color = json::array({0.0, 0.0, 0.0});
    // x, y, pressure, opacity
    std::vector<std::array<double, 4>> points;
};

bool stroke_of(const Scene& s, const std::string& name, Stroke& out) {
    if (!s.seq.strokes.is_object() || !s.seq.strokes.contains(name))
        return false;
    const json& j = s.seq.strokes[name];
    if (!j.is_object() || !j.contains("points") ||
        !j["points"].is_array())
        return false;
    out.name = name;
    out.layer = jstr(j, "layer", "main");
    out.cap = jstr(j, "cap", "round");
    out.frame = int(std::llround(jnum(j, "frame", 1)));
    out.closed = j.contains("closed") && j["closed"].is_boolean() &&
                 j["closed"].get<bool>();
    out.width = jnum(j, "width", 0.02);
    if (j.contains("color")) out.color = j["color"];
    out.points.clear();
    for (const json& jp : j["points"]) {
        if (!jp.is_array() || jp.size() < 2) continue;
        std::array<double, 4> p = {0, 0, 1, 1};
        for (size_t i = 0; i < jp.size() && i < 4; ++i)
            if (jp[i].is_number()) p[i] = jp[i].get<double>();
        out.points.push_back(p);
    }
    return out.points.size() >= 2;
}

std::vector<Stroke> strokes_of(const Scene& s) {
    std::vector<Stroke> out;
    if (!s.seq.strokes.is_object()) return out;
    for (auto it = s.seq.strokes.begin(); it != s.seq.strokes.end(); ++it) {
        Stroke st;
        if (stroke_of(s, it.key(), st)) out.push_back(st);
    }
    std::sort(out.begin(), out.end(), [](const Stroke& a, const Stroke& b) {
        if (a.layer != b.layer) return a.layer < b.layer;
        if (a.frame != b.frame) return a.frame < b.frame;
        return a.name < b.name;
    });
    return out;
}

json stroke_to_json(const Stroke& st) {
    json pts = json::array();
    for (const auto& p : st.points)
        pts.push_back({p[0], p[1], p[2], p[3]});
    return {{"frame", st.frame}, {"layer", st.layer},
            {"closed", st.closed}, {"cap", st.cap},
            {"width", st.width}, {"color", st.color},
            {"points", pts}};
}

double dist2d(const std::array<double, 4>& a,
              const std::array<double, 4>& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

bool segments_cross(const std::array<double, 4>& p1,
                    const std::array<double, 4>& p2,
                    const std::array<double, 4>& p3,
                    const std::array<double, 4>& p4) {
    auto cross = [](double ax, double ay, double bx, double by) {
        return ax * by - ay * bx;
    };
    const double d1 = cross(p2[0] - p1[0], p2[1] - p1[1],
                            p3[0] - p1[0], p3[1] - p1[1]);
    const double d2 = cross(p2[0] - p1[0], p2[1] - p1[1],
                            p4[0] - p1[0], p4[1] - p1[1]);
    const double d3 = cross(p4[0] - p3[0], p4[1] - p3[1],
                            p1[0] - p3[0], p1[1] - p3[1]);
    const double d4 = cross(p4[0] - p3[0], p4[1] - p3[1],
                            p2[0] - p3[0], p2[1] - p3[1]);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) &&
           d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0;
}

json stroke_geometry(const Stroke& st) {
    const size_t n = st.points.size();
    std::vector<double> seg;
    double length = 0;
    int duplicates = 0;
    for (size_t i = 1; i < n; ++i) {
        const double d = dist2d(st.points[i - 1], st.points[i]);
        seg.push_back(d);
        length += d;
        if (d < 1e-12) ++duplicates;
    }
    const double gap = n ? dist2d(st.points.front(), st.points.back()) : 0;
    double mn = seg.empty() ? 0 : *std::min_element(seg.begin(), seg.end());
    double mx = seg.empty() ? 0 : *std::max_element(seg.begin(), seg.end());
    const double mean = seg.empty() ? 0 : length / seg.size();
    double var = 0;
    for (double d : seg) var += (d - mean) * (d - mean);
    const double sd = seg.empty() ? 0 : std::sqrt(var / seg.size());
    std::vector<double> sorted = seg;
    std::sort(sorted.begin(), sorted.end());
    const double median =
        sorted.empty() ? 0 : sorted[sorted.size() / 2];
    int spacing_outliers = 0;
    if (median > 0)
        for (double d : seg)
            if (d > 3 * median) ++spacing_outliers;
    // Self-intersections over non-adjacent segments.
    int crossings = 0;
    const int seg_count = int(n) - 1;
    for (int i = 0; i < seg_count; ++i)
        for (int k = i + 2; k < seg_count; ++k) {
            if (st.closed && i == 0 && k == seg_count - 1 && gap < 1e-12)
                continue;
            if (segments_cross(st.points[size_t(i)],
                               st.points[size_t(i + 1)],
                               st.points[size_t(k)],
                               st.points[size_t(k + 1)]))
                ++crossings;
        }
    double turn_sum = 0, turn_max = 0;
    int turns = 0;
    for (size_t i = 1; i + 1 < n; ++i) {
        const double ax = st.points[i][0] - st.points[i - 1][0];
        const double ay = st.points[i][1] - st.points[i - 1][1];
        const double bx = st.points[i + 1][0] - st.points[i][0];
        const double by = st.points[i + 1][1] - st.points[i][1];
        const double la = std::hypot(ax, ay), lb = std::hypot(bx, by);
        if (la < 1e-12 || lb < 1e-12) continue;
        double c = (ax * bx + ay * by) / (la * lb);
        c = std::max(-1.0, std::min(1.0, c));
        const double deg = std::acos(c) * 180.0 / M_PI;
        turn_sum += deg;
        turn_max = std::max(turn_max, deg);
        ++turns;
    }
    double x0 = 1e30, y0 = 1e30, x1 = -1e30, y1 = -1e30;
    double cx = 0, cy = 0, p_sum = 0, o_sum = 0;
    double p_min = 1e30, p_max = -1e30, o_min = 1e30, o_max = -1e30;
    int pressure_bad = 0, opacity_bad = 0;
    for (const auto& p : st.points) {
        x0 = std::min(x0, p[0]); x1 = std::max(x1, p[0]);
        y0 = std::min(y0, p[1]); y1 = std::max(y1, p[1]);
        cx += p[0]; cy += p[1];
        p_sum += p[2]; o_sum += p[3];
        p_min = std::min(p_min, p[2]); p_max = std::max(p_max, p[2]);
        o_min = std::min(o_min, p[3]); o_max = std::max(o_max, p[3]);
        if (p[2] < 0 || p[2] > 1) ++pressure_bad;
        if (p[3] < 0 || p[3] > 1) ++opacity_bad;
    }
    json defects = json::array();
    if (duplicates) defects.push_back("duplicate_consecutive_points");
    if (st.closed && gap > 1e-9) defects.push_back("closed_endpoint_gap");
    if (crossings) defects.push_back("self_intersecting");
    if (spacing_outliers) defects.push_back("spacing_outliers");
    if (pressure_bad) defects.push_back("pressure_out_of_range");
    if (opacity_bad) defects.push_back("opacity_out_of_range");
    const double r = st.width / 2.0;
    const double cap_area_each =
        st.cap == "round" ? 0.5 * M_PI * r * r : 0.0;
    json fill = json(nullptr);
    if (st.closed) {
        double a = 0;
        for (size_t i = 0, j = n - 1; i < n; j = i++)
            a += (st.points[j][0] + st.points[i][0]) *
                 (st.points[j][1] - st.points[i][1]);
        fill = std::fabs(a) / 2.0;
    }
    return {{"stroke", st.name}, {"layer", st.layer},
            {"frame", st.frame}, {"closed", st.closed},
            {"cap", st.cap}, {"width", st.width},
            {"point_count", int(n)},
            {"length", length},
            {"closed_length", st.closed ? length + gap : length},
            {"endpoint_gap", gap},
            {"bbox", {x0, y0, x1, y1}},
            {"centroid", {n ? cx / n : 0, n ? cy / n : 0}},
            {"spacing_mean", mean}, {"spacing_min", mn},
            {"spacing_max", mx}, {"spacing_median", median},
            {"spacing_cv", mean > 0 ? sd / mean : 0},
            {"duplicate_consecutive_points", duplicates},
            {"spacing_outliers", spacing_outliers},
            {"self_intersections", crossings},
            {"turn_angle_mean_deg", turns ? turn_sum / turns : 0},
            {"turn_angle_max_deg", turn_max},
            {"pressure_mean", n ? p_sum / n : 0},
            {"pressure_range", {p_min, p_max}},
            {"opacity_mean", n ? o_sum / n : 0},
            {"opacity_range", {o_min, o_max}},
            {"pressure_out_of_range", pressure_bad},
            {"opacity_out_of_range", opacity_bad},
            {"cap_area_each", cap_area_each},
            {"stroke_area_approx", length * st.width + 2 * cap_area_each},
            {"fill_area", fill},
            {"defects", defects},
            {"model",
             "polyline arithmetic in declared units, xy projection; "
             "round cap area is a semicircle at declared width, "
             "flat cap zero extension; stroke area ignores "
             "self-overlap"}};
}

std::vector<std::array<double, 4>> resample_stroke(const Stroke& st,
                                                   int count) {
    std::vector<std::array<double, 4>> pts = st.points;
    if (st.closed && dist2d(pts.front(), pts.back()) > 1e-12)
        pts.push_back(pts.front());
    std::vector<double> cum(pts.size(), 0);
    for (size_t i = 1; i < pts.size(); ++i)
        cum[i] = cum[i - 1] + dist2d(pts[i - 1], pts[i]);
    const double total = cum.back();
    std::vector<std::array<double, 4>> out;
    for (int k = 0; k < count; ++k) {
        const double target =
            count == 1 ? 0 : total * double(k) / (count - 1);
        size_t i = 1;
        while (i + 1 < pts.size() && cum[i] < target) ++i;
        const double seg_len = cum[i] - cum[i - 1];
        const double f = seg_len > 0 ? (target - cum[i - 1]) / seg_len : 0;
        std::array<double, 4> p;
        for (int c = 0; c < 4; ++c)
            p[size_t(c)] = pts[i - 1][size_t(c)] +
                           (pts[i][size_t(c)] - pts[i - 1][size_t(c)]) * f;
        out.push_back(p);
    }
    return out;
}

}  // namespace

SeqDomainResult stroke_declare_op(Scene& s, const json& op) {
    std::string name, layer, cap;
    double frame_d, width;
    bool closed = false, replace = false;
    if (!str_param(op, "name", name) || name.empty())
        return fail("stroke_declare: needs a stroke 'name'");
    if (!str_param(op, "layer", layer, "main") ||
        !str_param(op, "cap", cap, "round"))
        return fail("stroke_declare: 'layer'/'cap' must be strings");
    if (cap != "round" && cap != "flat")
        return fail("stroke_declare: 'cap' must be round or flat, got '" +
                    cap + "'");
    if (!num_param(op, "frame", frame_d, 1) ||
        !num_param(op, "width", width, 0.02) ||
        !bool_param(op, "closed", closed, false) ||
        !bool_param(op, "replace", replace, false))
        return fail("stroke_declare: frame/width/closed/replace wrong type");
    const int frame = int(std::llround(frame_d));
    if (frame < 1) return fail("stroke_declare: 'frame' must be >= 1");
    if (!(width > 0) || width > 10)
        return fail("stroke_declare: 'width' must be in (0, 10] declared units");
    if (!op.contains("points") || !op["points"].is_array() ||
        op["points"].size() < 2)
        return fail("stroke_declare: 'points' must be 2+ [x, y] or "
                    "[x, y, pressure, opacity] records");
    if (op["points"].size() > 4096)
        return fail("stroke_declare: point cap is 4096 per stroke");
    Stroke st;
    st.name = name;
    st.layer = layer;
    st.cap = cap;
    st.frame = frame;
    st.closed = closed;
    st.width = width;
    if (op.contains("color")) {
        const json& c = op["color"];
        if (!c.is_array() || c.size() != 3)
            return fail("stroke_declare: 'color' must be [r, g, b]");
        for (const json& v : c)
            if (!v.is_number() || v.get<double>() < 0 ||
                v.get<double>() > 1)
                return fail("stroke_declare: colour channels must be in [0, 1]");
        st.color = c;
    }
    for (const json& jp : op["points"]) {
        if (!jp.is_array() || jp.size() < 2 || jp.size() > 4)
            return fail("stroke_declare: each point is [x, y] or "
                        "[x, y, pressure, opacity]");
        std::array<double, 4> p = {0, 0, 1, 1};
        for (size_t i = 0; i < jp.size(); ++i) {
            if (!jp[i].is_number() ||
                !std::isfinite(jp[i].get<double>()))
                return fail("stroke_declare: point values must be finite numbers");
            p[i] = jp[i].get<double>();
        }
        if (p[2] < 0 || p[2] > 1 || p[3] < 0 || p[3] > 1)
            return fail("stroke_declare: pressure/opacity must be in [0, 1]");
        st.points.push_back(p);
    }
    if (!s.seq.strokes.is_object()) s.seq.strokes = json::object();
    if (s.seq.strokes.contains(name) && !replace)
        return fail("stroke_declare: stroke '" + name +
                    "' already exists; pass replace to overwrite");
    s.seq.strokes[name] = stroke_to_json(st);
    return ok("stroke '" + name + "' declared on layer '" + layer +
                  "' frame " + std::to_string(frame),
              {{"stroke", name}, {"geometry", stroke_geometry(st)}});
}

SeqDomainResult stroke_census_report_op(const Scene& s, const json&) {
    const auto v = strokes_of(s);
    json arr = json::array();
    std::map<std::string, std::set<int>> layer_frames;
    std::map<std::string, int> by_layer, by_cap;
    int closed_count = 0;
    double total_length = 0;
    int frame_lo = 0, frame_hi = 0;
    for (const Stroke& st : v) {
        const json g = stroke_geometry(st);
        total_length += g["length"].get<double>();
        by_layer[st.layer]++;
        by_cap[st.cap]++;
        layer_frames[st.layer].insert(st.frame);
        if (st.closed) ++closed_count;
        if (frame_lo == 0 || st.frame < frame_lo) frame_lo = st.frame;
        frame_hi = std::max(frame_hi, st.frame);
        arr.push_back({{"stroke", st.name}, {"layer", st.layer},
                       {"frame", st.frame}, {"closed", st.closed},
                       {"cap", st.cap},
                       {"point_count", int(st.points.size())},
                       {"length", g["length"]},
                       {"defects", g["defects"]}});
    }
    json layers = json::object();
    for (auto& kv : by_layer) {
        const auto& frames = layer_frames[kv.first];
        json missing = json::array();
        if (!frames.empty())
            for (int f = *frames.begin(); f <= *frames.rbegin(); ++f)
                if (!frames.count(f)) missing.push_back(f);
        layers[kv.first] = {{"strokes", kv.second},
                            {"frames", int(frames.size())},
                            {"missing_frames", missing}};
    }
    json caps = json::object();
    for (auto& kv : by_cap) caps[kv.first] = kv.second;
    return ok(std::to_string(v.size()) + " declared strokes censused",
              {{"strokes", arr}, {"stroke_count", int(v.size())},
               {"by_layer", layers}, {"by_cap", caps},
               {"closed_count", closed_count},
               {"open_count", int(v.size()) - closed_count},
               {"total_length", total_length},
               {"frame_range",
                v.empty() ? json(nullptr) : json::array({frame_lo, frame_hi})}});
}

SeqDomainResult stroke_geometry_report_op(const Scene& s, const json& op) {
    std::string name;
    if (!str_param(op, "stroke", name))
        return fail("stroke_geometry_report: 'stroke' must be a string");
    json arr = json::array();
    if (!name.empty()) {
        Stroke st;
        if (!stroke_of(s, name, st))
            return fail("stroke_geometry_report: no stroke named '" + name + "'");
        arr.push_back(stroke_geometry(st));
    } else {
        for (const Stroke& st : strokes_of(s))
            arr.push_back(stroke_geometry(st));
    }
    return ok("stroke geometry measured for " +
                  std::to_string(arr.size()) + " strokes",
              {{"strokes", arr}, {"stroke_count", int(arr.size())}});
}

SeqDomainResult stroke_interpolate_synthesize_op(Scene& s, const json& op) {
    std::string an, bn, name;
    double t, frame_d, points_d;
    bool replace = false;
    if (!str_param(op, "a", an) || !str_param(op, "b", bn) ||
        !str_param(op, "name", name) || an.empty() || bn.empty() ||
        name.empty())
        return fail("stroke_interpolate_synthesize: needs 'a', 'b' and "
                    "the new stroke 'name'");
    if (an == bn)
        return fail("stroke_interpolate_synthesize: 'a' and 'b' are the "
                    "same stroke; a breakdown needs two parents");
    if (!num_param(op, "t", t, 0.5) ||
        !num_param(op, "frame", frame_d, 0) ||
        !num_param(op, "points", points_d, 0) ||
        !bool_param(op, "replace", replace, false))
        return fail("stroke_interpolate_synthesize: t/frame/points wrong type");
    if (t < 0 || t > 1)
        return fail("stroke_interpolate_synthesize: 't' must be in [0, 1]");
    Stroke a, b;
    if (!stroke_of(s, an, a) || !stroke_of(s, bn, b))
        return fail("stroke_interpolate_synthesize: no stroke named '" +
                    std::string(stroke_of(s, an, a) ? bn : an) + "'");
    if (!s.seq.strokes.is_object()) s.seq.strokes = json::object();
    if (s.seq.strokes.contains(name) && !replace)
        return fail("stroke_interpolate_synthesize: stroke '" + name +
                    "' already exists; pass replace to overwrite");
    int count = int(std::llround(points_d));
    if (count <= 0)
        count = int(std::max(a.points.size(), b.points.size()));
    if (count < 2 || count > 512)
        return fail("stroke_interpolate_synthesize: 'points' must be in [2, 512]");
    const auto ra = resample_stroke(a, count);
    const auto rb = resample_stroke(b, count);
    Stroke out;
    out.name = name;
    out.layer = a.layer;
    out.cap = a.cap;
    out.closed = a.closed && b.closed;
    out.width = a.width + (b.width - a.width) * t;
    out.color = a.color;
    out.frame = frame_d > 0
                    ? int(std::llround(frame_d))
                    : int(std::llround(a.frame + (b.frame - a.frame) * t));
    if (out.frame < 1) out.frame = 1;
    double dev_a = 0, dev_b = 0, dev_a_max = 0, dev_b_max = 0;
    for (int k = 0; k < count; ++k) {
        std::array<double, 4> p;
        for (int c = 0; c < 4; ++c)
            p[size_t(c)] = ra[size_t(k)][size_t(c)] +
                           (rb[size_t(k)][size_t(c)] -
                            ra[size_t(k)][size_t(c)]) * t;
        out.points.push_back(p);
        const double da = dist2d(p, ra[size_t(k)]);
        const double db = dist2d(p, rb[size_t(k)]);
        dev_a += da;
        dev_b += db;
        dev_a_max = std::max(dev_a_max, da);
        dev_b_max = std::max(dev_b_max, db);
    }
    s.seq.strokes[name] = stroke_to_json(out);
    return ok("breakdown stroke '" + name + "' synthesized at t=" +
                  std::to_string(t),
              {{"stroke", name}, {"a", an}, {"b", bn}, {"t", t},
               {"frame", out.frame}, {"point_count", count},
               {"mean_deviation_from_a", dev_a / count},
               {"max_deviation_from_a", dev_a_max},
               {"mean_deviation_from_b", dev_b / count},
               {"max_deviation_from_b", dev_b_max},
               {"geometry", stroke_geometry(out)},
               {"model",
                "correspondence by normalized arc length on each "
                "parent, then linear interpolation of position, "
                "pressure and opacity; parents kept"}});
}

namespace {

double point_segment_distance(const std::array<double, 4>& p,
                              const std::array<double, 4>& a,
                              const std::array<double, 4>& b) {
    const double dx = b[0] - a[0], dy = b[1] - a[1];
    const double len2 = dx * dx + dy * dy;
    double f = len2 > 0 ? ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / len2 : 0;
    f = std::max(0.0, std::min(1.0, f));
    return std::hypot(p[0] - (a[0] + dx * f), p[1] - (a[1] + dy * f));
}

void douglas_peucker(const std::vector<std::array<double, 4>>& pts,
                     int lo, int hi, double eps,
                     std::vector<bool>& keep) {
    if (hi <= lo + 1) return;
    double best = -1;
    int best_i = -1;
    for (int i = lo + 1; i < hi; ++i) {
        const double d = point_segment_distance(
            pts[size_t(i)], pts[size_t(lo)], pts[size_t(hi)]);
        if (d > best) { best = d; best_i = i; }
    }
    if (best > eps && best_i > 0) {
        keep[size_t(best_i)] = true;
        douglas_peucker(pts, lo, best_i, eps, keep);
        douglas_peucker(pts, best_i, hi, eps, keep);
    }
}

}  // namespace

SeqDomainResult stroke_simplify_solve_op(Scene& s, const json& op) {
    std::string name, out_name;
    double eps;
    bool replace = false;
    if (!str_param(op, "stroke", name) || name.empty() ||
        !str_param(op, "out", out_name))
        return fail("stroke_simplify_solve: needs a 'stroke' name");
    if (!num_param(op, "epsilon", eps, 0) ||
        !bool_param(op, "replace", replace, false))
        return fail("stroke_simplify_solve: 'epsilon' must be a number");
    if (!(eps > 0))
        return fail("stroke_simplify_solve: 'epsilon' must be > 0 declared units");
    Stroke st;
    if (!stroke_of(s, name, st))
        return fail("stroke_simplify_solve: no stroke named '" + name + "'");
    if (out_name.empty()) out_name = name + "_simple";
    if (!s.seq.strokes.is_object()) s.seq.strokes = json::object();
    if (s.seq.strokes.contains(out_name) && !replace)
        return fail("stroke_simplify_solve: stroke '" + out_name +
                    "' already exists; pass replace or another 'out'");
    std::vector<std::array<double, 4>> pts = st.points;
    const bool appended = st.closed &&
                          dist2d(pts.front(), pts.back()) > 1e-12;
    if (appended) pts.push_back(pts.front());
    std::vector<bool> keep(pts.size(), false);
    keep.front() = keep.back() = true;
    douglas_peucker(pts, 0, int(pts.size()) - 1, eps, keep);
    Stroke out = st;
    out.name = out_name;
    out.points.clear();
    for (size_t i = 0; i < pts.size(); ++i)
        if (keep[i]) out.points.push_back(pts[i]);
    if (appended && out.points.size() > 2 &&
        dist2d(out.points.front(), out.points.back()) < 1e-12)
        out.points.pop_back();
    if (out.points.size() < 2)
        return fail("stroke_simplify_solve: epsilon " +
                    std::to_string(eps) +
                    " collapses the stroke below 2 points; refused");
    double max_dev = 0;
    for (const auto& p : st.points) {
        double best = 1e30;
        for (size_t i = 1; i < out.points.size(); ++i)
            best = std::min(best, point_segment_distance(
                                      p, out.points[i - 1], out.points[i]));
        if (out.closed && out.points.size() > 2)
            best = std::min(best, point_segment_distance(
                                      p, out.points.back(),
                                      out.points.front()));
        max_dev = std::max(max_dev, best);
    }
    s.seq.strokes[out_name] = stroke_to_json(out);
    const json g_before = stroke_geometry(st);
    const json g_after = stroke_geometry(out);
    return ok("stroke '" + name + "' simplified to '" + out_name + "'",
              {{"stroke", name}, {"out", out_name}, {"epsilon", eps},
               {"points_before", int(st.points.size())},
               {"points_after", int(out.points.size())},
               {"length_before", g_before["length"]},
               {"length_after", g_after["length"]},
               {"max_deviation", max_dev},
               {"model",
                "Douglas-Peucker on xy at declared epsilon; "
                "deviation measured from every original point to "
                "the simplified polyline"}});
}

SeqDomainResult stroke_repair_pass_op(Scene& s, const json& op) {
    std::string name, cap;
    double uniform_opacity;
    bool has_uniform = op.contains("uniform_opacity");
    if (!str_param(op, "stroke", name) || !str_param(op, "cap", cap))
        return fail("stroke_repair_pass: 'stroke'/'cap' must be strings");
    if (!cap.empty() && cap != "round" && cap != "flat")
        return fail("stroke_repair_pass: 'cap' must be round or flat");
    if (!num_param(op, "uniform_opacity", uniform_opacity, 0))
        return fail("stroke_repair_pass: 'uniform_opacity' must be a number");
    if (has_uniform && (uniform_opacity < 0 || uniform_opacity > 1))
        return fail("stroke_repair_pass: 'uniform_opacity' must be in [0, 1]");
    std::vector<Stroke> targets;
    if (!name.empty()) {
        Stroke st;
        if (!stroke_of(s, name, st))
            return fail("stroke_repair_pass: no stroke named '" + name + "'");
        targets.push_back(st);
    } else
        targets = strokes_of(s);
    auto defect_total = [](const std::vector<Stroke>& v) {
        int total = 0;
        for (const Stroke& st : v) {
            const json g = stroke_geometry(st);
            total += g["duplicate_consecutive_points"].get<int>();
            total += g["pressure_out_of_range"].get<int>();
            total += g["opacity_out_of_range"].get<int>();
            if (st.closed && g["endpoint_gap"].get<double>() > 1e-9)
                ++total;
        }
        return total;
    };
    const int before = defect_total(targets);
    json repairs = json::array();
    std::vector<Stroke> after_strokes;
    for (Stroke st : targets) {
        std::vector<std::array<double, 4>> kept;
        int removed = 0, clamped = 0;
        for (auto p : st.points) {
            if (p[2] < 0 || p[2] > 1 || p[3] < 0 || p[3] > 1) {
                p[2] = std::max(0.0, std::min(1.0, p[2]));
                p[3] = std::max(0.0, std::min(1.0, p[3]));
                ++clamped;
            }
            if (has_uniform) p[3] = uniform_opacity;
            if (!kept.empty() && dist2d(kept.back(), p) < 1e-12) {
                ++removed;
                continue;
            }
            kept.push_back(p);
        }
        if (kept.size() >= 2) st.points = kept;
        if (removed)
            repairs.push_back("removed " + std::to_string(removed) +
                              " duplicate point(s) from '" + st.name + "'");
        if (clamped)
            repairs.push_back("clamped pressure/opacity on " +
                              std::to_string(clamped) + " point(s) of '" +
                              st.name + "'");
        if (has_uniform)
            repairs.push_back("set uniform opacity " +
                              std::to_string(uniform_opacity) + " on '" +
                              st.name + "'");
        if (!cap.empty() && st.cap != cap) {
            repairs.push_back("cap " + st.cap + " -> " + cap + " on '" +
                              st.name + "'");
            st.cap = cap;
        }
        if (st.closed && st.points.size() >= 2) {
            const double gap =
                dist2d(st.points.front(), st.points.back());
            if (gap > 1e-9 && gap <= 0.1) {
                st.points.push_back(st.points.front());
                repairs.push_back("closed endpoint gap " +
                                  std::to_string(gap) + " on '" +
                                  st.name + "'");
            }
        }
        if (s.seq.strokes.is_object())
            s.seq.strokes[st.name] = stroke_to_json(st);
        after_strokes.push_back(st);
    }
    const int after = defect_total(after_strokes);
    json remaining = json::array();
    for (const Stroke& st : after_strokes) {
        const json g = stroke_geometry(st);
        if (!g["defects"].empty())
            remaining.push_back({{"stroke", st.name},
                                 {"defects", g["defects"]},
                                 {"endpoint_gap", g["endpoint_gap"]},
                                 {"self_intersections",
                                  g["self_intersections"]}});
    }
    return ok("stroke repair: " + std::to_string(repairs.size()) +
                  " repairs, defects " + std::to_string(before) +
                  " -> " + std::to_string(after),
              {{"repairs", repairs},
               {"repair_count", int(repairs.size())},
               {"defects_before", before},
               {"defects_after", after},
               {"strokes_examined", int(targets.size())},
               {"remaining_defects", remaining},
               {"note",
                "self-intersections and large closed gaps are named, "
                "not silently cut or snapped"}});
}


// ------------------------------------------------------------------
// v8 slice 11 — sequencer / grease-pencil round 2. Deepens the v7
// slice 14 surface; does not resurrect its struck verbs.
// sequencer.rendersize shipped in v7 as seq_render_plan_report
// (measured distortion); seq_rendersize_solve is the mutating
// counterpart that applies the measured size. caps_set shipped as
// declared cap state measured in stroke geometry/repair;
// stroke_cap_solve changes one stroke's cap with cap-area delta.
// bake_grease_pencil_animation was struck as a transform bake;
// stroke_bake_transform_solve bakes a declared 2D transform into a
// new stroke record with length/centroid measured before/after —
// the breakdown territory, not a modal bake verb.

SeqDomainResult seq_frame_stack_report_op(const Scene& s, const json& op) {
    double frame_d = 0;
    if (!num_param(op, "frame", frame_d, 1))
        return fail("seq_frame_stack_report: 'frame' must be a number");
    const int frame = int(std::llround(frame_d));
    if (frame < 1)
        return fail("seq_frame_stack_report: 'frame' must be >= 1");
    const auto v = strips_of(s);
    std::vector<const StripJ*> vis, aud;
    for (const StripJ& st : v)
        if (st.covers(frame))
            (st.visual() ? vis : aud).push_back(&st);
    std::sort(vis.begin(), vis.end(), [](const StripJ* a, const StripJ* b) {
        return a->channel < b->channel;
    });
    json layers = json::array();
    double uncovered = 1.0;
    for (const StripJ* st : vis) {
        const double a = st->alpha_at(frame);
        layers.push_back({{"strip", st->name}, {"kind", st->kind},
                          {"channel", st->channel}, {"alpha", a},
                          {"opacity", st->opacity},
                          {"fade_factor", st->fade_factor(frame)},
                          {"mask", st->mask},
                          {"scale", st->scale}});
        uncovered *= (1.0 - a);
    }
    json audio = json::array();
    double gain_sum = 0;
    for (const StripJ* st : aud) {
        const double g = st->gain * st->fade_factor(frame);
        gain_sum += g;
        audio.push_back({{"strip", st->name}, {"channel", st->channel},
                         {"gain", st->gain}, {"effective_gain", g}});
    }
    return ok("frame " + std::to_string(frame) + ": " +
                  std::to_string(vis.size()) + " visual, " +
                  std::to_string(aud.size()) + " audio strips",
              {{"frame", frame},
               {"timeline_frames", timeline_frames(v)},
               {"visual_layers", layers},
               {"visual_count", int(vis.size())},
               {"top_strip", vis.empty() ? json(nullptr)
                                         : json(vis.back()->name)},
               {"composite_alpha", 1.0 - uncovered},
               {"black_frame", vis.empty()},
               {"audio_strips", audio},
               {"audio_gain_sum", gain_sum},
               {"model",
                "composite_alpha = 1 - prod(1 - alpha) over visual "
                "strips bottom-up, alpha = opacity x fade ramp; "
                "pre-mask (mask named per layer, coverage not "
                "folded in); audio gain is gain x fade ramp"}});
}

SeqDomainResult seq_channel_load_report_op(const Scene& s, const json& op) {
    (void)op;
    const auto v = strips_of(s);
    const int total = timeline_frames(v);
    std::map<int, std::vector<const StripJ*>> by_ch;
    for (const StripJ& st : v) by_ch[st.channel].push_back(&st);
    json channels = json::array();
    int busiest = -1;
    double busiest_util = -1;
    for (auto& kv : by_ch) {
        auto& list = kv.second;
        std::sort(list.begin(), list.end(),
                  [](const StripJ* a, const StripJ* b) {
                      return a->start < b->start;
                  });
        std::set<int> occupied;
        int overlap_frames = 0;
        std::map<int, int> cover_count;
        for (const StripJ* st : list)
            for (int f = st->start; f <= st->end(); ++f) {
                occupied.insert(f);
                if (++cover_count[f] == 2) ++overlap_frames;
            }
        int longest_gap = 0, gap_start = 0, run = 0, run_start = 0;
        for (int f = 1; f <= total; ++f) {
            if (!occupied.count(f)) {
                if (run == 0) run_start = f;
                if (++run > longest_gap) {
                    longest_gap = run;
                    gap_start = run_start;
                }
            } else
                run = 0;
        }
        const double util =
            total > 0 ? double(occupied.size()) / total : 0.0;
        if (util > busiest_util) {
            busiest_util = util;
            busiest = kv.first;
        }
        channels.push_back(
            {{"channel", kv.first},
             {"strip_count", int(list.size())},
             {"occupied_frames", int(occupied.size())},
             {"utilization", util},
             {"overlap_frames", overlap_frames},
             {"longest_gap_frames", longest_gap},
             {"longest_gap_start", longest_gap ? gap_start : 0}});
    }
    return ok(std::to_string(channels.size()) + " channels over " +
                  std::to_string(total) + " frames",
              {{"timeline_frames", total},
               {"channels", channels},
               {"channel_count", int(channels.size())},
               {"busiest_channel", busiest},
               {"model",
                "utilization = distinct occupied frames / timeline "
                "frames per channel; overlap_frames counts frames "
                "covered by 2+ strips on the channel"}});
}

SeqDomainResult seq_audio_mix_report_op(const Scene& s, const json& op) {
    (void)op;
    const auto v = strips_of(s);
    const int total = timeline_frames(v);
    const int fps = int(std::llround(jnum(s.seq.config, "fps", 24)));
    const int sample_rate =
        int(std::llround(jnum(s.seq.config, "sample_rate", 48000)));
    std::vector<const StripJ*> aud;
    for (const StripJ& st : v)
        if (st.kind == "audio") aud.push_back(&st);
    double peak = 0;
    int peak_frame = 0, clip_frames = 0, silent_frames = 0;
    for (int f = 1; f <= total; ++f) {
        double g = 0;
        bool any = false;
        for (const StripJ* st : aud)
            if (st->covers(f)) {
                any = true;
                g += st->gain * st->fade_factor(f);
            }
        if (!any) ++silent_frames;
        if (g > peak) { peak = g; peak_frame = f; }
        if (g > 1.0) ++clip_frames;
    }
    json strips = json::array();
    for (const StripJ* st : aud)
        strips.push_back({{"strip", st->name},
                          {"channel", st->channel},
                          {"start", st->start}, {"end", st->end()},
                          {"gain", st->gain},
                          {"path", st->path}});
    return ok(std::to_string(aud.size()) + " audio strips, peak gain " +
                  std::to_string(peak),
              {{"audio_strips", strips},
               {"audio_strip_count", int(aud.size())},
               {"timeline_frames", total},
               {"peak_gain_sum", peak},
               {"peak_frame", peak_frame},
               {"clip_risk_frames", clip_frames},
               {"silent_frames", silent_frames},
               {"samples_per_frame",
                fps > 0 ? double(sample_rate) / fps : 0.0},
               {"healthy", clip_frames == 0},
               {"model",
                "peak_gain_sum is the worst-case sum of gain x fade "
                "over audio strips per frame (an upper bound on "
                "mixed amplitude, not decoded samples); frames "
                "over 1.0 are clip risk, not proven clipping"}});
}

SeqDomainResult seq_gap_fill_solve_op(Scene& s, const json& op) {
    double ch_d = 0, frame_d = 0;
    std::string mode;
    if (!num_param(op, "channel", ch_d, 0) ||
        !num_param(op, "frame", frame_d, 0) ||
        !str_param(op, "mode", mode, "extend_previous"))
        return fail("seq_gap_fill_solve: 'channel'/'frame' must be "
                    "numbers, 'mode' a string");
    if (mode != "extend_previous" && mode != "pull_next")
        return fail("seq_gap_fill_solve: mode '" + mode +
                    "' is not extend_previous or pull_next");
    const int channel = int(std::llround(ch_d));
    const int frame = int(std::llround(frame_d));
    if (frame < 1)
        return fail("seq_gap_fill_solve: 'frame' must be >= 1");
    const auto v = strips_of(s);
    const StripJ* prev = nullptr;
    const StripJ* next = nullptr;
    for (const StripJ& st : v) {
        if (st.channel != channel) continue;
        if (st.covers(frame))
            return fail("seq_gap_fill_solve: frame " +
                        std::to_string(frame) + " on channel " +
                        std::to_string(channel) + " is covered by '" +
                        st.name + "'; no gap to fill");
        if (st.end() < frame && (!prev || st.end() > prev->end()))
            prev = &st;
        if (st.start > frame && (!next || st.start < next->start))
            next = &st;
    }
    if (!prev && !next)
        return fail("seq_gap_fill_solve: channel " +
                    std::to_string(channel) + " has no strips");
    const int gap_start = prev ? prev->end() + 1 : 1;
    const int gap_end = next ? next->start - 1 : frame;
    const int gap = gap_end - gap_start + 1;
    if (mode == "extend_previous" && !prev)
        return fail("seq_gap_fill_solve: no previous strip on channel " +
                    std::to_string(channel) + " to extend");
    if (mode == "pull_next" && !next)
        return fail("seq_gap_fill_solve: no next strip on channel " +
                    std::to_string(channel) + " to pull");
    const StripJ& target = mode == "extend_previous" ? *prev : *next;
    json* sj = strip_json(s, target.name);
    if (!sj)
        return fail("seq_gap_fill_solve: strip '" + target.name +
                    "' vanished");
    json before = {{"strip", target.name}, {"start", target.start},
                   {"duration", target.duration}, {"end", target.end()}};
    if (mode == "extend_previous") {
        (*sj)["duration"] = target.duration + gap;
    } else {
        (*sj)["start"] = gap_start;
        (*sj)["duration"] = target.duration + gap;
    }
    const auto after_v = strips_of(s);
    const int ai = find_strip(after_v, target.name);
    const StripJ& a = after_v[size_t(ai)];
    return ok("gap of " + std::to_string(gap) + " frames on channel " +
                  std::to_string(channel) + " filled by '" + target.name +
                  "' (" + mode + ")",
              {{"channel", channel}, {"mode", mode},
               {"gap_start", gap_start}, {"gap_end", gap_end},
               {"gap_frames_before", gap}, {"gap_frames_after", 0},
               {"before", before},
               {"after", {{"strip", a.name}, {"start", a.start},
                          {"duration", a.duration}, {"end", a.end()}}}});
}

SeqDomainResult seq_rendersize_solve_op(Scene& s, const json& op) {
    std::string name;
    if (!str_param(op, "strip", name) || name.empty())
        return fail("seq_rendersize_solve: needs a strip 'strip' name");
    const auto v = strips_of(s);
    const int i = find_strip(v, name);
    if (i < 0)
        return fail("seq_rendersize_solve: no strip named '" + name + "'");
    const StripJ& st = v[size_t(i)];
    if (st.kind != "image")
        return fail("seq_rendersize_solve: strip '" + name + "' is " +
                    st.kind +
                    "; render size comes from an image strip's texture");
    const Texture* tex = nullptr;
    for (const Texture& t : s.textures)
        if (t.name == st.texture) tex = &t;
    if (!tex)
        return fail("seq_rendersize_solve: texture '" + st.texture +
                    "' of strip '" + name + "' is not in the scene");
    if (tex->width <= 0 || tex->height <= 0)
        return fail("seq_rendersize_solve: texture '" + st.texture +
                    "' has no measured size (" +
                    std::to_string(tex->width) + "x" +
                    std::to_string(tex->height) + ")");
    const int bw = int(std::llround(jnum(s.seq.config, "width", 320)));
    const int bh = int(std::llround(jnum(s.seq.config, "height", 180)));
    const double tex_aspect = double(tex->width) / tex->height;
    const double before_dist =
        bh > 0 ? (double(bw) / bh) / tex_aspect : 0.0;
    if (bw == tex->width && bh == tex->height)
        return fail("seq_rendersize_solve: config already " +
                    std::to_string(bw) + "x" + std::to_string(bh) +
                    " (texture size); nothing to solve");
    if (!s.seq.config.is_object()) s.seq.config = json::object();
    s.seq.config["width"] = tex->width;
    s.seq.config["height"] = tex->height;
    return ok("render size set to " + std::to_string(tex->width) + "x" +
                  std::to_string(tex->height) + " from strip '" + name +
                  "'",
              {{"strip", name}, {"texture", st.texture},
               {"before", {{"width", bw}, {"height", bh},
                           {"aspect", bh > 0 ? double(bw) / bh : 0.0},
                           {"stretch_distortion", before_dist}}},
               {"after", {{"width", tex->width}, {"height", tex->height},
                          {"aspect", tex_aspect},
                          {"stretch_distortion", 1.0}}},
               {"model",
                "config width/height become the texture's measured "
                "size; stretch distortion for this strip is then "
                "exactly 1 (other strips re-measure in "
                "seq_render_plan_report)"}});
}

SeqDomainResult stroke_layer_timing_report_op(const Scene& s,
                                              const json& op) {
    std::string layer;
    if (!str_param(op, "layer", layer))
        return fail("stroke_layer_timing_report: 'layer' must be a string");
    std::map<std::string, std::map<int, int>> by_layer;
    for (const Stroke& st : strokes_of(s))
        by_layer[st.layer][st.frame]++;
    if (!layer.empty() && !by_layer.count(layer))
        return fail("stroke_layer_timing_report: no strokes on layer '" +
                    layer + "'");
    json layers = json::array();
    for (const auto& kv : by_layer) {
        if (!layer.empty() && kv.first != layer) continue;
        json exposures = json::array();
        int prev_frame = 0, longest_hold = 0, longest_at = 0;
        double hold_sum = 0;
        int holds = 0, multi = 0;
        for (const auto& fr : kv.second) {
            if (fr.second > 1) ++multi;
            if (prev_frame) {
                const int hold = fr.first - prev_frame;
                hold_sum += hold;
                ++holds;
                if (hold > longest_hold) {
                    longest_hold = hold;
                    longest_at = prev_frame;
                }
            }
            exposures.push_back({{"frame", fr.first},
                                 {"strokes", fr.second}});
            prev_frame = fr.first;
        }
        const int first = kv.second.begin()->first;
        const int last = kv.second.rbegin()->first;
        layers.push_back(
            {{"layer", kv.first},
             {"exposures", exposures},
             {"exposure_count", int(kv.second.size())},
             {"first_frame", first}, {"last_frame", last},
             {"span_frames", last - first + 1},
             {"missing_frames", (last - first + 1) -
                                    int(kv.second.size())},
             {"mean_hold_frames", holds ? hold_sum / holds : 0.0},
             {"longest_hold_frames", longest_hold},
             {"longest_hold_at_frame", longest_at},
             {"frames_with_multiple_strokes", multi}});
    }
    return ok(std::to_string(layers.size()) + " stroke layers timed",
              {{"layers", layers}, {"layer_count", int(layers.size())},
               {"model",
                "exposure sheet: hold = frames until the layer's "
                "next exposure; the last exposure's hold is open "
                "and excluded from mean/longest"}});
}

SeqDomainResult stroke_pressure_profile_report_op(const Scene& s,
                                                  const json& op) {
    std::string name;
    if (!str_param(op, "stroke", name) || name.empty())
        return fail("stroke_pressure_profile_report: needs a stroke "
                    "'stroke' name");
    Stroke st;
    if (!stroke_of(s, name, st))
        return fail("stroke_pressure_profile_report: no stroke named '" +
                    name + "'");
    const size_t n = st.points.size();
    std::vector<double> cum(n, 0.0);
    for (size_t i = 1; i < n; ++i)
        cum[i] = cum[i - 1] + dist2d(st.points[i - 1], st.points[i]);
    const double length = cum.back();
    double w_pressure = 0, w_opacity = 0, w_total = 0;
    double peak = -1, peak_at = 0;
    double third[3] = {0, 0, 0};
    double third_w[3] = {0, 0, 0};
    for (size_t i = 0; i < n; ++i) {
        const double w = i == 0 ? (n > 1 ? cum[1] - cum[0] : 1.0)
                         : i + 1 == n ? cum[i] - cum[i - 1]
                                      : (cum[i + 1] - cum[i - 1]) / 2.0;
        const double frac = length > 0 ? cum[i] / length : 0.0;
        w_pressure += w * st.points[i][2];
        w_opacity += w * st.points[i][3];
        w_total += w;
        if (st.points[i][2] > peak) {
            peak = st.points[i][2];
            peak_at = frac;
        }
        const int t = std::min(2, int(frac * 3));
        third[t] += w * st.points[i][2];
        third_w[t] += w;
    }
    auto third_mean = [&](int t) {
        return third_w[t] > 0 ? third[t] / third_w[t] : 0.0;
    };
    return ok("pressure profile of '" + name + "' measured over " +
                  std::to_string(length) + " units",
              {{"stroke", name}, {"length", length},
               {"point_count", int(n)},
               {"pressure_arc_weighted_mean",
                w_total > 0 ? w_pressure / w_total : 0.0},
               {"opacity_arc_weighted_mean",
                w_total > 0 ? w_opacity / w_total : 0.0},
               {"pressure_peak", peak},
               {"pressure_peak_at_fraction", peak_at},
               {"pressure_first_third_mean", third_mean(0)},
               {"pressure_middle_third_mean", third_mean(1)},
               {"pressure_last_third_mean", third_mean(2)},
               {"taper_delta", third_mean(2) - third_mean(0)},
               {"model",
                "arc-length-weighted means (trapezoid weights per "
                "point); thirds split by normalized arc length, "
                "not point index"}});
}

SeqDomainResult stroke_cap_solve_op(Scene& s, const json& op) {
    std::string name, cap;
    if (!str_param(op, "stroke", name) || name.empty() ||
        !str_param(op, "cap", cap) || cap.empty())
        return fail("stroke_cap_solve: needs 'stroke' and 'cap'");
    if (cap != "round" && cap != "flat")
        return fail("stroke_cap_solve: cap '" + cap +
                    "' is not round or flat");
    Stroke st;
    if (!stroke_of(s, name, st))
        return fail("stroke_cap_solve: no stroke named '" + name + "'");
    if (st.cap == cap)
        return fail("stroke_cap_solve: stroke '" + name +
                    "' already has cap '" + cap + "'");
    const json before = stroke_geometry(st);
    st.cap = cap;
    s.seq.strokes[name] = stroke_to_json(st);
    const json after = stroke_geometry(st);
    return ok("cap of '" + name + "' set to " + cap,
              {{"stroke", name},
               {"cap_before", before["cap"]},
               {"cap_after", cap},
               {"cap_area_each_before", before["cap_area_each"]},
               {"cap_area_each_after", after["cap_area_each"]},
               {"stroke_area_before", before["stroke_area_approx"]},
               {"stroke_area_after", after["stroke_area_approx"]},
               {"model",
                "round cap area is a semicircle at declared width, "
                "flat is zero extension (same model as "
                "stroke_geometry_report)"}});
}

SeqDomainResult stroke_bake_transform_solve_op(Scene& s, const json& op) {
    std::string name, into;
    double dx = 0, dy = 0, scale = 1, rotate = 0, frame_d = 0;
    if (!str_param(op, "stroke", name) || name.empty() ||
        !str_param(op, "into", into) ||
        !num_param(op, "dx", dx, 0) || !num_param(op, "dy", dy, 0) ||
        !num_param(op, "scale", scale, 1) ||
        !num_param(op, "rotate_deg", rotate, 0) ||
        !num_param(op, "frame", frame_d, 0))
        return fail("stroke_bake_transform_solve: needs 'stroke'; "
                    "dx/dy/scale/rotate_deg/frame must be numbers");
    if (!(scale > 0) || scale > 100)
        return fail("stroke_bake_transform_solve: 'scale' must be in "
                    "(0, 100]");
    if (dx == 0 && dy == 0 && scale == 1 && rotate == 0 && into.empty())
        return fail("stroke_bake_transform_solve: identity transform "
                    "with no 'into' target changes nothing");
    Stroke st;
    if (!stroke_of(s, name, st))
        return fail("stroke_bake_transform_solve: no stroke named '" +
                    name + "'");
    const std::string target = into.empty() ? name : into;
    if (target != name) {
        Stroke existing;
        if (stroke_of(s, target, existing))
            return fail("stroke_bake_transform_solve: stroke '" + target +
                        "' already exists");
    }
    const json before = stroke_geometry(st);
    const double cx = before["centroid"][0].get<double>();
    const double cy = before["centroid"][1].get<double>();
    const double rad = rotate * M_PI / 180.0;
    const double cs = std::cos(rad), sn = std::sin(rad);
    Stroke out = st;
    out.name = target;
    if (frame_d != 0) out.frame = int(std::llround(frame_d));
    if (out.frame < 1)
        return fail("stroke_bake_transform_solve: 'frame' must be >= 1");
    for (auto& p : out.points) {
        const double lx = (p[0] - cx) * scale;
        const double ly = (p[1] - cy) * scale;
        p[0] = cx + lx * cs - ly * sn + dx;
        p[1] = cy + lx * sn + ly * cs + dy;
    }
    out.width = st.width * scale;
    s.seq.strokes[target] = stroke_to_json(out);
    const json after = stroke_geometry(out);
    return ok("transform baked into stroke '" + target + "'",
              {{"stroke", name}, {"into", target},
               {"frame", out.frame},
               {"length_before", before["length"]},
               {"length_after", after["length"]},
               {"centroid_before", before["centroid"]},
               {"centroid_after", after["centroid"]},
               {"width_before", st.width}, {"width_after", out.width},
               {"model",
                "scale/rotate about the point centroid, then "
                "translate; width scales with the stroke; pressure/"
                "opacity carried unchanged"}});
}

}  // namespace kiln
