#include "seq.hpp"

#include "../core/math.hpp"
#include "../render/software.hpp"
#include "genpipe.hpp"
#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <fstream>
#include <map>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

SeqResult fail(const std::string& msg) {
    SeqResult r;
    r.ok = false;
    r.message = msg;
    return r;
}

SeqResult ok(const std::string& msg, json data) {
    SeqResult r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

// Type-safe field reads. nlohmann's value() throws on a wrong-typed
// field, which terminates the engine on hostile input (Family L
// lesson); every read here checks the type and names the field.
bool num_field(const json& j, const char* k, double dflt, double& out,
               std::string& err) {
    if (!j.contains(k)) {
        out = dflt;
        return true;
    }
    if (!j[k].is_number()) {
        err = std::string("'") + k + "' must be a number";
        return false;
    }
    out = j[k].get<double>();
    if (!std::isfinite(out)) {
        err = std::string("'") + k + "' must be finite";
        return false;
    }
    return true;
}

bool int_field(const json& j, const char* k, int dflt, int& out,
               std::string& err) {
    double v = 0;
    if (!num_field(j, k, dflt, v, err)) return false;
    out = static_cast<int>(std::llround(v));
    return true;
}

bool str_field(const json& j, const char* k, const std::string& dflt,
               std::string& out, std::string& err) {
    if (!j.contains(k)) {
        out = dflt;
        return true;
    }
    if (!j[k].is_string()) {
        err = std::string("'") + k + "' must be a string";
        return false;
    }
    out = j[k].get<std::string>();
    return true;
}

bool bool_field(const json& j, const char* k, bool dflt, bool& out,
                std::string& err) {
    if (!j.contains(k)) {
        out = dflt;
        return true;
    }
    if (!j[k].is_boolean()) {
        err = std::string("'") + k + "' must be a boolean";
        return false;
    }
    out = j[k].get<bool>();
    return true;
}

bool vec3_field(const json& j, const char* k, Vec3 dflt, Vec3& out,
                std::string& err) {
    if (!j.contains(k)) {
        out = dflt;
        return true;
    }
    const json& v = j[k];
    if (!v.is_array() || v.size() != 3 || !v[0].is_number() ||
        !v[1].is_number() || !v[2].is_number()) {
        err = std::string("'") + k + "' must be [x, y, z] numbers";
        return false;
    }
    out = {static_cast<float>(v[0].get<double>()),
           static_cast<float>(v[1].get<double>()),
           static_cast<float>(v[2].get<double>())};
    return true;
}

json vec3_json(Vec3 v) { return json::array({v.x, v.y, v.z}); }

std::string fnv1a_hex(const std::vector<uint8_t>& bytes) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t b : bytes) {
        h ^= b;
        h *= 1099511628211ull;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), "fnv1a:%016llx",
                  static_cast<unsigned long long>(h));
    return buf;
}

bool read_file(const std::string& path, std::vector<uint8_t>& out,
               std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot read " + path;
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f),
               std::istreambuf_iterator<char>());
    return true;
}

// ---------------------------------------------------------------------------
// Sequencer state
// ---------------------------------------------------------------------------

struct Strip {
    std::string name;
    std::string kind = "scene";  // scene | color | image | audio
    int channel = 0;
    int start = 1;      // first timeline frame (1-based)
    int duration = 24;  // timeline frames
    int source_in = 1;  // scene frame at strip start (scene strips)
    double speed = 1.0; // scene frames per timeline frame
    std::string camera; // camera node name; empty = active camera
    Vec3 color{0, 0, 0};
    std::string texture;
    double opacity = 1.0;
    int fade_in = 0;
    int fade_out = 0;
    // Audio strips (v4.5 slice 5): a WAV file placed on the
    // timeline. `path` is read at add time (validated) and again
    // at render; `gain` is linear; `source_offset_s` skips into
    // the source. Fades are timeline frames, applied per sample.
    std::string path;
    double gain = 1.0;
    double source_offset_s = 0.0;
    // v7 slice 14 sequencer domain: declared mask attached to the
    // strip (name into SeqState.masks, "" = none), meta-group
    // name ("" = ungrouped), picture transform (scale about the
    // frame centre plus normalized offsets; 1/0/0 = identity)
    // and piecewise retiming segments [{"duration","speed"}]
    // (empty = constant `speed`). Compositing and scene-frame
    // mapping honour all four; nothing here is declared-only.
    std::string mask;
    std::string group;
    double scale = 1.0;
    double offset_x = 0.0;
    double offset_y = 0.0;
    nlohmann::json retiming = nlohmann::json::array();

    int end() const { return start + duration - 1; }
    bool covers(int frame) const {
        return frame >= start && frame <= end();
    }
    /// Scene frame shown at a timeline frame: source_in advanced by
    /// speed per timeline frame, rounded to the nearest frame.
    int scene_frame(int frame) const {
        const int d = frame - start;
        if (!retiming.is_array() || retiming.empty())
            return source_in +
                   static_cast<int>(std::llround(d * speed));
        // Piecewise-constant speed: source advance is the integral
        // of segment speeds over the first d timeline steps; past
        // the last segment its speed continues.
        double acc = 0.0;
        int remaining = d;
        double last_speed = speed;
        for (const nlohmann::json& seg : retiming) {
            if (remaining <= 0) break;
            if (!seg.is_object() || !seg.contains("duration") ||
                !seg.contains("speed") ||
                !seg["duration"].is_number() ||
                !seg["speed"].is_number())
                continue;
            const int seg_dur = static_cast<int>(
                std::llround(seg["duration"].get<double>()));
            const double seg_speed = seg["speed"].get<double>();
            if (seg_dur <= 0 || !(seg_speed > 0)) continue;
            last_speed = seg_speed;
            const int take = std::min(remaining, seg_dur);
            acc += take * seg_speed;
            remaining -= take;
        }
        if (remaining > 0) acc += remaining * last_speed;
        return source_in + static_cast<int>(std::llround(acc));
    }
    /// Composite alpha at a timeline frame: opacity ramped by the
    /// fades. Fade-in over N frames: alpha factor (f-start+1)/N on
    /// the first N frames, so the last fade frame is full. Fade-out
    /// mirrors it at the strip end. Both together multiply.
    double alpha_at(int frame) const {
        double a = opacity;
        if (fade_in > 0 && frame - start < fade_in)
            a *= static_cast<double>(frame - start + 1) / fade_in;
        if (fade_out > 0 && end() - frame < fade_out)
            a *= static_cast<double>(end() - frame + 1) / fade_out;
        return std::max(0.0, std::min(1.0, a));
    }
};

json strip_to_json(const Strip& s) {
    return {{"name", s.name},
            {"kind", s.kind},
            {"channel", s.channel},
            {"start", s.start},
            {"duration", s.duration},
            {"source_in", s.source_in},
            {"speed", s.speed},
            {"camera", s.camera},
            {"color", vec3_json(s.color)},
            {"texture", s.texture},
            {"opacity", s.opacity},
            {"fade_in", s.fade_in},
            {"fade_out", s.fade_out},
            {"path", s.path},
            {"gain", s.gain},
            {"source_offset_s", s.source_offset_s},
            {"mask", s.mask},
            {"group", s.group},
            {"scale", s.scale},
            {"offset_x", s.offset_x},
            {"offset_y", s.offset_y},
            {"retiming", s.retiming}};
}

/// Parse and validate one strip. Returns false with a named reason;
/// on load, an invalid strip is dropped, never silently repaired
/// (the same rule solids and sketches follow).
bool strip_from_json(const json& j, Strip& s, std::string& err) {
    if (!j.is_object()) {
        err = "strip must be an object";
        return false;
    }
    if (!str_field(j, "name", "", s.name, err) ||
        !str_field(j, "kind", "scene", s.kind, err) ||
        !int_field(j, "channel", 0, s.channel, err) ||
        !int_field(j, "start", 1, s.start, err) ||
        !int_field(j, "duration", 24, s.duration, err) ||
        !int_field(j, "source_in", 1, s.source_in, err) ||
        !num_field(j, "speed", 1.0, s.speed, err) ||
        !str_field(j, "camera", "", s.camera, err) ||
        !vec3_field(j, "color", {0, 0, 0}, s.color, err) ||
        !str_field(j, "texture", "", s.texture, err) ||
        !num_field(j, "opacity", 1.0, s.opacity, err) ||
        !int_field(j, "fade_in", 0, s.fade_in, err) ||
        !int_field(j, "fade_out", 0, s.fade_out, err) ||
        !str_field(j, "path", "", s.path, err) ||
        !num_field(j, "gain", 1.0, s.gain, err) ||
        !num_field(j, "source_offset_s", 0.0, s.source_offset_s, err) ||
        !str_field(j, "mask", "", s.mask, err) ||
        !str_field(j, "group", "", s.group, err) ||
        !num_field(j, "scale", 1.0, s.scale, err) ||
        !num_field(j, "offset_x", 0.0, s.offset_x, err) ||
        !num_field(j, "offset_y", 0.0, s.offset_y, err))
        return false;
    if (j.contains("retiming")) {
        if (!j["retiming"].is_array()) {
            err = "strip 'retiming' must be an array of segments";
            return false;
        }
        for (const json& seg : j["retiming"]) {
            if (!seg.is_object() || !seg.contains("duration") ||
                !seg.contains("speed") ||
                !seg["duration"].is_number() ||
                !seg["speed"].is_number() ||
                seg["duration"].get<double>() < 1 ||
                !(seg["speed"].get<double>() > 0) ||
                !std::isfinite(seg["speed"].get<double>())) {
                err = "retiming segments need duration >= 1 and "
                      "speed > 0";
                return false;
            }
        }
        s.retiming = j["retiming"];
    }
    if (s.name.empty()) {
        err = "strip needs a 'name'";
        return false;
    }
    if (s.kind != "scene" && s.kind != "color" && s.kind != "image" &&
        s.kind != "audio") {
        err = "strip kind must be scene, color, image or audio, got '" +
              s.kind + "'";
        return false;
    }
    if (s.start < 1) {
        err = "strip 'start' must be >= 1 (timeline frames are 1-based)";
        return false;
    }
    if (s.duration < 1) {
        err = "strip 'duration' must be >= 1 frame";
        return false;
    }
    if (s.speed <= 0) {
        err = "strip 'speed' must be > 0";
        return false;
    }
    if (s.opacity < 0 || s.opacity > 1) {
        err = "strip 'opacity' must be in [0, 1]";
        return false;
    }
    if (s.fade_in < 0 || s.fade_out < 0) {
        err = "strip fades must be >= 0 frames";
        return false;
    }
    if (s.kind == "image" && s.texture.empty()) {
        err = "image strip needs a 'texture' name";
        return false;
    }
    if (s.kind == "audio" && s.path.empty()) {
        err = "audio strip needs a 'path' to a WAV file";
        return false;
    }
    if (s.gain < 0.0 || s.gain > 16.0) {
        err = "strip 'gain' must be in [0, 16]";
        return false;
    }
    if (s.source_offset_s < 0.0) {
        err = "strip 'source_offset_s' must be >= 0";
        return false;
    }
    if (!(s.scale > 0.0) || s.scale > 8.0) {
        err = "strip 'scale' must be in (0, 8]";
        return false;
    }
    if (s.offset_x < -2.0 || s.offset_x > 2.0 ||
        s.offset_y < -2.0 || s.offset_y > 2.0) {
        err = "strip offsets must be in [-2, 2] frame units";
        return false;
    }
    return true;
}

std::vector<Strip> parse_strips(const SeqState& state) {
    std::vector<Strip> out;
    if (!state.strips.is_array()) return out;
    for (const json& j : state.strips) {
        Strip s;
        std::string err;
        if (strip_from_json(j, s, err)) out.push_back(std::move(s));
    }
    return out;
}

int timeline_frames(const std::vector<Strip>& strips) {
    int total = 0;
    for (const Strip& s : strips) total = std::max(total, s.end());
    return total;
}

