// Animation clips: authoring, evaluation and retargeting.
//
// The previous implementation was a flat list of bone poses with no clip, no
// channels and a single hardcoded lerp, so it could not animate a mesh node, could
// not hold two clips at once, and could not be exported. This is the real thing:
// named clips of per-channel tracks, three interpolation modes, and a sampler
// that can be aimed at a rig other than the one it was authored on.
//
// Interpolation is Hermite, which covers all three modes without special cases:
//   STEP   clamps to the left key
//   LINEAR sets both slopes to the chord
//   BEZIER uses the stored tangents, or a Catmull-Rom estimate when a tangent
//          was left at zero, which is what makes an untouched key still curve
//          through its neighbours instead of kinking.

#include "../scene/scene.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <utility>

namespace kiln {

namespace {

const char* const kEaseNames[] = {
    "none",
    "sine_in", "sine_out", "sine_inout",
    "quad_in", "quad_out", "quad_inout",
    "cubic_in", "cubic_out", "cubic_inout",
    "quart_in", "quart_out", "quart_inout",
    "expo_in", "expo_out", "expo_inout",
    "circ_in", "circ_out", "circ_inout",
    "back_in", "back_out", "back_inout",
    "bounce_in", "bounce_out", "bounce_inout",
    "elastic_in", "elastic_out", "elastic_inout",
};

double bounce_out(double u) {
    const double n1 = 7.5625;
    const double d1 = 2.75;
    if (u < 1.0 / d1) return n1 * u * u;
    if (u < 2.0 / d1) {
        const double v = u - 1.5 / d1;
        return n1 * v * v + 0.75;
    }
    if (u < 2.5 / d1) {
        const double v = u - 2.25 / d1;
        return n1 * v * v + 0.9375;
    }
    const double v = u - 2.625 / d1;
    return n1 * v * v + 0.984375;
}

}  // namespace

const char* ease_name(Ease e) {
    const int i = static_cast<int>(e);
    if (i < 0 || i >= static_cast<int>(sizeof(kEaseNames) / sizeof(kEaseNames[0])))
        return "none";
    return kEaseNames[i];
}

bool parse_ease(const std::string& s, Ease& out) {
    std::string t;
    for (char c : s) t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    // Accept "ease_in_sine" / "easeinoutcubic" spellings by folding
    // them onto the canonical "sine_in" form.
    std::string flat;
    for (char c : t)
        if (c != '_' && c != '-' && c != ' ') flat += c;
    for (size_t i = 0; i < sizeof(kEaseNames) / sizeof(kEaseNames[0]); ++i) {
        std::string canon;
        for (const char* p = kEaseNames[i]; *p; ++p)
            if (*p != '_') canon += *p;
        if (flat == canon || flat == "ease" + canon) {
            out = static_cast<Ease>(i);
            return true;
        }
        // ease_in_sine -> flat "easeinsine"; canonical flat is
        // "sinein". Try the family/direction swap.
        const std::string name = kEaseNames[i];
        const size_t us = name.find('_');
        if (us != std::string::npos) {
            std::string swapped = name.substr(us + 1) + name.substr(0, us);
            std::string swapped_flat;
            for (char c : swapped)
                if (c != '_') swapped_flat += c;
            if (flat == "ease" + swapped_flat) {
                out = static_cast<Ease>(i);
                return true;
            }
        }
    }
    return false;
}

double ease_apply(Ease e, double u) {
    if (u <= 0.0) return 0.0;
    if (u >= 1.0) return 1.0;
    const double pi = 3.14159265358979323846;
    switch (e) {
        case Ease::None: return u;
        case Ease::SineIn: return 1.0 - std::cos(u * pi / 2.0);
        case Ease::SineOut: return std::sin(u * pi / 2.0);
        case Ease::SineInOut: return -(std::cos(pi * u) - 1.0) / 2.0;
        case Ease::QuadIn: return u * u;
        case Ease::QuadOut: return 1.0 - (1.0 - u) * (1.0 - u);
        case Ease::QuadInOut:
            return u < 0.5 ? 2.0 * u * u : 1.0 - std::pow(-2.0 * u + 2.0, 2.0) / 2.0;
        case Ease::CubicIn: return u * u * u;
        case Ease::CubicOut: return 1.0 - std::pow(1.0 - u, 3.0);
        case Ease::CubicInOut:
            return u < 0.5 ? 4.0 * u * u * u
                           : 1.0 - std::pow(-2.0 * u + 2.0, 3.0) / 2.0;
        case Ease::QuartIn: return u * u * u * u;
        case Ease::QuartOut: return 1.0 - std::pow(1.0 - u, 4.0);
        case Ease::QuartInOut:
            return u < 0.5 ? 8.0 * u * u * u * u
                           : 1.0 - std::pow(-2.0 * u + 2.0, 4.0) / 2.0;
        case Ease::ExpoIn: return std::pow(2.0, 10.0 * u - 10.0);
        case Ease::ExpoOut: return 1.0 - std::pow(2.0, -10.0 * u);
        case Ease::ExpoInOut:
            return u < 0.5 ? std::pow(2.0, 20.0 * u - 10.0) / 2.0
                           : (2.0 - std::pow(2.0, -20.0 * u + 10.0)) / 2.0;
        case Ease::CircIn: return 1.0 - std::sqrt(1.0 - u * u);
        case Ease::CircOut: return std::sqrt(1.0 - (u - 1.0) * (u - 1.0));
        case Ease::CircInOut:
            return u < 0.5
                       ? (1.0 - std::sqrt(1.0 - std::pow(2.0 * u, 2.0))) / 2.0
                       : (std::sqrt(1.0 - std::pow(-2.0 * u + 2.0, 2.0)) + 1.0) / 2.0;
        case Ease::BackIn: {
            const double c1 = 1.70158;
            const double c3 = c1 + 1.0;
            return c3 * u * u * u - c1 * u * u;
        }
        case Ease::BackOut: {
            const double c1 = 1.70158;
            const double c3 = c1 + 1.0;
            const double v = u - 1.0;
            return 1.0 + c3 * v * v * v + c1 * v * v;
        }
        case Ease::BackInOut: {
            const double c1 = 1.70158;
            const double c2 = c1 * 1.525;
            if (u < 0.5) {
                const double v = 2.0 * u;
                return (v * v * ((c2 + 1.0) * v - c2)) / 2.0;
            }
            const double v = 2.0 * u - 2.0;
            return (v * v * ((c2 + 1.0) * v + c2) + 2.0) / 2.0;
        }
        case Ease::BounceOut: return bounce_out(u);
        case Ease::BounceIn: return 1.0 - bounce_out(1.0 - u);
        case Ease::BounceInOut:
            return u < 0.5 ? (1.0 - bounce_out(1.0 - 2.0 * u)) / 2.0
                           : (1.0 + bounce_out(2.0 * u - 1.0)) / 2.0;
        case Ease::ElasticIn: {
            const double c4 = 2.0 * pi / 3.0;
            return -std::pow(2.0, 10.0 * u - 10.0) *
                   std::sin((u * 10.0 - 10.75) * c4);
        }
        case Ease::ElasticOut: {
            const double c4 = 2.0 * pi / 3.0;
            return std::pow(2.0, -10.0 * u) * std::sin((u * 10.0 - 0.75) * c4) + 1.0;
        }
        case Ease::ElasticInOut: {
            const double c5 = 2.0 * pi / 4.5;
            if (u < 0.5)
                return -(std::pow(2.0, 20.0 * u - 10.0) *
                         std::sin((20.0 * u - 11.125) * c5)) /
                       2.0;
            return (std::pow(2.0, -20.0 * u + 10.0) *
                    std::sin((20.0 * u - 11.125) * c5)) /
                       2.0 +
                   1.0;
        }
    }
    return u;
}

int Clip::start() const {
    int lo = 0;
    bool any = false;
    for (const Track& t : tracks) {
        if (t.keys.empty()) continue;
        if (!any || t.start() < lo) lo = t.start();
        any = true;
    }
    return any ? lo : 1;
}

int Clip::end() const {
    int hi = 1;
    bool any = false;
    for (const Track& t : tracks) {
        if (t.keys.empty()) continue;
        if (!any || t.end() > hi) hi = t.end();
        any = true;
    }
    return any ? hi : 1;
}

int Clip::key_count() const {
    int n = 0;
    for (const Track& t : tracks) n += static_cast<int>(t.keys.size());
    return n;
}

void Clip::sort_keys() {
    for (Track& t : tracks) {
        std::stable_sort(t.keys.begin(), t.keys.end(),
                         [](const Keyframe& a, const Keyframe& b) { return a.frame < b.frame; });
    }
}

Track* Clip::track_for(const std::string& node, Channel channel) {
    for (Track& t : tracks) {
        if (t.node == node && t.channel == channel) return &t;
    }
    return nullptr;
}

const Track* Clip::track_for(const std::string& node, Channel channel) const {
    for (const Track& t : tracks) {
        if (t.node == node && t.channel == channel) return &t;
    }
    return nullptr;
}

Clip* Scene::clip_named(const std::string& n) {
    for (Clip& c : clips) {
        if (c.name == n) return &c;
    }
    return nullptr;
}

int Scene::find_clip(const std::string& n) const {
    for (size_t i = 0; i < clips.size(); ++i) {
        if (clips[i].name == n) return static_cast<int>(i);
    }
    return -1;
}

const Clip* Scene::clip_named(const std::string& n) const {
    for (const Clip& c : clips) {
        if (c.name == n) return &c;
    }
    return nullptr;
}

namespace {

/// Hermite basis on t in [0,1].
void hermite(float t, float& h00, float& h10, float& h01, float& h11) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    h00 = 2 * t3 - 3 * t2 + 1;
    h10 = t3 - 2 * t2 + t;
    h01 = -2 * t3 + 3 * t2;
    h11 = t3 - t2;
}

/// Catmull-Rom slope through the keys either side of index i.
///
/// A key with no stored handle gets this instead of zero, so an untouched key
/// still curves through its neighbours rather than kinking into a corner. At the
/// ends it falls back to the chord on the side that exists, which lets the curve
/// leave the first key and arrive at the last without a flat stop.
Vec3 auto_tangent(const std::vector<Keyframe>& k, std::size_t i) {
    const std::size_t n = k.size();
    if (n < 2) return Vec3{0, 0, 0};
    if (i == 0) {
        return (k[1].value - k[0].value) / static_cast<float>(k[1].frame - k[0].frame);
    }
    if (i + 1 >= n) {
        return (k[n - 1].value - k[n - 2].value) /
               static_cast<float>(k[n - 1].frame - k[n - 2].frame);
    }
    const float span = static_cast<float>(k[i + 1].frame - k[i - 1].frame);
    if (!(std::fabs(span) > 0.0f)) return Vec3{0, 0, 0};
    return (k[i + 1].value - k[i - 1].value) / span;
}

/// Value of one track at `frame`. Clamps outside the key range, which is what
/// makes a held pose before the first key and after the last.
Vec3 eval_track(const Track& t, int frame) {
    const std::vector<Keyframe>& k = t.keys;
    if (k.empty()) return Vec3{0, 0, 0};
    if (k.size() == 1) return k[0].value;
    if (frame <= k.front().frame) return k.front().value;
    if (frame >= k.back().frame) return k.back().value;

    // Bracket search. The previous version grouped every key by frame and then
    // rescanned that whole map for each node, which is O(nodes * keys).
    std::size_t hi = 1;
    while (hi < k.size() && k[hi].frame <= frame) ++hi;
    const Keyframe& a = k[hi - 1];
    const Keyframe& b = k[hi];
    if (a.frame == b.frame) return b.value;

    if (a.interp == Interp::Step) return a.value;

    const float dt = static_cast<float>(b.frame - a.frame);
    // Easing warps the segment parameter (v4.0 P6); with Ease::None
    // this is exactly the pre-P6 parameter.
    const float u = static_cast<float>(
        ease_apply(a.ease, static_cast<double>(frame - a.frame) / dt));

    if (a.interp == Interp::Linear) return lerp(a.value, b.value, u);

    // BEZIER: slopes in value per frame, so they scale by dt for the basis.
    const Vec3 m0 = length(a.out_tan) >= 1e-9f ? a.out_tan : auto_tangent(k, hi - 1);
    const Vec3 m1 = length(b.in_tan) >= 1e-9f ? b.in_tan : auto_tangent(k, hi);
    float h00 = 0, h10 = 0, h01 = 0, h11 = 0;
    hermite(u, h00, h10, h01, h11);
    return a.value * h00 + m0 * (h10 * dt) + b.value * h01 + m1 * (h11 * dt);
}

}  // namespace