struct SeqConfig {
    int fps = 24;
    int width = 320;
    int height = 180;
    int sample_rate = 48000;  // audio mix rate (v4.5 slice 5)
    int channels = 2;         // audio mix channels, 1 or 2
};

SeqConfig parse_config(const SeqState& state) {
    SeqConfig c;
    std::string err;
    if (state.config.is_object()) {
        int_field(state.config, "fps", c.fps, c.fps, err);
        int_field(state.config, "width", c.width, c.width, err);
        int_field(state.config, "height", c.height, c.height, err);
        int_field(state.config, "sample_rate", c.sample_rate,
                  c.sample_rate, err);
        int_field(state.config, "channels", c.channels, c.channels, err);
    }
    c.fps = std::max(1, std::min(240, c.fps));
    c.width = std::max(16, std::min(1920, c.width));
    c.height = std::max(16, std::min(1080, c.height));
    c.sample_rate = std::max(8000, std::min(192000, c.sample_rate));
    c.channels = c.channels == 1 ? 1 : 2;
    return c;
}

}  // namespace

json seq_state_to_json(const SeqState& s) {
    return {{"config", s.config}, {"strips", s.strips}, {"tracks", s.tracks},
            {"masks", s.masks}, {"strokes", s.strokes}};
}

void seq_state_from_json(const json& j, SeqState& s) {
    s = SeqState{};
    if (!j.is_object()) return;
    if (j.contains("config") && j["config"].is_object())
        s.config = j["config"];
    if (j.contains("strips") && j["strips"].is_array()) {
        // Invalid strips are dropped on load, never repaired.
        s.strips = json::array();
        for (const json& js : j["strips"]) {
            Strip strip;
            std::string err;
            if (strip_from_json(js, strip, err))
                s.strips.push_back(strip_to_json(strip));
        }
    }
    if (j.contains("tracks") && j["tracks"].is_object())
        s.tracks = j["tracks"];
    if (j.contains("masks") && j["masks"].is_object()) {
        // Malformed masks are dropped on load, never repaired.
        s.masks = json::object();
        for (auto it = j["masks"].begin(); it != j["masks"].end(); ++it) {
            const json& jm = it.value();
            if (!jm.is_object() || !jm.contains("points") ||
                !jm["points"].is_array() || jm["points"].size() < 3)
                continue;
            bool valid = true;
            for (const json& jp : jm["points"])
                if (!jp.is_array() || jp.size() != 2 ||
                    !jp[0].is_number() || !jp[1].is_number())
                    valid = false;
            if (valid) s.masks[it.key()] = jm;
        }
    }
    if (j.contains("strokes") && j["strokes"].is_object()) {
        // Malformed stroke records are dropped on load, never
        // repaired; defective-but-parseable records (duplicate
        // points, out-of-range pressure) are kept so
        // stroke_repair_pass can audit them.
        s.strokes = json::object();
        for (auto it = j["strokes"].begin(); it != j["strokes"].end();
             ++it) {
            const json& js = it.value();
            if (!js.is_object() || !js.contains("points") ||
                !js["points"].is_array() || js["points"].size() < 2)
                continue;
            bool valid = true;
            for (const json& jp : js["points"]) {
                if (!jp.is_array() || jp.size() < 2 || jp.size() > 4)
                    valid = false;
                else
                    for (const json& v : jp)
                        if (!v.is_number() ||
                            !std::isfinite(v.get<double>()))
                            valid = false;
            }
            if (valid) s.strokes[it.key()] = js;
        }
    }
}

namespace {

// ---------------------------------------------------------------------------
// Frame rendering / compositing
// ---------------------------------------------------------------------------

/// Pose a scratch camera node on a working scene copy at eye/target
/// and make it active. The copy is discarded by the caller, so the
/// live scene never moves.
void set_scratch_camera(Scene& work, Vec3 eye, Vec3 target, float fov_deg,
                        float roll_deg = 0.0f) {
    int cam = -1;
    for (size_t i = 0; i < work.nodes.size(); ++i) {
        if (work.nodes[i].type == NodeType::Camera &&
            work.nodes[i].name == "SeqCam") {
            cam = static_cast<int>(i);
            break;
        }
    }
    if (cam < 0) {
        Node n;
        n.type = NodeType::Camera;
        n.name = "SeqCam";
        cam = work.add_node(n);
    }
    Node& n = work.nodes[static_cast<size_t>(cam)];
    n.translation = eye;
    n.rotation_deg = camera_euler_from_forward(normalize(target - eye));
    n.rotation_deg.z = roll_deg;
    n.fov_deg = fov_deg;
    work.active_camera = cam;
}

/// Render the working copy through a named camera node (empty name =
/// whatever camera is active). Returns false with a named reason
/// when the named camera does not exist.
bool render_through(Scene& work, const std::string& camera, int w, int h,
                    Preview& out, std::string& err) {
    if (!camera.empty()) {
        int idx = work.find_node(camera);
        if (idx < 0 ||
            work.nodes[static_cast<size_t>(idx)].type != NodeType::Camera) {
            err = "no camera node named '" + camera + "'";
            return false;
        }
        work.active_camera = idx;
    }
    out = render_preview(work, w, h, 1);
    return true;
}

/// One strip's pixels at a timeline frame, RGB bytes w*h*3. Scene
/// strips render the working copy posed at the mapped scene frame;
/// renders are cached per (strip, scene frame) by the caller via
/// `cache` so slow-motion strips do not re-render repeated frames.
bool strip_pixels(Scene& work, const Scene& live, const Strip& s, int frame,
                  int w, int h,
                  std::map<std::pair<std::string, int>,
                           std::vector<uint8_t>>& cache,
                  std::vector<uint8_t>& rgb, std::string& err) {
    rgb.assign(static_cast<size_t>(w) * h * 3, 0);
    if (s.kind == "color") {
        auto byte = [](float c) {
            return static_cast<uint8_t>(
                std::llround(std::max(0.0f, std::min(1.0f, c)) * 255.0f));
        };
        const uint8_t r = byte(s.color.x), g = byte(s.color.y),
                      b = byte(s.color.z);
        for (size_t i = 0; i + 2 < rgb.size(); i += 3) {
            rgb[i] = r;
            rgb[i + 1] = g;
            rgb[i + 2] = b;
        }
        return true;
    }
    if (s.kind == "image") {
        const Texture* tex = nullptr;
        for (const Texture& t : live.textures)
            if (t.name == s.texture) tex = &t;
        if (!tex) {
            err = "image strip '" + s.name + "': no texture named '" +
                  s.texture + "'";
            return false;
        }
        if (tex->mime_type != "image/png") {
            err = "image strip '" + s.name + "': texture '" + s.texture +
                  "' is " + tex->mime_type +
                  "; the engine has no JPEG decoder, PNG only";
            return false;
        }
        int tw = 0, th = 0;
        std::vector<uint8_t> rgba;
        if (!decode_png_rgba(tex->bytes, tw, th, rgba, err)) {
            err = "image strip '" + s.name + "': " + err;
            return false;
        }
        // Nearest-neighbour stretch to the frame; documented, not
        // filtered, so a pixel-exact test can predict it.
        for (int y = 0; y < h; ++y) {
            const int ty = std::min(th - 1, y * th / h);
            for (int x = 0; x < w; ++x) {
                const int tx = std::min(tw - 1, x * tw / w);
                const size_t si = (static_cast<size_t>(ty) * tw + tx) * 4;
                const size_t di = (static_cast<size_t>(y) * w + x) * 3;
                rgb[di] = rgba[si];
                rgb[di + 1] = rgba[si + 1];
                rgb[di + 2] = rgba[si + 2];
            }
        }
        return true;
    }
    // Scene strip.
    const int sf = s.scene_frame(frame);
    const auto key = std::make_pair(s.name, sf);
    auto hit = cache.find(key);
    if (hit != cache.end()) {
        rgb = hit->second;
        return true;
    }
    apply_frame(work, sf);
    Preview img;
    if (!render_through(work, s.camera, w, h, img, err)) {
        err = "scene strip '" + s.name + "': " + err;
        return false;
    }
    for (size_t i = 0, j = 0; i + 3 < img.rgba.size(); i += 4, j += 3) {
        rgb[j] = img.rgba[i];
        rgb[j + 1] = img.rgba[i + 1];
        rgb[j + 2] = img.rgba[i + 2];
    }
    cache[key] = rgb;
    return true;
}

/// Composite one timeline frame: strips covering it, bottom channel
/// first, alpha-over on black. Returns the topmost strip name (""
/// when the frame is a gap).
bool composite_frame(Scene& work, const Scene& live,
                     const std::vector<Strip>& strips, int frame, int w,
                     int h,
                     std::map<std::pair<std::string, int>,
                              std::vector<uint8_t>>& cache,
                     std::vector<uint8_t>& rgb, std::string& top,
                     std::string& err) {
    rgb.assign(static_cast<size_t>(w) * h * 3, 0);
    std::vector<const Strip*> covering;
    for (const Strip& s : strips)
        if (s.kind != "audio" && s.covers(frame)) covering.push_back(&s);
    std::stable_sort(covering.begin(), covering.end(),
                     [](const Strip* a, const Strip* b) {
                         return a->channel < b->channel;
                     });
    top = covering.empty() ? "" : covering.back()->name;
    for (const Strip* s : covering) {
        const double a = s->alpha_at(frame);
        if (a <= 0) continue;
        std::vector<uint8_t> src;
        if (!strip_pixels(work, live, *s, frame, w, h, cache, src, err))
            return false;
        // v7 slice 14: declared mask + picture transform. Mask
        // alpha is binary point-in-polygon at pixel centres
        // (feather declared on the mask, not rendered); transform
        // samples the source nearest-neighbour through scale about
        // the frame centre plus normalized offsets, alpha zero
        // outside the source rectangle.
        std::vector<std::pair<double, double>> poly;
        if (!s->mask.empty() && live.seq.masks.is_object() &&
            live.seq.masks.contains(s->mask)) {
            const json& jm = live.seq.masks[s->mask];
            if (jm.is_object() && jm.contains("points") &&
                jm["points"].is_array())
                for (const json& jp : jm["points"])
                    if (jp.is_array() && jp.size() == 2 &&
                        jp[0].is_number() && jp[1].is_number())
                        poly.push_back({jp[0].get<double>(),
                                        jp[1].get<double>()});
        }
        const bool transformed =
            s->scale != 1.0 || s->offset_x != 0.0 || s->offset_y != 0.0;
        if (poly.size() < 3 && !transformed) {
            if (a >= 1.0) {
                rgb = std::move(src);
            } else {
                for (size_t i = 0; i < rgb.size(); ++i)
                    rgb[i] = static_cast<uint8_t>(std::llround(
                        src[i] * a + rgb[i] * (1.0 - a)));
            }
            continue;
        }
        auto inside = [&](double x, double y) {
            bool in = false;
            for (size_t i = 0, j = poly.size() - 1; i < poly.size();
                 j = i++) {
                const double xi = poly[i].first, yi = poly[i].second;
                const double xj = poly[j].first, yj = poly[j].second;
                if ((yi > y) != (yj > y) &&
                    x < (xj - xi) * (y - yi) / (yj - yi) + xi)
                    in = !in;
            }
            return in;
        };
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const double u = (x + 0.5) / w;
                const double v = (y + 0.5) / h;
                if (poly.size() >= 3 && !inside(u, v)) continue;
                double su = u, sv = v;
                if (transformed) {
                    su = (u - 0.5 - s->offset_x) / s->scale + 0.5;
                    sv = (v - 0.5 - s->offset_y) / s->scale + 0.5;
                    if (su < 0.0 || su >= 1.0 || sv < 0.0 || sv >= 1.0)
                        continue;
                }
                const int sx = std::min(w - 1, int(su * w));
                const int sy = std::min(h - 1, int(sv * h));
                const size_t si =
                    (static_cast<size_t>(sy) * w + sx) * 3;
                const size_t di =
                    (static_cast<size_t>(y) * w + x) * 3;
                for (int c = 0; c < 3; ++c)
                    rgb[di + c] = static_cast<uint8_t>(std::llround(
                        src[si + c] * a + rgb[di + c] * (1.0 - a)));
            }
        }
    }
    return true;
}


// ---------------------------------------------------------------------------
// Audio (v4.5 slice 5): WAV strips mixed sample-accurately onto
// the timeline frame grid and muxed into the AVI (or written as a
// WAV sidecar). The mix is double precision; clipping is counted
// and reported, never silent.
// ---------------------------------------------------------------------------

struct WavData {
    int sample_rate = 0;
    int channels = 0;
    /// Interleaved samples normalised to [-1, 1].
    std::vector<double> samples;
    size_t frames() const {
        return channels > 0 ? samples.size() / static_cast<size_t>(channels)
                            : 0;
    }
};

/// Parse a RIFF/WAVE file: PCM integer 8/16/24/32-bit and IEEE
/// float 32/64-bit, 1-2 channels. Anything else is refused with
/// the format named — no silent misread of compressed audio.
bool read_wav(const std::string& path, WavData& out, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!read_file(path, bytes, err)) return false;
    auto tag_at = [&](size_t at, const char* tag) {
        return at + 4 <= bytes.size() &&
               std::memcmp(bytes.data() + at, tag, 4) == 0;
    };
    auto u16 = [&](size_t at) {
        return static_cast<uint32_t>(bytes[at] | (bytes[at + 1] << 8));
    };
    auto u32 = [&](size_t at) {
        return static_cast<uint32_t>(bytes[at]) |
               (static_cast<uint32_t>(bytes[at + 1]) << 8) |
               (static_cast<uint32_t>(bytes[at + 2]) << 16) |
               (static_cast<uint32_t>(bytes[at + 3]) << 24);
    };
    if (bytes.size() < 44 || !tag_at(0, "RIFF") || !tag_at(8, "WAVE")) {
        err = path + " is not a RIFF/WAVE file";
        return false;
    }
    int format = 0, channels = 0, sample_rate = 0, bits = 0;
    size_t data_at = 0, data_len = 0;
    bool have_fmt = false, have_data = false;
    size_t at = 12;
    while (at + 8 <= bytes.size()) {
        const uint32_t chunk_len = u32(at + 4);
        const size_t body = at + 8;
        if (body + chunk_len > bytes.size()) {
            err = path + ": truncated WAV chunk";
            return false;
        }
        if (tag_at(at, "fmt ") && chunk_len >= 16) {
            format = static_cast<int>(u16(body));
            channels = static_cast<int>(u16(body + 2));
            sample_rate = static_cast<int>(u32(body + 4));
            bits = static_cast<int>(u16(body + 14));
            have_fmt = true;
        } else if (tag_at(at, "data")) {
            data_at = body;
            data_len = chunk_len;
            have_data = true;
        }
        at = body + chunk_len + (chunk_len % 2);
    }
    if (!have_fmt || !have_data) {
        err = path + ": WAV needs fmt and data chunks";
        return false;
    }
    if (channels < 1 || channels > 2) {
        err = path + ": " + std::to_string(channels) +
              "-channel WAV is not supported (1-2 channels)";
        return false;
    }
    if (sample_rate < 1000 || sample_rate > 384000) {
        err = path + ": sample rate " + std::to_string(sample_rate) +
              " out of range";
        return false;
    }
    const bool is_float = format == 3;
    if (format != 1 && !is_float) {
        err = path + ": WAV format " + std::to_string(format) +
              " is not PCM (1) or IEEE float (3); compressed audio "
              "is refused, not misread";
        return false;
    }
    if (is_float ? (bits != 32 && bits != 64)
                 : (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
        err = path + ": " + std::to_string(bits) + "-bit " +
              (is_float ? "float" : "PCM") + " WAV is not supported";
        return false;
    }
    const size_t bytes_per = static_cast<size_t>(bits / 8);
    const size_t count = data_len / bytes_per;
    out.sample_rate = sample_rate;
    out.channels = channels;
    out.samples.resize(count);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* p = bytes.data() + data_at + i * bytes_per;
        double v = 0.0;
        if (is_float && bits == 32) {
            float f;
            std::memcpy(&f, p, 4);
            v = f;
        } else if (is_float) {
            std::memcpy(&v, p, 8);
        } else if (bits == 8) {
            v = (static_cast<int>(p[0]) - 128) / 128.0;
        } else if (bits == 16) {
            const int16_t x = static_cast<int16_t>(p[0] | (p[1] << 8));
            v = x / 32768.0;
        } else if (bits == 24) {
            int32_t x = p[0] | (p[1] << 8) | (p[2] << 16);
            if (x & 0x800000) x |= ~0xffffff;
            v = x / 8388608.0;
        } else {
            const int32_t x = static_cast<int32_t>(
                static_cast<uint32_t>(p[0]) |
                (static_cast<uint32_t>(p[1]) << 8) |
                (static_cast<uint32_t>(p[2]) << 16) |
                (static_cast<uint32_t>(p[3]) << 24));
            v = x / 2147483648.0;
        }
        if (!std::isfinite(v)) v = 0.0;
        out.samples[i] = std::max(-1.0, std::min(1.0, v));
    }
    return true;
}

struct AudioMix {
    int sample_rate = 48000;
    int channels = 2;
    std::vector<int16_t> samples;  ///< interleaved
    double peak = 0.0;             ///< pre-clamp peak, linear
    int64_t clipped = 0;           ///< samples that hit the clamp
    std::vector<std::string> strips;
};

/// Mix every audio strip covering timeline frames [start, end]
/// onto the sample grid: timeline frame f starts at sample
/// round((f-1) * sample_rate / fps) of the full timeline, so a
/// strip placed at frame f lands sample-accurately. Sources are
/// linearly resampled to the mix rate; mono feeds every channel,
/// stereo into a mono mix averages. Fade ramps are linear in
/// samples over the fade's frame span: at k samples into a
/// fade-in of F frames the factor is min(1, (k+1)/(F*sr/fps)),
/// mirroring the picture alpha ramp's last-frame-full rule.
bool mix_audio(const std::vector<Strip>& strips, const SeqConfig& c,
               int start_frame, int end_frame, AudioMix& mix,
               std::string& err) {
    mix.sample_rate = c.sample_rate;
    mix.channels = c.channels;
    const double spf = static_cast<double>(c.sample_rate) / c.fps;
    const int64_t first_sample =
        std::llround((start_frame - 1) * spf);
    const int64_t total_samples =
        std::llround(end_frame * spf) - first_sample;
    if (total_samples < 0 || total_samples > 48000LL * 3600) {
        err = "audio mix length out of range";
        return false;
    }
    std::vector<double> acc(
        static_cast<size_t>(total_samples) * c.channels, 0.0);
    for (const Strip& s : strips) {
        if (s.kind != "audio") continue;
        if (s.end() < start_frame || s.start > end_frame) continue;
        WavData wav;
        if (!read_wav(s.path, wav, err)) {
            err = "audio strip '" + s.name + "': " + err;
            return false;
        }
        mix.strips.push_back(s.name);
        const int64_t strip_first =
            std::llround((s.start - 1) * spf) - first_sample;
        const int64_t strip_len =
            std::llround(s.duration * spf);
        const double src_per_out =
            static_cast<double>(wav.sample_rate) / c.sample_rate;
        const double src_offset = s.source_offset_s * wav.sample_rate;
        const double fade_in_samples = s.fade_in * spf;
        const double fade_out_samples = s.fade_out * spf;
        for (int64_t i = 0; i < strip_len; ++i) {
            const int64_t out_i = strip_first + i;
            if (out_i < 0 || out_i >= total_samples) continue;
            const double src_pos = src_offset + i * src_per_out;
            const int64_t src_i = static_cast<int64_t>(std::floor(src_pos));
            if (src_i < 0 || src_i >= static_cast<int64_t>(wav.frames()))
                continue;
            const double frac = src_pos - static_cast<double>(src_i);
            auto src_sample = [&](int ch) {
                const int64_t j = std::min<int64_t>(
                    src_i + 1, static_cast<int64_t>(wav.frames()) - 1);
                const double a =
                    wav.samples[static_cast<size_t>(src_i) * wav.channels + ch];
                const double b =
                    wav.samples[static_cast<size_t>(j) * wav.channels + ch];
                return a + (b - a) * frac;
            };
            double g = s.gain;
            if (fade_in_samples > 0)
                g *= std::min(1.0, (i + 1) / fade_in_samples);
            if (fade_out_samples > 0)
                g *= std::min(1.0, (strip_len - i) / fade_out_samples);
            if (g == 0.0) continue;
            for (int ch = 0; ch < c.channels; ++ch) {
                double v;
                if (wav.channels == 1)
                    v = src_sample(0);
                else if (c.channels == 1)
                    v = 0.5 * (src_sample(0) + src_sample(1));
                else
                    v = src_sample(ch);
                acc[static_cast<size_t>(out_i) * c.channels + ch] += v * g;
            }
        }
    }
    mix.samples.resize(acc.size());
    for (size_t i = 0; i < acc.size(); ++i) {
        const double v = acc[i];
        mix.peak = std::max(mix.peak, std::fabs(v));
        if (v > 1.0 || v < -1.0) ++mix.clipped;
        const double clamped = std::max(-1.0, std::min(1.0, v));
        mix.samples[i] = static_cast<int16_t>(
            std::llround(clamped * 32767.0));
    }
    return true;
}

/// Write the mix as a 16-bit PCM WAV sidecar.
bool write_wav(const std::string& path, const AudioMix& mix,
               std::string& err) {
    std::vector<uint8_t> out;
    auto tag = [&](const char* t) {
        for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>(t[i]));
    };
    auto u16 = [&](uint16_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xff));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
    };
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i)
            out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xff));
    };
    const uint32_t data_bytes =
        static_cast<uint32_t>(mix.samples.size() * 2);
    const uint16_t block = static_cast<uint16_t>(mix.channels * 2);
    tag("RIFF");
    u32(36 + data_bytes);
    tag("WAVE");
    tag("fmt ");
    u32(16);
    u16(1);
    u16(static_cast<uint16_t>(mix.channels));
    u32(static_cast<uint32_t>(mix.sample_rate));
    u32(static_cast<uint32_t>(mix.sample_rate) * block);
    u16(block);
    u16(16);
    tag("data");
    u32(data_bytes);
    for (int16_t v : mix.samples) u16(static_cast<uint16_t>(v));
    std::ofstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    f.write(reinterpret_cast<const char*>(out.data()),
            static_cast<std::streamsize>(out.size()));
    if (!f) {
        err = "cannot write " + path;
        return false;
    }
    return true;
}

}  // namespace

// ---------------------------------------------------------------------------
// Sequencer ops
// ---------------------------------------------------------------------------

SeqResult seq_config_op(Scene& scene, const json& op) {
    SeqConfig c = parse_config(scene.seq);
    std::string err;
    if (!int_field(op, "fps", c.fps, c.fps, err) ||
        !int_field(op, "width", c.width, c.width, err) ||
        !int_field(op, "height", c.height, c.height, err) ||
        !int_field(op, "sample_rate", c.sample_rate, c.sample_rate, err) ||
        !int_field(op, "channels", c.channels, c.channels, err))
        return fail("seq_config: " + err);
    if (c.fps < 1 || c.fps > 240)
        return fail("seq_config: 'fps' must be in [1, 240]");
    if (c.width < 16 || c.width > 1920 || c.height < 16 || c.height > 1080)
        return fail("seq_config: frame size must be within 16x16..1920x1080");
    if (c.sample_rate < 8000 || c.sample_rate > 192000)
        return fail("seq_config: 'sample_rate' must be in [8000, 192000]");
    if (c.channels < 1 || c.channels > 2)
        return fail("seq_config: 'channels' must be 1 or 2");
    scene.seq.config = {{"fps", c.fps},
                        {"width", c.width},
                        {"height", c.height},
                        {"sample_rate", c.sample_rate},
                        {"channels", c.channels}};
    return ok("sequencer configured: " + std::to_string(c.width) + "x" +
                  std::to_string(c.height) + " at " + std::to_string(c.fps) +
                  " fps, audio " + std::to_string(c.sample_rate) + " Hz " +
                  std::to_string(c.channels) + "ch",
              {{"fps", c.fps},
               {"width", c.width},
               {"height", c.height},
               {"sample_rate", c.sample_rate},
               {"channels", c.channels}});
}