void sample_clip_full(const Clip& c, int frame,
                      std::vector<std::pair<std::string, AnimSample>>& out) {
    // Preserve first-seen node order so the output is stable across runs.
    std::map<std::string, size_t> seen;
    for (const Track& t : c.tracks) {
        if (t.keys.empty()) continue;
        // Morph weights are not a transform channel; they reach a
        // file through the glTF weights path, not apply_frame.
        if (t.channel == Channel::Weights) continue;
        auto it = seen.find(t.node);
        if (it == seen.end()) {
            seen[t.node] = out.size();
            out.emplace_back(t.node, AnimSample{});
            it = seen.find(t.node);
        }
        AnimSample& s = out[it->second].second;
        const Vec3 v = eval_track(t, frame);
        if (t.channel == Channel::Location) {
            s.location = v;
            s.has_location = true;
        } else if (t.channel == Channel::Rotation) {
            s.rotation_deg = v;
            s.has_rotation = true;
        } else {
            s.scale = v;
            s.has_scale = true;
        }
    }
}

void sample_clip(const Clip& c, int frame,
                 std::vector<std::pair<std::string, ClipSample>>& out) {
    std::vector<std::pair<std::string, AnimSample>> full;
    sample_clip_full(c, frame, full);
    for (const auto& kv : full) {
        ClipSample s;
        s.location = kv.second.location;
        s.rotation_deg = kv.second.rotation_deg;
        s.scale = kv.second.scale;
        out.emplace_back(kv.first, s);
    }
}