SeqResult seq_add_op(Scene& scene, const json& op) {
    Strip s;
    std::string err;
    if (!strip_from_json(op, s, err)) return fail("seq_add: " + err);
    for (const Strip& e : parse_strips(scene.seq)) {
        if (e.name == s.name)
            return fail("seq_add: a strip named '" + s.name +
                        "' already exists; remove it first");
    }
    if (s.kind == "scene" && !s.camera.empty()) {
        const int idx = scene.find_node(s.camera);
        if (idx < 0 ||
            scene.nodes[static_cast<size_t>(idx)].type != NodeType::Camera)
            return fail("seq_add: no camera node named '" + s.camera + "'");
    }
    if (s.kind == "image") {
        bool found = false;
        for (const Texture& t : scene.textures)
            if (t.name == s.texture) found = true;
        if (!found)
            return fail("seq_add: no texture named '" + s.texture + "'");
    }
    if (s.kind == "audio") {
        WavData wav;
        if (!read_wav(s.path, wav, err))
            return fail("seq_add: " + err);
    }
    if (!scene.seq.strips.is_array()) scene.seq.strips = json::array();
    scene.seq.strips.push_back(strip_to_json(s));
    const int total = timeline_frames(parse_strips(scene.seq));
    return ok("strip '" + s.name + "' placed on channel " +
                  std::to_string(s.channel) + ", frames " +
                  std::to_string(s.start) + ".." + std::to_string(s.end()),
              {{"strip", strip_to_json(s)},
               {"timeline_frames", total},
               {"strips", static_cast<int>(scene.seq.strips.size())}});
}

SeqResult seq_remove_op(Scene& scene, const json& op) {
    std::string name, err;
    if (!str_field(op, "name", "", name, err))
        return fail("seq_remove: " + err);
    if (name.empty()) return fail("seq_remove needs a strip 'name'");
    json kept = json::array();
    bool removed = false;
    if (scene.seq.strips.is_array()) {
        for (const json& j : scene.seq.strips) {
            Strip s;
            std::string e2;
            if (strip_from_json(j, s, e2) && s.name == name) {
                removed = true;
                continue;
            }
            kept.push_back(j);
        }
    }
    if (!removed) return fail("seq_remove: no strip named '" + name + "'");
    scene.seq.strips = kept;
    return ok("strip '" + name + "' removed",
              {{"removed", name},
               {"timeline_frames", timeline_frames(parse_strips(scene.seq))},
               {"strips", static_cast<int>(kept.size())}});
}

namespace {

/// Cut-list runs: consecutive frames sharing the same top strip
/// ("" = gap). Exact arithmetic over the placed strips.
json cut_runs(const std::vector<Strip>& strips, int total) {
    json runs = json::array();
    std::string cur;
    int run_start = 1;
    for (int f = 1; f <= total + 1; ++f) {
        std::string top;
        if (f <= total) {
            int best_channel = 0;
            bool any = false;
            for (const Strip& s : strips) {
                if (s.kind != "audio" && s.covers(f) &&
                    (!any || s.channel >= best_channel)) {
                    any = true;
                    best_channel = s.channel;
                    top = s.name;
                }
            }
        }
        if (f == 1) {
            cur = top;
            run_start = 1;
        } else if (top != cur || f == total + 1) {
            runs.push_back({{"strip", cur.empty() ? json(nullptr) : json(cur)},
                            {"start", run_start},
                            {"end", f - 1},
                            {"frames", f - run_start}});
            cur = top;
            run_start = f;
        }
    }
    return runs;
}

}  // namespace

SeqResult seq_report_op(const Scene& scene, const json& /*op*/) {
    const SeqConfig c = parse_config(scene.seq);
    const std::vector<Strip> strips = parse_strips(scene.seq);
    const int total = timeline_frames(strips);
    json strip_list = json::array();
    for (const Strip& s : strips) {
        json j = strip_to_json(s);
        j["end"] = s.end();
        j["scene_in"] = s.kind == "scene" ? json(s.scene_frame(s.start))
                                          : json(nullptr);
        j["scene_out"] = s.kind == "scene" ? json(s.scene_frame(s.end()))
                                           : json(nullptr);
        strip_list.push_back(std::move(j));
    }
    // Same-channel overlaps are legal (later strip composites over)
    // but worth naming: they are usually an editing mistake.
    json overlaps = json::array();
    for (size_t i = 0; i < strips.size(); ++i)
        for (size_t k = i + 1; k < strips.size(); ++k) {
            const Strip& a = strips[i];
            const Strip& b = strips[k];
            if (a.channel != b.channel) continue;
            const int lo = std::max(a.start, b.start);
            const int hi = std::min(a.end(), b.end());
            if (lo <= hi)
                overlaps.push_back({{"a", a.name},
                                    {"b", b.name},
                                    {"channel", a.channel},
                                    {"start", lo},
                                    {"end", hi}});
        }
    json audio_strips = json::array();
    for (const Strip& s : strips)
        if (s.kind == "audio") audio_strips.push_back(s.name);
    const json audio_report =
        audio_strips.empty()
            ? json("none: no audio strips on the timeline")
            : json{{"strips", audio_strips},
                   {"sample_rate", c.sample_rate},
                   {"channels", c.channels},
                   {"mux", "PCM audio stream in the AVI; optional WAV "
                           "sidecar via seq_render 'audio_path'"}};
    json runs = cut_runs(strips, total);
    int gap_frames = 0;
    for (const json& r : runs)
        if (r["strip"].is_null()) gap_frames += r["frames"].get<int>();
    return ok("sequencer: " + std::to_string(strips.size()) + " strips, " +
                  std::to_string(total) + " frames at " +
                  std::to_string(c.fps) + " fps",
              {{"fps", c.fps},
               {"width", c.width},
               {"height", c.height},
               {"timeline_frames", total},
               {"duration_s",
                total > 0 ? static_cast<double>(total) / c.fps : 0.0},
               {"strips", strip_list},
               {"cut_list", runs},
               {"gap_frames", gap_frames},
               {"same_channel_overlaps", overlaps},
               {"audio", audio_report}});
}

SeqResult seq_render_op(const Scene& scene, const json& op) {
    const SeqConfig c = parse_config(scene.seq);
    const std::vector<Strip> strips = parse_strips(scene.seq);
    const int total = timeline_frames(strips);
    if (total == 0)
        return fail("seq_render: the timeline is empty; add a strip first");
    std::string path, frames_dir, audio_path, err;
    int start = 1, end = total;
    if (!str_field(op, "path", "", path, err) ||
        !str_field(op, "frames_dir", "", frames_dir, err) ||
        !str_field(op, "audio_path", "", audio_path, err) ||
        !int_field(op, "start_frame", 1, start, err) ||
        !int_field(op, "end_frame", total, end, err))
        return fail("seq_render: " + err);
    if (path.empty() && frames_dir.empty() && audio_path.empty())
        return fail("seq_render needs 'path' (MJPEG AVI), "
                    "'frames_dir' (PNG frames) and/or 'audio_path' "
                    "(WAV sidecar)");
    if (start < 1 || end > total || start > end)
        return fail("seq_render: frame range must be within 1.." +
                    std::to_string(total));
    if (end - start + 1 > 3600)
        return fail("seq_render: frame range cap is 3600 frames per call");

    Scene work = scene;
    std::map<std::pair<std::string, int>, std::vector<uint8_t>> cache;
    std::vector<std::vector<uint8_t>> frames_rgb;
    std::map<std::string, int> strip_frames;
    int gap_frames = 0;
    for (int f = start; f <= end; ++f) {
        std::vector<uint8_t> rgb;
        std::string top;
        if (!composite_frame(work, scene, strips, f, c.width, c.height,
                             cache, rgb, top, err))
            return fail("seq_render frame " + std::to_string(f) + ": " + err);
        if (top.empty())
            ++gap_frames;
        else
            ++strip_frames[top];
        if (!frames_dir.empty()) {
            Preview img;
            img.w = c.width;
            img.h = c.height;
            img.rgba.assign(static_cast<size_t>(c.width) * c.height * 4, 255);
            for (size_t i = 0, j = 0; j + 2 < rgb.size(); i += 4, j += 3) {
                img.rgba[i] = rgb[j];
                img.rgba[i + 1] = rgb[j + 1];
                img.rgba[i + 2] = rgb[j + 2];
            }
            char name[64];
            std::snprintf(name, sizeof(name), "/frame_%04d.png", f);
            if (!write_png(img, frames_dir + name, err))
                return fail("seq_render: " + err);
        }
        frames_rgb.push_back(std::move(rgb));
    }

    json data = {{"frames", static_cast<int>(frames_rgb.size())},
                 {"fps", c.fps},
                 {"width", c.width},
                 {"height", c.height},
                 {"start_frame", start},
                 {"end_frame", end},
                 {"duration_s",
                  static_cast<double>(frames_rgb.size()) / c.fps},
                 {"gap_frames", gap_frames},
                 {"cached_scene_renders", static_cast<int>(cache.size())}};
    json per_strip = json::object();
    for (const auto& kv : strip_frames) per_strip[kv.first] = kv.second;
    data["top_strip_frames"] = per_strip;

    // Audio: mix the strips covering the rendered range. The mix
    // is muxed into the AVI as a PCM stream and/or written as a
    // WAV sidecar; with no audio strips both stay picture-only
    // and the report says so.
    AudioMix mix;
    const bool have_audio_strips =
        std::any_of(strips.begin(), strips.end(), [&](const Strip& s) {
            return s.kind == "audio" && s.end() >= start && s.start <= end;
        });
    if (have_audio_strips) {
        if (!mix_audio(strips, c, start, end, mix, err))
            return fail("seq_render: " + err);
        json names = json::array();
        for (const std::string& n : mix.strips) names.push_back(n);
        data["audio"] = {
            {"strips", names},
            {"sample_rate", mix.sample_rate},
            {"channels", mix.channels},
            {"sample_frames",
             static_cast<int64_t>(mix.samples.size() /
                                  static_cast<size_t>(mix.channels))},
            {"peak", mix.peak},
            {"clipped_samples", mix.clipped},
            {"muxed_in_avi", !path.empty()}};
    } else {
        data["audio"] = "none: no audio strips cover the rendered range";
    }
    if (!audio_path.empty()) {
        if (!have_audio_strips) {
            // Still write the silent sidecar the caller asked for,
            // sized to the rendered range.
            if (!mix_audio(strips, c, start, end, mix, err))
                return fail("seq_render: " + err);
        }
        if (!write_wav(audio_path, mix, err))
            return fail("seq_render: " + err);
        data["audio_path"] = audio_path;
    }
    if (!path.empty()) {
        AviAudio avi_audio;
        const AviAudio* audio_ptr = nullptr;
        if (have_audio_strips) {
            avi_audio.sample_rate = mix.sample_rate;
            avi_audio.channels = mix.channels;
            avi_audio.samples = mix.samples;
            audio_ptr = &avi_audio;
        }
        if (!write_mjpeg_avi(path, frames_rgb, c.width, c.height, c.fps,
                             err, audio_ptr))
            return fail("seq_render: " + err);
        std::vector<uint8_t> bytes;
        if (!read_file(path, bytes, err)) return fail("seq_render: " + err);
        data["path"] = path;
        data["bytes"] = static_cast<int64_t>(bytes.size());
        data["fnv1a"] = fnv1a_hex(bytes);
        data["codec"] = have_audio_strips ? "MJPG + PCM audio in AVI"
                                          : "MJPG in AVI";
    }
    if (!frames_dir.empty()) data["frames_dir"] = frames_dir;
    return ok("sequence rendered: " +
                  std::to_string(frames_rgb.size()) + " frames at " +
                  std::to_string(c.fps) + " fps",
              std::move(data));
}

// ---------------------------------------------------------------------------
// Motion tracking
// ---------------------------------------------------------------------------

namespace {

/// One footage frame: interleaved RGB float channels (0..255) for
/// the tracker. Colour is load-bearing, not decoration: scene
/// footage features are colour, texture and geometry edges, and
/// distinct albedos can be luminance-matched. A grayscale tracker
/// sees those features as flat; a colour NCC / Lucas-Kanade
/// tracker does not. Pixel (i, j) centre is at
/// (i + 0.5, j + 0.5) in the coordinate system track_points
/// reports, matching the renderer's projection:
/// sx = (ndc.x * 0.5 + 0.5) * w.
struct ColorFrame {
    int w = 0, h = 0;
    std::vector<float> px;  // w*h*3, RGB interleaved
    float sample(double x, double y, int channel) const {
        // Bilinear at continuous pixel coordinates; outside clamps
        // to the edge pixel.
        const double fx = std::max(0.0, std::min(w - 1.0, x - 0.5));
        const double fy = std::max(0.0, std::min(h - 1.0, y - 0.5));
        const int x0 = static_cast<int>(std::floor(fx));
        const int y0 = static_cast<int>(std::floor(fy));
        const int x1 = std::min(w - 1, x0 + 1);
        const int y1 = std::min(h - 1, y0 + 1);
        const double tx = fx - x0, ty = fy - y0;
        const size_t base00 = (static_cast<size_t>(y0) * w + x0) * 3;
        const size_t base10 = (static_cast<size_t>(y0) * w + x1) * 3;
        const size_t base01 = (static_cast<size_t>(y1) * w + x0) * 3;
        const size_t base11 = (static_cast<size_t>(y1) * w + x1) * 3;
        const float a = px[base00 + channel];
        const float b = px[base10 + channel];
        const float c = px[base01 + channel];
        const float d = px[base11 + channel];
        return static_cast<float>((a * (1 - tx) + b * tx) * (1 - ty) +
                                  (c * (1 - tx) + d * tx) * ty);
    }
};

ColorFrame to_color(const Preview& img) {
    ColorFrame g;
    g.w = img.w;
    g.h = img.h;
    g.px.resize(static_cast<size_t>(img.w) * img.h * 3);
    for (size_t i = 0, j = 0; i + 3 < img.rgba.size(); i += 4, j += 3) {
        g.px[j] = img.rgba[i];
        g.px[j + 1] = img.rgba[i + 1];
        g.px[j + 2] = img.rgba[i + 2];
    }
    return g;
}

struct TrackPoint {
    int frame = 0;
    double x = 0, y = 0;
    double score = 1.0;
    bool lost = false;
};

struct TrackResult {
    std::string name;
    std::vector<TrackPoint> points;
    double mean_score = 0;
    int lost_frames = 0;
};

/// Lucas-Kanade refinement: given a template sampled from the
/// previous frame at the previous refined position, solve for the
/// subpixel translation that best aligns it to this frame
/// (Gauss-Newton on image gradients, SSD objective). This is the
/// KLT step that keeps frame-to-frame tracking from walking: the
/// parabolic peak of an integer NCC grid peak-locks, LK does not.
/// Returns false when the normal equations are singular (flat
/// patch) or the solution runs away from the starting point.
bool lk_refine(const ColorFrame& prev, const ColorFrame& frame, double prev_x,
               double prev_y, double& x, double& y, int r) {
    const int side = 2 * r + 1;
    std::vector<float> templ(static_cast<size_t>(side) * side * 3);
    for (int j = -r; j <= r; ++j)
        for (int i = -r; i <= r; ++i)
            for (int c = 0; c < 3; ++c)
                templ[(static_cast<size_t>(j + r) * side + (i + r)) * 3 + c] =
                    prev.sample(prev_x + i, prev_y + j, c);
    double cx = x, cy = y;
    for (int iter = 0; iter < 30; ++iter) {
        double a00 = 0, a01 = 0, a11 = 0, b0 = 0, b1 = 0;
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i) {
                const double px = cx + i, py = cy + j;
                for (int c = 0; c < 3; ++c) {
                    const double v = frame.sample(px, py, c);
                    const double gx = frame.sample(px + 0.5, py, c) -
                                      frame.sample(px - 0.5, py, c);
                    const double gy = frame.sample(px, py + 0.5, c) -
                                      frame.sample(px, py - 0.5, c);
                    const double diff =
                        templ[(static_cast<size_t>(j + r) * side + (i + r)) *
                                  3 +
                              c] -
                        v;
                    a00 += gx * gx;
                    a01 += gx * gy;
                    a11 += gy * gy;
                    b0 += gx * diff;
                    b1 += gy * diff;
                }
            }
        const double lambda = 0.001 * (a00 + a11) + 1e-9;
        a00 += lambda;
        a11 += lambda;
        const double det = a00 * a11 - a01 * a01;
        if (std::fabs(det) < 1e-9) return false;
        double dx = (a11 * b0 - a01 * b1) / det;
        double dy = (a00 * b1 - a01 * b0) / det;
        const double step = std::hypot(dx, dy);
        if (step > 2.0) {
            dx *= 2.0 / step;
            dy *= 2.0 / step;
        }
        cx += dx;
        cy += dy;
        if (std::fabs(cx - x) > 4 || std::fabs(cy - y) > 4) return false;
        if (std::fabs(dx) < 1e-7 && std::fabs(dy) < 1e-7) break;
    }
    x = cx;
    y = cy;
    return true;
}

/// Colour NCC template tracker (zero-mean template per channel,
/// one correlation over the concatenated RGB patch). Candidates
/// keep the seed's fractional offset, so every patch in a frame is
/// sampled with the same
/// bilinear weights: the frame is pre-shifted once per seed
/// (S[m] = sample(m + frac)) and candidate patches become integer
/// reads, with integral images giving patch mean/variance in O(1).
/// The template is re-extracted from each tracked frame by default
/// (frame-to-frame appearance change is small; a fixed first-frame
/// template cannot follow a swinging camera), and `update_template`
/// false keeps the first-frame template for comparison. Either
/// way track_validate measures the resulting drift against ground
/// truth, so the choice is evidence, not assertion. Integer search
/// around a constant-velocity prediction, parabolic subpixel peak,
/// lost flag under a named score, widening recovery search after a
/// lost frame.
bool track_one(const std::vector<ColorFrame>& frames,
               const std::vector<int>& frame_numbers, const std::string& name,
               double seed_x, double seed_y, int template_radius,
               int search_radius, double min_score, bool update_template,
               TrackResult& out, std::string& err) {
    out.name = name;
    const int r = template_radius;
    const int side = 2 * r + 1;
    const double frac_x = seed_x - std::floor(seed_x);
    const double frac_y = seed_y - std::floor(seed_y);

    // Pre-shifted frame + integral images for one footage frame.
    struct Shifted {
        int w = 0, h = 0;
        std::vector<float> px;     // w*h*3, RGB interleaved
        std::vector<double> sum;   // (w+1)*(h+1)*3 integral image
        std::vector<double> sumsq; // (w+1)*(h+1)*3 integral image
        double rect(const std::vector<double>& ii, int channel, int x0,
                    int y0, int x1, int y1) const {
            const int stride = w + 1;
            auto at = [&](int x, int y) {
                return ii[(static_cast<size_t>(y) * stride + x) * 3 +
                          channel];
            };
            return at(x1, y1) - at(x0, y1) - at(x1, y0) + at(x0, y0);
        }
    };
    auto shift_frame = [&](const ColorFrame& f) {
        Shifted s;
        s.w = f.w;
        s.h = f.h;
        s.px.resize(static_cast<size_t>(f.w) * f.h * 3);
        for (int y = 0; y < f.h; ++y)
            for (int x = 0; x < f.w; ++x)
                for (int c = 0; c < 3; ++c)
                    s.px[(static_cast<size_t>(y) * f.w + x) * 3 + c] =
                        f.sample(x + frac_x, y + frac_y, c);
        s.sum.assign(static_cast<size_t>(f.w + 1) * (f.h + 1) * 3, 0.0);
        s.sumsq.assign(static_cast<size_t>(f.w + 1) * (f.h + 1) * 3, 0.0);
        for (int y = 0; y < f.h; ++y) {
            double row[3] = {0, 0, 0};
            double rowq[3] = {0, 0, 0};
            for (int x = 0; x < f.w; ++x) {
                for (int c = 0; c < 3; ++c) {
                    const double v =
                        s.px[(static_cast<size_t>(y) * f.w + x) * 3 + c];
                    row[c] += v;
                    rowq[c] += v * v;
                    const size_t dst =
                        (static_cast<size_t>(y + 1) * (f.w + 1) + x + 1) * 3 +
                        c;
                    const size_t above =
                        (static_cast<size_t>(y) * (f.w + 1) + x + 1) * 3 + c;
                    s.sum[dst] = s.sum[above] + row[c];
                    s.sumsq[dst] = s.sumsq[above] + rowq[c];
                }
            }
        }
        return s;
    };

    std::vector<float> templ;
    double tnorm = 0;
    auto extract_template = [&](const Shifted& s, int cx, int cy) {
        templ.assign(static_cast<size_t>(side) * side * 3, 0.0f);
        double mean[3] = {0, 0, 0};
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i)
                for (int c = 0; c < 3; ++c) {
                    const float v =
                        s.px[(static_cast<size_t>(cy + j) * s.w + (cx + i)) *
                                 3 +
                             c];
                    templ[(static_cast<size_t>(j + r) * side + (i + r)) * 3 +
                          c] = v;
                    mean[c] += v;
                }
        const double n = static_cast<double>(side) * side;
        for (double& m : mean) m /= n;
        double var = 0;
        for (size_t k = 0; k < templ.size(); ++k) {
            templ[k] = static_cast<float>(templ[k] - mean[k % 3]);
            var += static_cast<double>(templ[k]) * templ[k];
        }
        tnorm = std::sqrt(var);
        return var;
    };

    const int seed_ix = static_cast<int>(std::floor(seed_x));
    const int seed_iy = static_cast<int>(std::floor(seed_y));
    {
        const Shifted s0 = shift_frame(frames[0]);
        if (extract_template(s0, seed_ix, seed_iy) <
            static_cast<double>(side) * side) {
            err = "seed point '" + name +
                  "' sits on a featureless patch; move the seed onto "
                  "texture";
            return false;
        }
    }

    auto ncc_at = [&](const Shifted& s, int cx, int cy) {
        const double n = static_cast<double>(side) * side;
        double var = 0;
        for (int c = 0; c < 3; ++c) {
            const double sum = s.rect(s.sum, c, cx - r, cy - r, cx + r + 1,
                                      cy + r + 1);
            const double sumsq = s.rect(s.sumsq, c, cx - r, cy - r,
                                        cx + r + 1, cy + r + 1);
            var += sumsq - sum * sum / n;
        }
        // Flat patch: no signal. The floor matters: with a near-zero
        // variance the float-noise numerator divided by ~zero once
        // scored above 1 and flat sky won the search.
        if (var < n * 0.25) return -1.0;
        // Template is zero-mean per channel, so sum(templ * patch)
        // already equals sum(templ * (patch - mean)).
        double num = 0;
        for (int j = -r; j <= r; ++j) {
            const float* row =
                &s.px[(static_cast<size_t>(cy + j) * s.w + cx - r) * 3];
            const float* trow = &templ[static_cast<size_t>(j + r) * side * 3];
            for (int i = 0; i < side * 3; ++i) num += trow[i] * row[i];
        }
        return num / (std::sqrt(var) * tnorm);
    };

    out.points.push_back({frame_numbers[0], seed_x, seed_y, 1.0, false});
    double prev_x = seed_x, prev_y = seed_y;
    double vel_x = 0, vel_y = 0;
    int lost_streak = 0;
    double score_sum = 0;
    for (size_t fi = 1; fi < frames.size(); ++fi) {
        const Shifted s = shift_frame(frames[fi]);
        const double pred_x = prev_x + vel_x;
        const double pred_y = prev_y + vel_y;
        const int cx0 = static_cast<int>(std::llround(pred_x - frac_x));
        const int cy0 = static_cast<int>(std::llround(pred_y - frac_y));
        // Recovery: after a lost frame the search widens (x2 per
        // consecutive lost frame, capped at x4) around the last
        // known position, so one bad frame does not cascade.
        const int radius = search_radius * (1 << std::min(2, lost_streak));
        TrackPoint p;
        p.frame = frame_numbers[fi];
        if (lost_streak == 0) {
            double lx = pred_x, ly = pred_y;
            if (lk_refine(frames[fi - 1], frames[fi], prev_x, prev_y, lx,
                          ly, r) &&
                std::hypot(lx - pred_x, ly - pred_y) <= search_radius) {
                const int ix =
                    static_cast<int>(std::llround(lx - frac_x));
                const int iy =
                    static_cast<int>(std::llround(ly - frac_y));
                if (ix >= r && iy >= r && ix <= s.w - 1 - r &&
                    iy <= s.h - 1 - r) {
                    const double sc = ncc_at(s, ix, iy);
                    if (sc >= min_score) {
                        p.x = lx;
                        p.y = ly;
                        p.score = sc;
                        p.lost = false;
                        vel_x = p.x - prev_x;
                        vel_y = p.y - prev_y;
                        prev_x = p.x;
                        prev_y = p.y;
                        score_sum += sc;
                        if (update_template) extract_template(s, ix, iy);
                        out.points.push_back(p);
                        continue;
                    }
                }
            }
        }
        double best = -2;
        int best_ix = cx0, best_iy = cy0;
        std::map<std::pair<int, int>, double> scores;
        for (int dy = -radius; dy <= radius; ++dy)
            for (int dx = -radius; dx <= radius; ++dx) {
                const int cx = cx0 + dx, cy = cy0 + dy;
                if (cx < r || cy < r || cx > s.w - 1 - r ||
                    cy > s.h - 1 - r)
                    continue;
                const double sc = ncc_at(s, cx, cy);
                scores[{cx, cy}] = sc;
                if (sc > best) {
                    best = sc;
                    best_ix = cx;
                    best_iy = cy;
                }
            }
        if (best < min_score) {
            p.x = prev_x;
            p.y = prev_y;
            p.score = best;
            p.lost = true;
            ++out.lost_frames;
            ++lost_streak;
            vel_x = vel_y = 0;
        } else {
            auto at = [&](int ix, int iy) {
                auto it = scores.find({ix, iy});
                return it == scores.end() ? best : it->second;
            };
            auto parabola = [](double lm, double c, double rp) {
                const double den = lm - 2 * c + rp;
                if (std::fabs(den) < 1e-12) return 0.0;
                return std::max(-1.0, std::min(1.0, 0.5 * (lm - rp) / den));
            };
            p.x = best_ix + frac_x +
                  parabola(at(best_ix - 1, best_iy), best,
                           at(best_ix + 1, best_iy));
            p.y = best_iy + frac_y +
                  parabola(at(best_ix, best_iy - 1), best,
                           at(best_ix, best_iy + 1));
            // KLT refinement against the previous frame's patch at
            // the previous refined position.
            double lx = p.x, ly = p.y;
            if (lk_refine(frames[fi - 1], frames[fi], prev_x, prev_y, lx,
                          ly, r)) {
                p.x = lx;
                p.y = ly;
            }
            p.score = best;
            p.lost = false;
            lost_streak = 0;
            vel_x = p.x - prev_x;
            vel_y = p.y - prev_y;
            prev_x = p.x;
            prev_y = p.y;
            score_sum += best;
            if (update_template) extract_template(s, best_ix, best_iy);
        }
        out.points.push_back(p);
    }
    const int tracked =
        static_cast<int>(frames.size()) - 1 - out.lost_frames;
    out.mean_score = tracked > 0 ? score_sum / tracked : 0.0;
    return true;
}