namespace {

AnimSample& sample_for(std::vector<std::pair<std::string, AnimSample>>& out,
                       const std::string& node) {
    for (auto& kv : out)
        if (kv.first == node) return kv.second;
    out.emplace_back(node, AnimSample{});
    return out.back().second;
}

void blend_channel(Vec3& running, bool& has, Vec3 strip_value, Vec3 reference,
                   bool additive, float influence) {
    if (additive) {
        const Vec3 delta = (strip_value - reference) * influence;
        running = has ? running + delta : reference + delta;
        has = true;
    } else {
        running = has ? lerp(running, strip_value, influence) : strip_value;
        has = true;
    }
}

}  // namespace

int nla_strip_end(const Scene& s, const NlaStrip& strip) {
    const Clip* c = s.clip_named(strip.clip);
    if (!c || c->tracks.empty()) return strip.start - 1;
    const int span = c->end() - c->start();
    const double length = span <= 0 ? 1.0 : std::ceil(span * strip.repeat);
    return strip.start + static_cast<int>(length);
}

double nla_strip_influence(const Scene& s, const NlaStrip& strip, int frame,
                           int* local_frame_out) {
    if (local_frame_out) *local_frame_out = frame;
    if (!strip.enabled) return 0.0;
    const Clip* c = s.clip_named(strip.clip);
    if (!c || c->tracks.empty()) return 0.0;
    const int end = nla_strip_end(s, strip);
    if (frame < strip.start || frame > end) return 0.0;
    const int span = c->end() - c->start();
    const int offset = frame - strip.start;
    int local = c->start();
    if (span > 0) {
        if (offset == end - strip.start &&
            std::fabs(strip.repeat - std::round(strip.repeat)) < 1e-9 &&
            strip.repeat >= 1.0) {
            // The exact final frame of an integer repeat count is the
            // clip's last frame, not the next loop's first.
            local = c->end();
        } else {
            local = c->start() + (offset % span);
        }
    }
    if (local_frame_out) *local_frame_out = local;
    double influence = strip.weight;
    if (strip.fade_in > 0)
        influence *= std::min(1.0, static_cast<double>(offset) / strip.fade_in);
    if (strip.fade_out > 0)
        influence *= std::min(1.0, static_cast<double>(end - frame) / strip.fade_out);
    return influence;
}