/// Project a world point with the software renderer's exact math:
/// view = camera_view(eye, [pitch, yaw, roll]), clip =
/// perspective(fov, aspect, 0.05, 200) * view * p, pixel =
/// ((ndc.x/2 + 0.5) * w, (1 - (ndc.y/2 + 0.5)) * h). Returns false
/// when the point is behind the camera.
bool project_point(Vec3 eye, double pitch_deg, double yaw_deg, double fov_deg,
                   int w, int h, Vec3 p, double& px, double& py,
                   double roll_deg = 0.0) {
    const Mat4 view = camera_view(
        eye, {static_cast<float>(pitch_deg), static_cast<float>(yaw_deg),
              static_cast<float>(roll_deg)});
    const Mat4 proj = perspective(static_cast<float>(fov_deg),
                                  static_cast<float>(w) / h, 0.05f, 200.0f);
    auto apply = [](const Mat4& m, Vec4 v) {
        return Vec4{m.at(0, 0) * v.x + m.at(0, 1) * v.y + m.at(0, 2) * v.z +
                        m.at(0, 3) * v.w,
                    m.at(1, 0) * v.x + m.at(1, 1) * v.y + m.at(1, 2) * v.z +
                        m.at(1, 3) * v.w,
                    m.at(2, 0) * v.x + m.at(2, 1) * v.y + m.at(2, 2) * v.z +
                        m.at(2, 3) * v.w,
                    m.at(3, 0) * v.x + m.at(3, 1) * v.y + m.at(3, 2) * v.z +
                        m.at(3, 3) * v.w};
    };
    const Vec4 c = apply(proj, apply(view, {p.x, p.y, p.z, 1.0f}));
    if (c.w <= 1e-9f) return false;
    px = (c.x / c.w * 0.5 + 0.5) * w;
    py = (1.0 - (c.y / c.w * 0.5 + 0.5)) * h;
    return true;
}

struct Pose {
    Vec3 eye{0, 0, 5};
    double pitch = 0;  // degrees
    double yaw = 0;    // degrees
    double roll = 0;   // degrees, rotation_deg.z convention
};

/// Levenberg-Marquardt PnP over [eye xyz, pitch, yaw, roll]
/// (v4.5 slice 5: roll is represented in the renderer, so it is
/// observable and solved). Numeric central-difference Jacobian;
/// 6x6 normal equations by Gaussian elimination.
bool solve_pose(const std::vector<Vec3>& points3d,
                const std::vector<std::pair<double, double>>& observed,
                double fov_deg, int w, int h, Pose& pose, double& rms_px,
                int& iterations) {
    const size_t n = points3d.size();
    auto residuals = [&](const Pose& q, std::vector<double>& res) {
        res.assign(2 * n, 0.0);
        for (size_t i = 0; i < n; ++i) {
            double px = 0, py = 0;
            if (project_point(q.eye, q.pitch, q.yaw, fov_deg, w, h,
                              points3d[i], px, py, q.roll)) {
                res[2 * i] = px - observed[i].first;
                res[2 * i + 1] = py - observed[i].second;
            } else {
                // Behind the camera: large constant residual pushes
                // the solve back toward visibility via the Jacobian
                // of neighbouring parameters.
                res[2 * i] = 1000.0;
                res[2 * i + 1] = 1000.0;
            }
        }
    };
    auto cost = [&](const std::vector<double>& res) {
        double s = 0;
        for (double v : res) s += v * v;
        return s;
    };
    std::vector<double> res;
    residuals(pose, res);
    double cur = cost(res);
    double lambda = 1e-3;
    iterations = 0;
    constexpr int P = 6;
    // Steps must clear float quantization of the eye/projection
    // (eps ~2.4e-7 at eye 4) or the Jacobian columns are noise
    // and LM stalls with centimetres of eye error left.
    const double step[P] = {1e-4, 1e-4, 1e-4, 1e-4, 1e-4, 1e-4};
    for (int iter = 0; iter < 100; ++iter) {
        iterations = iter + 1;
        // Jacobian (2n x P), central differences.
        std::vector<std::array<double, P>> jac(2 * n);
        for (int k = 0; k < P; ++k) {
            Pose qp = pose, qm = pose;
            auto bump = [](Pose& q, int k, double d) {
                if (k == 0) q.eye.x = static_cast<float>(q.eye.x + d);
                if (k == 1) q.eye.y = static_cast<float>(q.eye.y + d);
                if (k == 2) q.eye.z = static_cast<float>(q.eye.z + d);
                if (k == 3) q.pitch += d;
                if (k == 4) q.yaw += d;
                if (k == 5) q.roll += d;
            };
            bump(qp, k, step[k]);
            bump(qm, k, -step[k]);
            std::vector<double> rp, rm;
            residuals(qp, rp);
            residuals(qm, rm);
            for (size_t i = 0; i < 2 * n; ++i)
                jac[i][k] = (rp[i] - rm[i]) / (2 * step[k]);
        }
        // Normal equations (J^T J + lambda diag) d = -J^T r.
        double a[P][P + 1] = {};
        for (size_t i = 0; i < 2 * n; ++i)
            for (int k = 0; k < P; ++k) {
                for (int m = 0; m < P; ++m) a[k][m] += jac[i][k] * jac[i][m];
                a[k][P] -= jac[i][k] * res[i];
            }
        for (int k = 0; k < P; ++k) a[k][k] += lambda * (a[k][k] + 1e-12);
        // Gaussian elimination with partial pivoting.
        bool singular = false;
        for (int col = 0; col < P && !singular; ++col) {
            int piv = col;
            for (int row = col + 1; row < P; ++row)
                if (std::fabs(a[row][col]) > std::fabs(a[piv][col]))
                    piv = row;
            if (std::fabs(a[piv][col]) < 1e-18) {
                singular = true;
                break;
            }
            if (piv != col)
                for (int m = col; m < P + 1; ++m) std::swap(a[piv][m], a[col][m]);
            for (int row = col + 1; row < P; ++row) {
                const double f = a[row][col] / a[col][col];
                for (int m = col; m < P + 1; ++m) a[row][m] -= f * a[col][m];
            }
        }
        if (singular) break;
        double d[P] = {};
        for (int row = P - 1; row >= 0; --row) {
            double s = a[row][P];
            for (int m = row + 1; m < P; ++m) s -= a[row][m] * d[m];
            d[row] = s / a[row][row];
        }
        Pose next = pose;
        next.eye.x = static_cast<float>(next.eye.x + d[0]);
        next.eye.y = static_cast<float>(next.eye.y + d[1]);
        next.eye.z = static_cast<float>(next.eye.z + d[2]);
        next.pitch += d[3];
        next.yaw += d[4];
        next.roll += d[5];
        std::vector<double> res_next;
        residuals(next, res_next);
        const double next_cost = cost(res_next);
        if (next_cost < cur) {
            const double improvement = cur - next_cost;
            pose = next;
            res = res_next;
            cur = next_cost;
            lambda = std::max(1e-12, lambda * 0.3);
            if (improvement < 1e-14) break;
        } else {
            lambda *= 10.0;
            if (lambda > 1e12) break;
        }
    }
    rms_px = std::sqrt(cur / static_cast<double>(2 * n));
    return std::isfinite(rms_px);
}