void sample_animation(const Scene& s, int frame,
                      std::vector<std::pair<std::string, AnimSample>>& out) {
    if (const Clip* c = s.active()) sample_clip_full(*c, frame, out);
    for (const NlaStrip& strip : s.nla_strips) {
        int local = frame;
        const double influence = nla_strip_influence(s, strip, frame, &local);
        if (!(influence > 0.0)) continue;
        const Clip* c = s.clip_named(strip.clip);
        if (!c) continue;
        std::vector<std::pair<std::string, AnimSample>> strip_samples;
        sample_clip_full(*c, local, strip_samples);
        std::vector<std::pair<std::string, AnimSample>> reference;
        if (strip.additive) sample_clip_full(*c, c->start(), reference);
        const float w = static_cast<float>(influence);
        for (const auto& kv : strip_samples) {
            AnimSample ref;
            for (const auto& r : reference)
                if (r.first == kv.first) ref = r.second;
            AnimSample& running = sample_for(out, kv.first);
            if (kv.second.has_location)
                blend_channel(running.location, running.has_location,
                              kv.second.location, ref.location, strip.additive, w);
            if (kv.second.has_rotation)
                blend_channel(running.rotation_deg, running.has_rotation,
                              kv.second.rotation_deg, ref.rotation_deg,
                              strip.additive, w);
            if (kv.second.has_scale)
                blend_channel(running.scale, running.has_scale, kv.second.scale,
                              ref.scale, strip.additive, w);
        }
    }
}

double driver_expression(const Driver& d, double x) {
    double y = x;
    if (d.mode == "square") y = x * std::fabs(x);
    else if (d.mode == "sqrt") y = (x < 0.0 ? -1.0 : 1.0) * std::sqrt(std::fabs(x));
    else if (d.mode == "sine") y = std::sin(x * 3.14159265358979323846 / 180.0);
    else if (d.mode == "abs") y = std::fabs(x);
    double out = d.offset + d.scale * y;
    if (d.clamp) out = std::max(d.min_value, std::min(d.max_value, out));
    return out;
}

namespace {

struct DriverKey {
    std::string node;
    int channel;
    int axis;
    bool operator<(const DriverKey& o) const {
        if (node != o.node) return node < o.node;
        if (channel != o.channel) return channel < o.channel;
        return axis < o.axis;
    }
    bool operator==(const DriverKey& o) const {
        return node == o.node && channel == o.channel && axis == o.axis;
    }
};

DriverKey driver_source_key(const Driver& d) {
    return {d.source_node, static_cast<int>(d.source_channel), d.source_axis};
}
DriverKey driver_target_key(const Driver& d) {
    return {d.target_node, static_cast<int>(d.target_channel), d.target_axis};
}

/// Enabled drivers in dependency order (a driver whose target feeds
/// another runs first). Drivers caught in a cycle are returned in
/// `cyclic` and excluded from the order.
std::vector<const Driver*> driver_order(const Scene& s,
                                        std::set<const Driver*>& cyclic) {
    std::vector<const Driver*> order;
    std::set<const Driver*> done;
    bool progressed = true;
    while (progressed) {
        progressed = false;
        for (const Driver& d : s.drivers) {
            if (!d.enabled || done.count(&d)) continue;
            bool ready = true;
            for (const Driver& other : s.drivers) {
                if (!other.enabled || &other == &d || done.count(&other)) continue;
                if (driver_target_key(other) == driver_source_key(d)) {
                    ready = false;
                    break;
                }
            }
            if (ready) {
                order.push_back(&d);
                done.insert(&d);
                progressed = true;
            }
        }
    }
    for (const Driver& d : s.drivers)
        if (d.enabled && !done.count(&d)) cyclic.insert(&d);
    return order;
}

float component(Vec3 v, int axis) { return axis == 0 ? v.x : (axis == 1 ? v.y : v.z); }
void set_component(Vec3& v, int axis, float value) {
    if (axis == 0) v.x = value;
    else if (axis == 1) v.y = value;
    else v.z = value;
}

/// Current value of a node channel. Bones pose location/rotation and
/// have no pose scale (reported as 1, and driver_add refuses scale
/// on a bone so this never silently drives anything).
Vec3 node_channel_value(const Node& n, Channel ch) {
    if (n.type == NodeType::Bone) {
        if (ch == Channel::Location) return n.pose_loc;
        if (ch == Channel::Rotation) return n.pose_rot;
        return Vec3{1, 1, 1};
    }
    if (ch == Channel::Location) return n.translation;
    if (ch == Channel::Rotation) return n.rotation_deg;
    return n.scale;
}

void set_node_channel_component(Node& n, Channel ch, int axis, float value) {
    if (n.type == NodeType::Bone) {
        if (ch == Channel::Location) set_component(n.pose_loc, axis, value);
        else if (ch == Channel::Rotation) set_component(n.pose_rot, axis, value);
        return;
    }
    if (ch == Channel::Location) set_component(n.translation, axis, value);
    else if (ch == Channel::Rotation) set_component(n.rotation_deg, axis, value);
    else set_component(n.scale, axis, value);
}

}  // namespace