/// Load footage frames for track_points: rendered scene frames or
/// PNG files. Fills frames + their frame numbers.
bool load_footage(const Scene& scene, const json& op,
                  std::vector<ColorFrame>& frames,
                  std::vector<int>& frame_numbers, int& width, int& height,
                  std::string& err) {
    std::string source;
    if (!str_field(op, "source", "scene", source, err)) return false;
    if (source == "files") {
        if (!op.contains("files") || !op["files"].is_array() ||
            op["files"].empty()) {
            err = "'files' must be a non-empty array of PNG paths";
            return false;
        }
        int idx = 0;
        for (const json& jf : op["files"]) {
            if (!jf.is_string()) {
                err = "'files' entries must be path strings";
                return false;
            }
            std::vector<uint8_t> bytes;
            if (!read_file(jf.get<std::string>(), bytes, err)) return false;
            int w = 0, h = 0;
            std::vector<uint8_t> rgba;
            if (!decode_png_rgba(bytes, w, h, rgba, err)) {
                err = jf.get<std::string>() + ": " + err;
                return false;
            }
            if (idx == 0) {
                width = w;
                height = h;
            } else if (w != width || h != height) {
                err = "all footage frames must share one size; " +
                      jf.get<std::string>() + " is " + std::to_string(w) +
                      "x" + std::to_string(h);
                return false;
            }
            Preview img;
            img.w = w;
            img.h = h;
            img.rgba = std::move(rgba);
            frames.push_back(to_color(img));
            frame_numbers.push_back(idx + 1);
            ++idx;
        }
        return true;
    }
    if (source != "scene") {
        err = "'source' must be \"scene\" or \"files\"";
        return false;
    }
    int frame_start = 1, frame_end = 24, frame_step = 1;
    std::string camera;
    const SeqConfig cfg = parse_config(scene.seq);
    width = cfg.width;
    height = cfg.height;
    if (!int_field(op, "frame_start", 1, frame_start, err) ||
        !int_field(op, "frame_end", 24, frame_end, err) ||
        !int_field(op, "frame_step", 1, frame_step, err) ||
        !int_field(op, "width", width, width, err) ||
        !int_field(op, "height", height, height, err) ||
        !str_field(op, "camera", "", camera, err))
        return false;
    if (frame_step < 1 || frame_end < frame_start) {
        err = "need frame_end >= frame_start and frame_step >= 1";
        return false;
    }
    if ((frame_end - frame_start) / frame_step + 1 > 600) {
        err = "footage cap is 600 frames per call";
        return false;
    }
    if (width < 16 || width > 1920 || height < 16 || height > 1080) {
        err = "frame size must be within 16x16..1920x1080";
        return false;
    }
    Scene work = scene;
    for (int f = frame_start; f <= frame_end; f += frame_step) {
        apply_frame(work, f);
        Preview img;
        if (!render_through(work, camera, width, height, img, err))
            return false;
        frames.push_back(to_color(img));
        frame_numbers.push_back(f);
    }
    return true;
}

json track_result_json(const TrackResult& t) {
    json pts = json::array();
    for (const TrackPoint& p : t.points)
        pts.push_back({{"frame", p.frame},
                       {"x", p.x},
                       {"y", p.y},
                       {"score", p.score},
                       {"lost", p.lost}});
    return {{"name", t.name},
            {"points", pts},
            {"mean_score", t.mean_score},
            {"lost_frames", t.lost_frames}};
}

}  // namespace

SeqResult track_points_op(Scene& scene, const json& op) {
    if (!op.contains("seeds") || !op["seeds"].is_array() ||
        op["seeds"].empty())
        return fail("track_points needs 'seeds': [{name, x, y}, ...] in "
                    "first-frame pixel coordinates");
    int template_radius = 5, search_radius = 24;
    double min_score = 0.7;
    bool update_template = true;
    std::string store, err;
    if (!int_field(op, "template_radius", 5, template_radius, err) ||
        !int_field(op, "search_radius", 24, search_radius, err) ||
        !num_field(op, "min_score", 0.7, min_score, err) ||
        !bool_field(op, "update_template", true, update_template, err) ||
        !str_field(op, "store", "", store, err))
        return fail("track_points: " + err);
    if (template_radius < 2 || template_radius > 64)
        return fail("track_points: 'template_radius' must be in [2, 64]");
    if (search_radius < 1 || search_radius > 256)
        return fail("track_points: 'search_radius' must be in [1, 256]");
    if (min_score < -1 || min_score > 1)
        return fail("track_points: 'min_score' must be in [-1, 1]");

    std::vector<ColorFrame> frames;
    std::vector<int> frame_numbers;
    int width = 0, height = 0;
    if (!load_footage(scene, op, frames, frame_numbers, width, height, err))
        return fail("track_points: " + err);
    if (frames.size() < 2)
        return fail("track_points: footage needs at least 2 frames");

    json tracks = json::array();
    for (const json& js : op["seeds"]) {
        std::string name;
        double x = 0, y = 0;
        if (!js.is_object() || !str_field(js, "name", "", name, err) ||
            !num_field(js, "x", 0, x, err) || !num_field(js, "y", 0, y, err))
            return fail("track_points: " + err);
        if (name.empty())
            return fail("track_points: every seed needs a 'name'");
        if (x < template_radius || y < template_radius ||
            x > width - template_radius || y > height - template_radius)
            return fail("track_points: seed '" + name +
                        "' is too close to the frame edge for a " +
                        std::to_string(2 * template_radius + 1) +
                        "px template");
        TrackResult t;
        if (!track_one(frames, frame_numbers, name, x, y, template_radius,
                       search_radius, min_score, update_template, t, err))
            return fail("track_points: " + err);
        tracks.push_back(track_result_json(t));
    }

    json data = {{"width", width},
                 {"height", height},
                 {"frames", static_cast<int>(frames.size())},
                 {"frame_numbers", frame_numbers},
                 {"template_radius", template_radius},
                 {"search_radius", search_radius},
                 {"min_score", min_score},
                 {"method", "normalised cross-correlation, parabolic "
                             "subpixel peak"},
                 {"update_template", update_template},
                 {"tracks", tracks}};
    if (!store.empty()) {
        if (!scene.seq.tracks.is_object())
            scene.seq.tracks = json::object();
        scene.seq.tracks[store] = data;
        data["stored"] = store;
    }
    return ok("tracked " + std::to_string(tracks.size()) + " points over " +
                  std::to_string(frames.size()) + " frames",
              std::move(data));
}

namespace {

/// Observations for track_camera, normalised to per-frame lists of
/// (name, x, y) with lost points excluded and counted.
struct Observation {
    int frame = 0;
    std::vector<std::pair<std::string, std::pair<double, double>>> points;
};

bool parse_observations(const Scene& scene, const json& op,
                        std::vector<Observation>& out, int& lost_excluded,
                        std::string& err) {
    lost_excluded = 0;
    std::string track_name;
    if (!str_field(op, "track", "", track_name, err)) return false;
    json tracks;
    if (!track_name.empty()) {
        if (!scene.seq.tracks.is_object() ||
            !scene.seq.tracks.contains(track_name)) {
            err = "no stored track record named '" + track_name +
                  "'; run track_points with 'store' first";
            return false;
        }
        tracks = scene.seq.tracks[track_name].value("tracks", json::array());
    } else if (op.contains("tracks") && op["tracks"].is_array()) {
        tracks = op["tracks"];
    } else {
        err = "needs 'track' (a stored track_points record) or inline "
              "'tracks'";
        return false;
    }
    std::map<int, Observation> by_frame;
    for (const json& jt : tracks) {
        if (!jt.is_object() || !jt.contains("name") ||
            !jt["name"].is_string() || !jt.contains("points") ||
            !jt["points"].is_array()) {
            err = "each track needs 'name' and 'points'";
            return false;
        }
        const std::string name = jt["name"].get<std::string>();
        for (const json& jp : jt["points"]) {
            if (!jp.is_object() || !jp.contains("frame") ||
                !jp["frame"].is_number() || !jp.contains("x") ||
                !jp["x"].is_number() || !jp.contains("y") ||
                !jp["y"].is_number()) {
                err = "track points need numeric frame/x/y";
                return false;
            }
            if (jp.value("lost", false)) {
                ++lost_excluded;
                continue;
            }
            const int frame = jp["frame"].get<int>();
            Observation& o = by_frame[frame];
            o.frame = frame;
            o.points.push_back(
                {name, {jp["x"].get<double>(), jp["y"].get<double>()}});
        }
    }
    for (auto& kv : by_frame) out.push_back(std::move(kv.second));
    return true;
}

}  // namespace

SeqResult track_camera_op(Scene& scene, const json& op) {
    std::string err;
    if (!op.contains("points3d") || !op["points3d"].is_object() ||
        op["points3d"].empty())
        return fail("track_camera needs 'points3d': {name: [x, y, z], ...} "
                    "for the tracked points");
    std::map<std::string, Vec3> points3d;
    for (auto it = op["points3d"].begin(); it != op["points3d"].end(); ++it) {
        Vec3 p;
        json wrap = {{"p", it.value()}};
        if (!vec3_field(wrap, "p", {0, 0, 0}, p, err))
            return fail("track_camera: points3d['" + it.key() + "'] " + err);
        points3d[it.key()] = p;
    }
    const SeqConfig cfg = parse_config(scene.seq);
    int width = cfg.width, height = cfg.height;
    double fov = 50.0;
    Vec3 init_eye{0, 0, 5}, init_target{0, 0, 0};
    double init_roll = 0.0;
    std::string bake_clip, bake_camera;
    if (!int_field(op, "width", width, width, err) ||
        !int_field(op, "height", height, height, err) ||
        !num_field(op, "fov_deg", 50.0, fov, err) ||
        !num_field(op, "init_roll_deg", 0.0, init_roll, err) ||
        !vec3_field(op, "init_eye", init_eye, init_eye, err) ||
        !vec3_field(op, "init_target", init_target, init_target, err) ||
        !str_field(op, "bake_clip", "", bake_clip, err) ||
        !str_field(op, "bake_camera", "TrackedCam", bake_camera, err))
        return fail("track_camera: " + err);
    if (!op.contains("init_eye"))
        return fail("track_camera needs 'init_eye' (and usually "
                    "'init_target'): PnP is a local solve and will not "
                    "guess where the camera started");
    if (fov <= 1 || fov >= 179)
        return fail("track_camera: 'fov_deg' must be in (1, 179)");

    std::vector<Observation> observations;
    int lost_excluded = 0;
    if (!parse_observations(scene, op, observations, lost_excluded, err))
        return fail("track_camera: " + err);
    if (observations.empty())
        return fail("track_camera: no usable observations");

    Pose pose;
    pose.eye = init_eye;
    const Vec3 rot =
        camera_euler_from_forward(normalize(init_target - init_eye));
    pose.pitch = rot.x;
    pose.yaw = rot.y;
    pose.roll = init_roll;

    json poses = json::array();
    double rms_sum = 0, rms_max = 0;
    int solved = 0;
    std::vector<std::pair<int, Pose>> solved_poses;
    for (const Observation& o : observations) {
        std::vector<Vec3> p3;
        std::vector<std::pair<double, double>> p2;
        for (const auto& np : o.points) {
            auto it = points3d.find(np.first);
            if (it == points3d.end()) continue;
            p3.push_back(it->second);
            p2.push_back(np.second);
        }
        if (p3.size() < 4) {
            poses.push_back({{"frame", o.frame},
                             {"solved", false},
                             {"reason", "only " + std::to_string(p3.size()) +
                                            " points with known 3D "
                                            "positions; PnP needs >= 4"}});
            continue;
        }
        double rms = 0;
        int iterations = 0;
        if (!solve_pose(p3, p2, fov, width, height, pose, rms, iterations)) {
            poses.push_back({{"frame", o.frame},
                             {"solved", false},
                             {"reason", "solve diverged"}});
            continue;
        }
        ++solved;
        rms_sum += rms;
        rms_max = std::max(rms_max, rms);
        solved_poses.push_back({o.frame, pose});
        const Vec3 fwd = camera_forward({static_cast<float>(pose.pitch),
                                         static_cast<float>(pose.yaw), 0});
        poses.push_back({{"frame", o.frame},
                         {"solved", true},
                         {"eye", vec3_json(pose.eye)},
                         {"pitch_deg", pose.pitch},
                         {"yaw_deg", pose.yaw},
                         {"roll_deg", pose.roll},
                         {"forward", vec3_json(fwd)},
                         {"points", static_cast<int>(p3.size())},
                         {"rms_px", rms},
                         {"iterations", iterations}});
    }
    if (solved == 0)
        return fail("track_camera: no frame could be solved (see per-frame "
                    "reasons in a report run)");

    json data = {{"width", width},
                 {"height", height},
                 {"fov_deg", fov},
                 {"frames_solved", solved},
                 {"frames_total", static_cast<int>(observations.size())},
                 {"lost_observations_excluded", lost_excluded},
                 {"mean_rms_px", rms_sum / solved},
                 {"max_rms_px", rms_max},
                 {"roll", "solved per frame as roll_deg (rotation_deg.z "
                           "convention: positive tips the camera top "
                           "toward screen-right)"},
                 {"poses", poses}};

    if (!bake_clip.empty()) {
        int cam = scene.find_node(bake_camera);
        if (cam < 0) {
            Node n;
            n.type = NodeType::Camera;
            n.name = bake_camera;
            n.fov_deg = static_cast<float>(fov);
            cam = scene.add_node(n);
        }
        const std::string cam_name =
            scene.nodes[static_cast<size_t>(cam)].name;
        scene.nodes[static_cast<size_t>(cam)].fov_deg =
            static_cast<float>(fov);
        Clip clip;
        clip.name = bake_clip;
        clip.fps = static_cast<float>(cfg.fps);
        Track loc, rot_track;
        loc.node = cam_name;
        loc.channel = Channel::Location;
        rot_track.node = cam_name;
        rot_track.channel = Channel::Rotation;
        for (const auto& fp : solved_poses) {
            Keyframe lk, rk;
            lk.frame = fp.first;
            lk.value = fp.second.eye;
            rk.frame = fp.first;
            rk.value = {static_cast<float>(fp.second.pitch),
                        static_cast<float>(fp.second.yaw),
                        static_cast<float>(fp.second.roll)};
            loc.keys.push_back(lk);
            rot_track.keys.push_back(rk);
        }
        clip.tracks.push_back(std::move(loc));
        clip.tracks.push_back(std::move(rot_track));
        clip.sort_keys();
        const int existing = scene.find_clip(bake_clip);
        if (existing >= 0)
            scene.clips[static_cast<size_t>(existing)] = std::move(clip);
        else
            scene.clips.push_back(std::move(clip));
        data["baked_clip"] = bake_clip;
        data["baked_camera"] = cam_name;
    }
    return ok("camera solved on " + std::to_string(solved) + " frames, mean "
              "reprojection RMS " +
                  std::to_string(rms_sum / solved) + " px",
              std::move(data));
}