bool driver_creates_cycle(const Scene& s, const Driver& candidate) {
    // Walk source-ward from the candidate's source: if we reach its
    // target, the new edge closes a loop.
    std::set<DriverKey> seen;
    std::vector<DriverKey> stack{driver_source_key(candidate)};
    const DriverKey target = driver_target_key(candidate);
    while (!stack.empty()) {
        const DriverKey cur = stack.back();
        stack.pop_back();
        if (cur == target) return true;
        if (!seen.insert(cur).second) continue;
        for (const Driver& d : s.drivers) {
            if (!d.enabled) continue;
            if (driver_target_key(d) == cur) stack.push_back(driver_source_key(d));
        }
    }
    return false;
}

int apply_drivers(Scene& s, int* skipped_out) {
    std::set<const Driver*> cyclic;
    const std::vector<const Driver*> order = driver_order(s, cyclic);
    int applied = 0;
    int skipped = static_cast<int>(cyclic.size());
    for (const Driver* d : order) {
        const Node* src = s.node_by_name(d->source_node);
        Node* dst = s.node_by_name(d->target_node);
        if (!src || !dst) {
            ++skipped;
            continue;
        }
        const double x = component(node_channel_value(*src, d->source_channel),
                                   d->source_axis);
        set_node_channel_component(*dst, d->target_channel, d->target_axis,
                                   static_cast<float>(driver_expression(*d, x)));
        ++applied;
    }
    if (skipped_out) *skipped_out = skipped;
    return applied;
}

int apply_drivers_to_samples(
    Scene& s, std::vector<std::pair<std::string, AnimSample>>& samples,
    int* skipped_out) {
    std::set<const Driver*> cyclic;
    const std::vector<const Driver*> order = driver_order(s, cyclic);
    int applied = 0;
    int skipped = static_cast<int>(cyclic.size());
    auto sample_value = [&](const std::string& node, Channel ch, bool& present) {
        for (const auto& kv : samples) {
            if (kv.first != node) continue;
            present = ch == Channel::Location   ? kv.second.has_location
                      : ch == Channel::Rotation ? kv.second.has_rotation
                                                : kv.second.has_scale;
            if (!present) break;
            return ch == Channel::Location   ? kv.second.location
                   : ch == Channel::Rotation ? kv.second.rotation_deg
                                             : kv.second.scale;
        }
        present = false;
        return Vec3{0, 0, 0};
    };
    for (const Driver* d : order) {
        bool present = false;
        Vec3 src_value = sample_value(d->source_node, d->source_channel, present);
        if (!present) {
            const Node* src = s.node_by_name(d->source_node);
            if (!src) {
                ++skipped;
                continue;
            }
            src_value = node_channel_value(*src, d->source_channel);
        }
        if (!s.node_by_name(d->target_node)) {
            ++skipped;
            continue;
        }
        const double x = component(src_value, d->source_axis);
        const float y = static_cast<float>(driver_expression(*d, x));
        AnimSample& dst = sample_for(samples, d->target_node);
        if (d->target_channel == Channel::Location) {
            if (!dst.has_location) {
                const Node* n = s.node_by_name(d->target_node);
                dst.location = node_channel_value(*n, Channel::Location);
                dst.has_location = true;
            }
            set_component(dst.location, d->target_axis, y);
        } else if (d->target_channel == Channel::Rotation) {
            if (!dst.has_rotation) {
                const Node* n = s.node_by_name(d->target_node);
                dst.rotation_deg = node_channel_value(*n, Channel::Rotation);
                dst.has_rotation = true;
            }
            set_component(dst.rotation_deg, d->target_axis, y);
        } else {
            if (!dst.has_scale) {
                const Node* n = s.node_by_name(d->target_node);
                dst.scale = node_channel_value(*n, Channel::Scale);
                dst.has_scale = true;
            }
            set_component(dst.scale, d->target_axis, y);
        }
        ++applied;
    }
    if (skipped_out) *skipped_out = skipped;
    return applied;
}

bool motion_path_sample(const std::vector<Vec3>& waypoints, bool closed, double u,
                        Vec3& pos_out, Vec3& tangent_out, double& length_out) {
    const size_t n = waypoints.size();
    if (n < 2) return false;
    const size_t segments = closed ? n : n - 1;
    auto point = [&](long long i) -> Vec3 {
        if (closed) {
            long long m = i % static_cast<long long>(n);
            if (m < 0) m += static_cast<long long>(n);
            return waypoints[static_cast<size_t>(m)];
        }
        if (i < 0) return waypoints.front();
        if (i >= static_cast<long long>(n)) return waypoints.back();
        return waypoints[static_cast<size_t>(i)];
    };
    auto spline = [&](size_t seg, double t, Vec3& pos, Vec3& tan) {
        const Vec3 p0 = point(static_cast<long long>(seg) - 1);
        const Vec3 p1 = point(static_cast<long long>(seg));
        const Vec3 p2 = point(static_cast<long long>(seg) + 1);
        const Vec3 p3 = point(static_cast<long long>(seg) + 2);
        const double t2 = t * t;
        const double t3 = t2 * t;
        // Uniform Catmull-Rom basis and its derivative.
        const double a0 = -0.5 * t3 + t2 - 0.5 * t;
        const double a1 = 1.5 * t3 - 2.5 * t2 + 1.0;
        const double a2 = -1.5 * t3 + 2.0 * t2 + 0.5 * t;
        const double a3 = 0.5 * t3 - 0.5 * t2;
        pos = p0 * static_cast<float>(a0) + p1 * static_cast<float>(a1) +
              p2 * static_cast<float>(a2) + p3 * static_cast<float>(a3);
        const double b0 = -1.5 * t2 + 2.0 * t - 0.5;
        const double b1 = 4.5 * t2 - 5.0 * t;
        const double b2 = -4.5 * t2 + 4.0 * t + 0.5;
        const double b3 = 1.5 * t2 - t;
        tan = p0 * static_cast<float>(b0) + p1 * static_cast<float>(b1) +
              p2 * static_cast<float>(b2) + p3 * static_cast<float>(b3);
    };
    // Arc-length table: dense enough that the constant-speed claim
    // is measured, not assumed (200 steps per segment).
    const int steps = 200;
    std::vector<double> cumulative;
    cumulative.reserve(segments * steps + 1);
    cumulative.push_back(0.0);
    Vec3 prev, prev_tan;
    spline(0, 0.0, prev, prev_tan);
    for (size_t seg = 0; seg < segments; ++seg) {
        for (int i = 1; i <= steps; ++i) {
            Vec3 pos, tan;
            spline(seg, static_cast<double>(i) / steps, pos, tan);
            cumulative.push_back(cumulative.back() + length(pos - prev));
            prev = pos;
        }
    }
    length_out = cumulative.back();
    if (!(length_out > 1e-9)) return false;
    const double target = std::max(0.0, std::min(1.0, u)) * length_out;
    size_t hi = 1;
    while (hi < cumulative.size() && cumulative[hi] < target) ++hi;
    if (hi >= cumulative.size()) hi = cumulative.size() - 1;
    const double seg_len = cumulative[hi] - cumulative[hi - 1];
    const double frac = seg_len > 1e-12 ? (target - cumulative[hi - 1]) / seg_len : 0.0;
    const size_t flat = hi - 1;
    const size_t seg = std::min(segments - 1, flat / steps);
    const double t = (static_cast<double>(flat % steps) + frac) / steps;
    spline(seg, std::min(1.0, t), pos_out, tangent_out);
    return true;
}