SeqResult track_validate_op(const Scene& scene, const json& op) {
    std::string err;
    Vec3 eye_start{4, 2, 6}, eye_end{-4, 2, 6};
    Vec3 target{0, 0.5f, 0};
    int frames = 24, width = 320, height = 180;
    int template_radius = 5, search_radius = 24;
    double fov = 50.0, min_score = 0.7;
    double roll_start = 0.0, roll_end = 0.0;
    bool update_template = true;
    Vec3 init_offset{0.3f, -0.2f, 0.25f};
    if (!vec3_field(op, "eye_start", eye_start, eye_start, err) ||
        !vec3_field(op, "eye_end", eye_end, eye_end, err) ||
        !vec3_field(op, "target", target, target, err) ||
        !vec3_field(op, "init_offset", init_offset, init_offset, err) ||
        !int_field(op, "frames", 24, frames, err) ||
        !int_field(op, "width", 320, width, err) ||
        !int_field(op, "height", 180, height, err) ||
        !int_field(op, "template_radius", 5, template_radius, err) ||
        !int_field(op, "search_radius", 24, search_radius, err) ||
        !num_field(op, "fov_deg", 50.0, fov, err) ||
        !num_field(op, "min_score", 0.7, min_score, err) ||
        !num_field(op, "roll_start_deg", 0.0, roll_start, err) ||
        !num_field(op, "roll_end_deg", roll_start, roll_end, err) ||
        !bool_field(op, "update_template", true, update_template, err))
        return fail("track_validate: " + err);
    if (!op.contains("points3d") || !op["points3d"].is_array() ||
        op["points3d"].empty())
        return fail("track_validate needs 'points3d': [{name, point}, ...] "
                    "on visible geometry");
    if (frames < 2 || frames > 600)
        return fail("track_validate: 'frames' must be in [2, 600]");
    struct NamedPoint {
        std::string name;
        Vec3 p;
    };
    std::vector<NamedPoint> points;
    for (const json& jp : op["points3d"]) {
        NamedPoint np;
        if (!jp.is_object() || !str_field(jp, "name", "", np.name, err) ||
            !vec3_field(jp, "point", {0, 0, 0}, np.p, err))
            return fail("track_validate: " + err);
        if (np.name.empty())
            return fail("track_validate: every point needs a 'name'");
        points.push_back(np);
    }

    // Render synthetic footage along the known path and project the
    // known points with the renderer's own math for ground truth.
    Scene work = scene;
    std::vector<ColorFrame> footage;
    std::vector<int> frame_numbers;
    std::vector<Pose> truth_poses;
    std::vector<std::vector<std::pair<double, double>>> truth(points.size());
    std::vector<std::vector<bool>> visible(points.size());
    for (int i = 0; i < frames; ++i) {
        const double t = frames == 1 ? 0.0 : double(i) / (frames - 1);
        const Vec3 eye = eye_start * static_cast<float>(1 - t) +
                         eye_end * static_cast<float>(t);
        const double roll = roll_start + (roll_end - roll_start) * t;
        set_scratch_camera(work, eye, target, static_cast<float>(fov),
                           static_cast<float>(roll));
        Preview img = render_preview(work, width, height, 1);
        footage.push_back(to_color(img));
        frame_numbers.push_back(i + 1);
        const Vec3 rot = camera_euler_from_forward(normalize(target - eye));
        truth_poses.push_back({eye, rot.x, rot.y, roll});
        for (size_t k = 0; k < points.size(); ++k) {
            double px = 0, py = 0;
            const bool vis = project_point(eye, rot.x, rot.y, fov, width,
                                           height, points[k].p, px, py,
                                           roll) &&
                             px >= template_radius &&
                             px <= width - template_radius &&
                             py >= template_radius &&
                             py <= height - template_radius;
            truth[k].push_back({px, py});
            visible[k].push_back(vis);
        }
    }
    for (size_t k = 0; k < points.size(); ++k)
        if (!visible[k][0])
            return fail("track_validate: point '" + points[k].name +
                        "' does not project inside frame 1 with template "
                        "margin; move the point or the camera path");

    json per_point = json::array();
    double drift_sum = 0, drift_max = 0;
    int drift_n = 0, total_lost = 0;
    std::vector<TrackResult> tracked;
    for (size_t k = 0; k < points.size(); ++k) {
        TrackResult t;
        if (!track_one(footage, frame_numbers, points[k].name, truth[k][0].first,
                       truth[k][0].second, template_radius, search_radius,
                       min_score, update_template, t, err))
            return fail("track_validate: " + err);
        double sum = 0, mx = 0;
        int n = 0;
        for (size_t i = 0; i < t.points.size(); ++i) {
            if (t.points[i].lost || !visible[k][i]) continue;
            const double dx = t.points[i].x - truth[k][i].first;
            const double dy = t.points[i].y - truth[k][i].second;
            const double d = std::sqrt(dx * dx + dy * dy);
            sum += d;
            mx = std::max(mx, d);
            ++n;
        }
        drift_sum += sum;
        drift_max = std::max(drift_max, mx);
        drift_n += n;
        total_lost += t.lost_frames;
        per_point.push_back({{"name", points[k].name},
                             {"mean_drift_px", n ? sum / n : 0.0},
                             {"max_drift_px", mx},
                             {"measured_frames", n},
                             {"lost_frames", t.lost_frames},
                             {"mean_score", t.mean_score}});
        tracked.push_back(std::move(t));
    }

    // Solve the camera from the tracked points, then again from the
    // ground-truth projections (the solver-only error floor).
    auto solve_all = [&](bool from_truth, double& mean_eye_err,
                         double& max_eye_err, double& mean_ang_err,
                         double& mean_rms, double& mean_roll_err) {
        Pose pose = truth_poses[0];
        pose.eye = pose.eye + init_offset;
        pose.pitch += 3.0;
        pose.yaw -= 3.0;
        pose.roll -= 3.0;
        double eye_sum = 0, ang_sum = 0, rms_sum = 0, roll_sum = 0;
        max_eye_err = 0;
        int n = 0;
        for (int i = 0; i < frames; ++i) {
            std::vector<Vec3> p3;
            std::vector<std::pair<double, double>> p2;
            for (size_t k = 0; k < points.size(); ++k) {
                if (!visible[k][static_cast<size_t>(i)]) continue;
                if (from_truth) {
                    p3.push_back(points[k].p);
                    p2.push_back(truth[k][static_cast<size_t>(i)]);
                } else if (!tracked[k].points[static_cast<size_t>(i)].lost) {
                    p3.push_back(points[k].p);
                    p2.push_back({tracked[k].points[static_cast<size_t>(i)].x,
                                  tracked[k].points[static_cast<size_t>(i)].y});
                }
            }
            if (p3.size() < 4) continue;
            double rms = 0;
            int iterations = 0;
            if (!solve_pose(p3, p2, fov, width, height, pose, rms,
                            iterations))
                continue;
            const Vec3 de = pose.eye - truth_poses[static_cast<size_t>(i)].eye;
            const double eye_err = length(de);
            const Vec3 f_solved = camera_forward(
                {static_cast<float>(pose.pitch),
                 static_cast<float>(pose.yaw), 0});
            const Vec3 f_truth = camera_forward(
                {static_cast<float>(truth_poses[static_cast<size_t>(i)].pitch),
                 static_cast<float>(truth_poses[static_cast<size_t>(i)].yaw),
                 0});
            const double cosang =
                std::max(-1.0f, std::min(1.0f, dot(f_solved, f_truth)));
            const double ang_err = rad2deg(std::acos(cosang));
            eye_sum += eye_err;
            max_eye_err = std::max(max_eye_err, eye_err);
            ang_sum += ang_err;
            roll_sum += std::fabs(pose.roll -
                                  truth_poses[static_cast<size_t>(i)].roll);
            rms_sum += rms;
            ++n;
        }
        mean_eye_err = n ? eye_sum / n : 0;
        mean_ang_err = n ? ang_sum / n : 0;
        mean_rms = n ? rms_sum / n : 0;
        mean_roll_err = n ? roll_sum / n : 0;
        return n;
    };
    double m_eye = 0, x_eye = 0, m_ang = 0, m_rms = 0, m_roll = 0;
    const int solved = solve_all(false, m_eye, x_eye, m_ang, m_rms, m_roll);
    double t_eye = 0, tx_eye = 0, t_ang = 0, t_rms = 0, t_roll = 0;
    const int solved_truth =
        solve_all(true, t_eye, tx_eye, t_ang, t_rms, t_roll);

    return ok("track_validate: mean drift " +
                  std::to_string(drift_n ? drift_sum / drift_n : 0.0) +
                  " px over " + std::to_string(frames) + " synthetic frames",
              {{"frames", frames},
               {"width", width},
               {"height", height},
               {"fov_deg", fov},
               {"points", per_point},
               {"mean_drift_px", drift_n ? drift_sum / drift_n : 0.0},
               {"max_drift_px", drift_max},
               {"lost_frames", total_lost},
               {"camera_from_tracked",
                {{"frames_solved", solved},
                 {"mean_eye_error", m_eye},
                 {"max_eye_error", x_eye},
                 {"mean_forward_error_deg", m_ang},
                 {"mean_roll_error_deg", m_roll},
                 {"mean_rms_px", m_rms}}},
               {"camera_from_truth",
                {{"frames_solved", solved_truth},
                 {"mean_eye_error", t_eye},
                 {"max_eye_error", tx_eye},
                 {"mean_forward_error_deg", t_ang},
                 {"mean_roll_error_deg", t_roll},
                 {"mean_rms_px", t_rms}}},
               {"ground_truth", "known camera path + renderer projection; "
                                 "init perturbed by init_offset and 3 "
                                 "degrees"}});
}

}  // namespace kiln