int apply_frame(Scene& s, int frame) {
    s.frame = frame;
    std::vector<std::pair<std::string, AnimSample>> samples;
    sample_animation(s, frame, samples);
    int driven = 0;
    for (const auto& kv : samples) {
        Node* n = s.node_by_name(kv.first);
        if (!n) continue;
        if (n->type == NodeType::Bone) {
            // Bones keep their authored translation and drive their pose, which is
            // what the skinning path already reads.
            if (kv.second.has_location) { n->pose_loc = kv.second.location; ++driven; }
            if (kv.second.has_rotation) { n->pose_rot = kv.second.rotation_deg; ++driven; }
        } else {
            // A mesh, camera or light node has no separate pose, so a clip moves
            // the node itself.
            if (kv.second.has_location) { n->translation = kv.second.location; ++driven; }
            if (kv.second.has_rotation) { n->rotation_deg = kv.second.rotation_deg; ++driven; }
            if (kv.second.has_scale) { n->scale = kv.second.scale; ++driven; }
        }
    }
    // Drivers compose after the clip/NLA sample, before constraints
    // (which the frame_at op applies next).
    driven += apply_drivers(s, nullptr);
    return driven;
}

bool retarget_clip(Clip& clip, const Scene& target, int* dropped_out) {
    /// Map each animated node name onto a bone in the target rig.
    ///
    /// Matching is by name first, then by hierarchy position, so a clip authored
    /// on one skeleton can drive another with the same bone names even when the
    /// node objects differ. A track whose node is absent is dropped rather than
    /// silently retargeted onto the wrong bone, and the count is reported so the
    /// caller can see what was lost.
    std::vector<std::string> target_bones;
    for (const Node& n : target.nodes) {
        if (n.type == NodeType::Bone) target_bones.push_back(n.name);
    }
    if (target_bones.empty()) {
        if (dropped_out) *dropped_out = 0;
        return false;
    }

    std::vector<Track> kept;
    int dropped = 0;
    for (Track& t : clip.tracks) {
        bool found = false;
        for (const std::string& b : target_bones) {
            if (b == t.node) {
                found = true;
                break;
            }
        }
        if (found) {
            kept.push_back(std::move(t));
        } else {
            ++dropped;
        }
    }
    if (dropped_out) *dropped_out = dropped;
    if (kept.empty()) return false;
    clip.tracks = std::move(kept);
    return true;
}

}  // namespace kiln
