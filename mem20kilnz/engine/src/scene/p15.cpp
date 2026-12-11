#include "p15.hpp"

#include "../core/math.hpp"
#include "p8.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

constexpr double kPi = 3.14159265358979323846;

P15Result fail(const std::string& msg) {
    P15Result r;
    r.ok = false;
    r.message = msg;
    return r;
}

P15Result ok(const std::string& msg, json data) {
    P15Result r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

// Type-safe field reads (Family L lesson): nlohmann's value()
// throws on a wrong-typed field, which terminates the engine on
// hostile input; every read here checks the type and names it.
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

bool vec2_field(const json& j, const char* k, std::array<double, 2> dflt,
                std::array<double, 2>& out, std::string& err) {
    if (!j.contains(k)) {
        out = dflt;
        return true;
    }
    const json& v = j[k];
    if (!v.is_array() || v.size() != 2 || !v[0].is_number() ||
        !v[1].is_number()) {
        err = std::string("'") + k + "' must be [x, y] numbers";
        return false;
    }
    out = {v[0].get<double>(), v[1].get<double>()};
    if (!std::isfinite(out[0]) || !std::isfinite(out[1])) {
        err = std::string("'") + k + "' must be finite";
        return false;
    }
    return true;
}

bool vec3_field(const json& j, const char* k, std::array<double, 3> dflt,
                std::array<double, 3>& out, std::string& err) {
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
    out = {v[0].get<double>(), v[1].get<double>(), v[2].get<double>()};
    for (double c : out)
        if (!std::isfinite(c)) {
            err = std::string("'") + k + "' must be finite";
            return false;
        }
    return true;
}

bool points2_field(const json& j, const char* k,
                   std::vector<std::array<double, 2>>& out,
                   std::string& err) {
    out.clear();
    if (!j.contains(k)) return true;
    const json& v = j[k];
    if (!v.is_array()) {
        err = std::string("'") + k + "' must be [[x, y], ...]";
        return false;
    }
    for (const auto& p : v) {
        if (!p.is_array() || p.size() != 2 || !p[0].is_number() ||
            !p[1].is_number()) {
            err = std::string("'") + k + "' must be [[x, y], ...]";
            return false;
        }
        std::array<double, 2> q{p[0].get<double>(), p[1].get<double>()};
        if (!std::isfinite(q[0]) || !std::isfinite(q[1])) {
            err = std::string("'") + k + "' must be finite";
            return false;
        }
        out.push_back(q);
    }
    return true;
}

bool points3_field(const json& j, const char* k,
                   std::vector<std::array<double, 3>>& out,
                   std::string& err) {
    out.clear();
    if (!j.contains(k)) return true;
    const json& v = j[k];
    if (!v.is_array()) {
        err = std::string("'") + k + "' must be [[x, y, z], ...]";
        return false;
    }
    for (const auto& p : v) {
        if (!p.is_array() || p.size() != 3 || !p[0].is_number() ||
            !p[1].is_number() || !p[2].is_number()) {
            err = std::string("'") + k + "' must be [[x, y, z], ...]";
            return false;
        }
        std::array<double, 3> q{p[0].get<double>(), p[1].get<double>(),
                                p[2].get<double>()};
        for (double c : q)
            if (!std::isfinite(c)) {
                err = std::string("'") + k + "' must be finite";
                return false;
            }
        out.push_back(q);
    }
    return true;
}

json arr2(std::array<double, 2> v) { return json::array({v[0], v[1]}); }
json arr3(std::array<double, 3> v) { return json::array({v[0], v[1], v[2]}); }

double dist2(std::array<double, 2> a, std::array<double, 2> b) {
    return std::hypot(a[0] - b[0], a[1] - b[1]);
}

std::string fmt(double v, int prec = 6) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", prec, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

std::string xml_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out += c;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Draft
// ---------------------------------------------------------------------------

json* find_draft(Scene& scene, const std::string& name) {
    for (auto& d : scene.p15.drafts)
        if (d.is_object() && d.value("name", std::string()) == name)
            return &d;
    return nullptr;
}

const json* find_draft(const Scene& scene, const std::string& name) {
    for (const auto& d : scene.p15.drafts)
        if (d.is_object() && d.value("name", std::string()) == name)
            return &d;
    return nullptr;
}

/// Measured length/area of one stored draft entity. Geometry
/// entities carry length (and closed area where closed);
/// dimensions carry their measured value; annotations neither.
void entity_measure(const json& e, double& length, double& area,
                    bool& is_geometry) {
    length = 0.0;
    area = 0.0;
    is_geometry = true;
    const std::string kind = e.value("kind", std::string());
    auto pt = [](const json& v) {
        return std::array<double, 2>{v[0].get<double>(), v[1].get<double>()};
    };
    if (kind == "line") {
        length = dist2(pt(e["points"][0]), pt(e["points"][1]));
    } else if (kind == "rectangle") {
        const double w = e["size"][0].get<double>();
        const double h = e["size"][1].get<double>();
        length = 2.0 * (w + h);
        area = w * h;
    } else if (kind == "circle") {
        const double r = e["radius"].get<double>();
        length = 2.0 * kPi * r;
        area = kPi * r * r;
    } else if (kind == "arc") {
        const double r = e["radius"].get<double>();
        const double sweep =
            std::abs(e["a1"].get<double>() - e["a0"].get<double>());
        length = r * sweep * kPi / 180.0;
    } else if (kind == "polyline") {
        std::vector<std::array<double, 2>> pts;
        for (const auto& p : e["points"]) pts.push_back(pt(p));
        for (size_t i = 1; i < pts.size(); ++i)
            length += dist2(pts[i - 1], pts[i]);
        if (e.value("closed", false) && pts.size() >= 3) {
            length += dist2(pts.back(), pts.front());
            double shoe = 0.0;
            for (size_t i = 0; i < pts.size(); ++i) {
                const auto& a = pts[i];
                const auto& b = pts[(i + 1) % pts.size()];
                shoe += a[0] * b[1] - b[0] * a[1];
            }
            area = std::abs(shoe) * 0.5;
        }
    } else {
        is_geometry = false;
    }
}

/// Bounds over geometry + dimension endpoints + annotation anchors.
bool draft_bounds(const json& draft, std::array<double, 2>& mn,
                  std::array<double, 2>& mx) {
    bool any = false;
    auto eat = [&](double x, double y) {
        if (!any) {
            mn = {x, y};
            mx = {x, y};
            any = true;
        } else {
            mn[0] = std::min(mn[0], x);
            mn[1] = std::min(mn[1], y);
            mx[0] = std::max(mx[0], x);
            mx[1] = std::max(mx[1], y);
        }
    };
    for (const auto& e : draft["entities"]) {
        const std::string kind = e.value("kind", std::string());
        if (kind == "line" || kind == "polyline") {
            for (const auto& p : e["points"])
                eat(p[0].get<double>(), p[1].get<double>());
        } else if (kind == "rectangle") {
            const double x = e["corner"][0].get<double>();
            const double y = e["corner"][1].get<double>();
            eat(x, y);
            eat(x + e["size"][0].get<double>(),
                y + e["size"][1].get<double>());
        } else if (kind == "circle" || kind == "arc") {
            const double cx = e["center"][0].get<double>();
            const double cy = e["center"][1].get<double>();
            const double r = e["radius"].get<double>();
            eat(cx - r, cy - r);
            eat(cx + r, cy + r);
        } else if (kind == "dimension") {
            eat(e["from"][0].get<double>(), e["from"][1].get<double>());
            eat(e["to"][0].get<double>(), e["to"][1].get<double>());
        } else if (kind == "annotation") {
            eat(e["at"][0].get<double>(), e["at"][1].get<double>());
        }
    }
    return any;
}

}  // namespace

nlohmann::json p15_state_to_json(const P15State& s) {
    return {{"drafts", s.drafts}, {"robots", s.robots}, {"bim", s.bim}};
}

void p15_state_from_json(const nlohmann::json& j, P15State& s) {
    if (!j.is_object()) return;
    auto arr = [&](const char* k, nlohmann::json& dst) {
        if (j.contains(k) && j[k].is_array()) dst = j[k];
    };
    arr("drafts", s.drafts);
    arr("robots", s.robots);
    arr("bim", s.bim);
}

P15Result draft_create_op(Scene& scene, const nlohmann::json& op) {
    std::string err, name, plane;
    std::array<double, 3> origin{0, 0, 0};
    if (!str_field(op, "name", "", name, err) ||
        !str_field(op, "plane", "xy", plane, err) ||
        !vec3_field(op, "origin", origin, origin, err))
        return fail("draft_create: " + err);
    if (name.empty()) return fail("draft_create: 'name' is required");
    if (plane != "xy" && plane != "xz" && plane != "yz")
        return fail("draft_create: plane must be xy, xz or yz, not '" +
                    plane + "'");
    if (find_draft(scene, name))
        return fail("draft_create: draft '" + name + "' already exists");
    scene.p15.drafts.push_back({{"name", name},
                                {"plane", plane},
                                {"origin", arr3(origin)},
                                {"entities", json::array()}});
    return ok("draft_create: draft '" + name + "' on plane " + plane,
              {{"name", name}, {"plane", plane}, {"entities", 0}});
}

P15Result draft_add_op(Scene& scene, const nlohmann::json& op) {
    std::string err, draft_name, kind;
    if (!str_field(op, "draft", "", draft_name, err) ||
        !str_field(op, "kind", "", kind, err))
        return fail("draft_add: " + err);
    json* draft = find_draft(scene, draft_name);
    if (!draft) return fail("draft_add: no draft '" + draft_name + "'");

    json e = {{"kind", kind}};
    if (kind == "line" || kind == "polyline") {
        std::vector<std::array<double, 2>> pts;
        if (!points2_field(op, "points", pts, err))
            return fail("draft_add: " + err);
        if (kind == "line" && pts.size() != 2)
            return fail("draft_add: a line needs exactly 2 points");
        if (kind == "polyline" && pts.size() < 2)
            return fail("draft_add: a polyline needs at least 2 points");
        if (kind == "line" && dist2(pts[0], pts[1]) <= 0.0)
            return fail("draft_add: zero-length line refused");
        e["points"] = json::array();
        for (auto p : pts) e["points"].push_back(arr2(p));
        if (kind == "polyline") {
            bool closed = false;
            if (!bool_field(op, "closed", false, closed, err))
                return fail("draft_add: " + err);
            if (closed && pts.size() < 3)
                return fail(
                    "draft_add: a closed polyline needs at least 3 points");
            e["closed"] = closed;
        }
    } else if (kind == "rectangle") {
        std::array<double, 2> corner{0, 0}, size{0, 0};
        if (!vec2_field(op, "corner", corner, corner, err) ||
            !vec2_field(op, "size", size, size, err))
            return fail("draft_add: " + err);
        if (size[0] <= 0.0 || size[1] <= 0.0)
            return fail("draft_add: rectangle size must be positive");
        e["corner"] = arr2(corner);
        e["size"] = arr2(size);
    } else if (kind == "circle" || kind == "arc") {
        std::array<double, 2> center{0, 0};
        double radius = 0.0;
        if (!vec2_field(op, "center", center, center, err) ||
            !num_field(op, "radius", 0.0, radius, err))
            return fail("draft_add: " + err);
        if (radius <= 0.0)
            return fail("draft_add: radius must be positive");
        e["center"] = arr2(center);
        e["radius"] = radius;
        if (kind == "arc") {
            double a0 = 0.0, a1 = 90.0;
            if (!num_field(op, "a0", a0, a0, err) ||
                !num_field(op, "a1", a1, a1, err))
                return fail("draft_add: " + err);
            if (a0 == a1) return fail("draft_add: zero-sweep arc refused");
            e["a0"] = a0;
            e["a1"] = a1;
        }
    } else if (kind == "dimension") {
        std::array<double, 2> from{0, 0}, to{0, 0};
        double offset = 0.0;
        if (!vec2_field(op, "from", from, from, err) ||
            !vec2_field(op, "to", to, to, err) ||
            !num_field(op, "offset", 0.0, offset, err))
            return fail("draft_add: " + err);
        const double value = dist2(from, to);
        if (value <= 0.0)
            return fail("draft_add: dimension endpoints coincide");
        e["from"] = arr2(from);
        e["to"] = arr2(to);
        e["offset"] = offset;
        e["value"] = value;
    } else if (kind == "annotation") {
        std::array<double, 2> at{0, 0};
        std::string text;
        if (!vec2_field(op, "at", at, at, err) ||
            !str_field(op, "text", "", text, err))
            return fail("draft_add: " + err);
        if (text.empty())
            return fail("draft_add: annotation 'text' is required");
        e["at"] = arr2(at);
        e["text"] = text;
    } else {
        return fail("draft_add: unknown kind '" + kind +
                    "' (line, rectangle, circle, arc, polyline, "
                    "dimension, annotation)");
    }

    double length = 0.0, area = 0.0;
    bool is_geometry = false;
    entity_measure(e, length, area, is_geometry);
    const int index = static_cast<int>((*draft)["entities"].size());
    (*draft)["entities"].push_back(e);
    json data = {{"draft", draft_name}, {"index", index}, {"kind", kind}};
    if (is_geometry) {
        data["length"] = length;
        if (area > 0.0) data["area"] = area;
    }
    if (kind == "dimension") data["value"] = e["value"];
    return ok("draft_add: " + kind + " #" + std::to_string(index) +
                  " on draft '" + draft_name + "'",
              data);
}

P15Result draft_report_op(const Scene& scene, const nlohmann::json& op) {
    std::string err, draft_name;
    if (!str_field(op, "draft", "", draft_name, err))
        return fail("draft_report: " + err);
    const json* draft = find_draft(scene, draft_name);
    if (!draft) return fail("draft_report: no draft '" + draft_name + "'");
    double total_length = 0.0, closed_area = 0.0;
    json entities = json::array();
    for (const auto& e : (*draft)["entities"]) {
        double length = 0.0, area = 0.0;
        bool is_geometry = false;
        entity_measure(e, length, area, is_geometry);
        json row = e;
        if (is_geometry) {
            row["length"] = length;
            total_length += length;
            if (area > 0.0) {
                row["area"] = area;
                closed_area += area;
            }
        }
        entities.push_back(row);
    }
    std::array<double, 2> mn{0, 0}, mx{0, 0};
    const bool any = draft_bounds(*draft, mn, mx);
    json data = {{"name", draft_name},
                 {"plane", (*draft).value("plane", std::string("xy"))},
                 {"entity_count",
                  static_cast<int>((*draft)["entities"].size())},
                 {"total_length", total_length},
                 {"closed_area", closed_area},
                 {"entities", entities}};
    if (any) data["bounds"] = {{"min", arr2(mn)}, {"max", arr2(mx)}};
    return ok("draft_report: draft '" + draft_name + "' has " +
                  std::to_string((*draft)["entities"].size()) +
                  " entities, total length " + fmt(total_length),
              data);
}

P15Result draft_export_op(const Scene& scene, const nlohmann::json& op) {
    std::string err, draft_name, path, format;
    if (!str_field(op, "draft", "", draft_name, err) ||
        !str_field(op, "path", "", path, err) ||
        !str_field(op, "format", "svg", format, err))
        return fail("draft_export: " + err);
    const json* draft = find_draft(scene, draft_name);
    if (!draft) return fail("draft_export: no draft '" + draft_name + "'");
    if (path.empty()) return fail("draft_export: 'path' is required");
    if (format != "svg" && format != "dxf")
        return fail("draft_export: format must be svg or dxf, not '" +
                    format + "'");

    std::array<double, 2> mn{0, 0}, mx{1, 1};
    draft_bounds(*draft, mn, mx);
    std::ostringstream out;
    if (format == "svg") {
        const double pad = 0.1 * std::max({mx[0] - mn[0], mx[1] - mn[1], 1.0});
        const double vx = mn[0] - pad, vy = mn[1] - pad;
        const double vw = (mx[0] - mn[0]) + 2 * pad;
        const double vh = (mx[1] - mn[1]) + 2 * pad;
        // SVG y grows downward; draft y grows upward. The group
        // transform flips y about the viewBox centre line.
        out << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\""
            << fmt(vx) << ' ' << fmt(vy) << ' ' << fmt(vw) << ' '
            << fmt(vh) << "\">\n";
        out << "<g fill=\"none\" stroke=\"black\" stroke-width=\""
            << fmt(std::max(vw, vh) / 400.0) << "\" transform=\"translate(0 "
            << fmt(2 * vy + vh) << ") scale(1 -1)\">\n";
        for (const auto& e : (*draft)["entities"]) {
            const std::string kind = e.value("kind", std::string());
            if (kind == "line") {
                out << "<line x1=\"" << fmt(e["points"][0][0].get<double>())
                    << "\" y1=\"" << fmt(e["points"][0][1].get<double>())
                    << "\" x2=\"" << fmt(e["points"][1][0].get<double>())
                    << "\" y2=\"" << fmt(e["points"][1][1].get<double>())
                    << "\"/>\n";
            } else if (kind == "rectangle") {
                out << "<rect x=\"" << fmt(e["corner"][0].get<double>())
                    << "\" y=\"" << fmt(e["corner"][1].get<double>())
                    << "\" width=\"" << fmt(e["size"][0].get<double>())
                    << "\" height=\"" << fmt(e["size"][1].get<double>())
                    << "\"/>\n";
            } else if (kind == "circle") {
                out << "<circle cx=\"" << fmt(e["center"][0].get<double>())
                    << "\" cy=\"" << fmt(e["center"][1].get<double>())
                    << "\" r=\"" << fmt(e["radius"].get<double>())
                    << "\"/>\n";
            } else if (kind == "arc") {
                const double cx = e["center"][0].get<double>();
                const double cy = e["center"][1].get<double>();
                const double r = e["radius"].get<double>();
                const double a0 = e["a0"].get<double>() * kPi / 180.0;
                const double a1 = e["a1"].get<double>() * kPi / 180.0;
                const int large =
                    std::abs(e["a1"].get<double>() - e["a0"].get<double>()) >
                            180.0
                        ? 1
                        : 0;
                const int sweep = e["a1"].get<double>() > e["a0"].get<double>()
                                      ? 1
                                      : 0;
                out << "<path d=\"M " << fmt(cx + r * std::cos(a0)) << ' '
                    << fmt(cy + r * std::sin(a0)) << " A " << fmt(r) << ' '
                    << fmt(r) << " 0 " << large << ' ' << sweep << ' '
                    << fmt(cx + r * std::cos(a1)) << ' '
                    << fmt(cy + r * std::sin(a1)) << "\"/>\n";
            } else if (kind == "polyline") {
                out << (e.value("closed", false) ? "<polygon points=\""
                                                 : "<polyline points=\"");
                bool first = true;
                for (const auto& p : e["points"]) {
                    if (!first) out << ' ';
                    first = false;
                    out << fmt(p[0].get<double>()) << ','
                        << fmt(p[1].get<double>());
                }
                out << "\"/>\n";
            } else if (kind == "dimension") {
                const double fx = e["from"][0].get<double>();
                const double fy = e["from"][1].get<double>();
                const double tx = e["to"][0].get<double>();
                const double ty = e["to"][1].get<double>();
                const double off = e.value("offset", 0.0);
                const double dx = tx - fx, dy = ty - fy;
                const double len = std::hypot(dx, dy);
                const double nx = len > 0 ? -dy / len : 0.0;
                const double ny = len > 0 ? dx / len : 0.0;
                out << "<line x1=\"" << fmt(fx + nx * off) << "\" y1=\""
                    << fmt(fy + ny * off) << "\" x2=\"" << fmt(tx + nx * off)
                    << "\" y2=\"" << fmt(ty + ny * off) << "\"/>\n";
                out << "<text x=\"" << fmt((fx + tx) / 2 + nx * off)
                    << "\" y=\"" << fmt((fy + ty) / 2 + ny * off)
                    << "\" font-size=\"" << fmt(std::max(vw, vh) / 25.0)
                    << "\" fill=\"black\" stroke=\"none\" transform=\"translate(0 "
                    << fmt(fy + ty + 2 * ny * off) << ") scale(1 -1)\">"
                    << fmt(e["value"].get<double>()) << "</text>\n";
            } else if (kind == "annotation") {
                const double ax = e["at"][0].get<double>();
                const double ay = e["at"][1].get<double>();
                out << "<text x=\"" << fmt(ax) << "\" y=\"" << fmt(ay)
                    << "\" font-size=\"" << fmt(std::max(vw, vh) / 25.0)
                    << "\" fill=\"black\" stroke=\"none\" transform=\"translate(0 "
                    << fmt(2 * ay) << ") scale(1 -1)\">"
                    << xml_escape(e["text"].get<std::string>())
                    << "</text>\n";
            }
        }
        out << "</g>\n</svg>\n";
    } else {
        auto pair = [&out](int code, const std::string& v) {
            out << code << "\n" << v << "\n";
        };
        pair(0, "SECTION");
        pair(2, "ENTITIES");
        auto line_ent = [&](double x1, double y1, double x2, double y2) {
            pair(0, "LINE");
            pair(8, "0");
            pair(10, fmt(x1));
            pair(20, fmt(y1));
            pair(30, "0");
            pair(11, fmt(x2));
            pair(21, fmt(y2));
            pair(31, "0");
        };
        for (const auto& e : (*draft)["entities"]) {
            const std::string kind = e.value("kind", std::string());
            if (kind == "line") {
                line_ent(e["points"][0][0].get<double>(),
                         e["points"][0][1].get<double>(),
                         e["points"][1][0].get<double>(),
                         e["points"][1][1].get<double>());
            } else if (kind == "rectangle") {
                const double x = e["corner"][0].get<double>();
                const double y = e["corner"][1].get<double>();
                const double w = e["size"][0].get<double>();
                const double h = e["size"][1].get<double>();
                line_ent(x, y, x + w, y);
                line_ent(x + w, y, x + w, y + h);
                line_ent(x + w, y + h, x, y + h);
                line_ent(x, y + h, x, y);
            } else if (kind == "circle" || kind == "arc") {
                pair(0, kind == "circle" ? "CIRCLE" : "ARC");
                pair(8, "0");
                pair(10, fmt(e["center"][0].get<double>()));
                pair(20, fmt(e["center"][1].get<double>()));
                pair(30, "0");
                pair(40, fmt(e["radius"].get<double>()));
                if (kind == "arc") {
                    pair(50, fmt(e["a0"].get<double>()));
                    pair(51, fmt(e["a1"].get<double>()));
                }
            } else if (kind == "polyline") {
                const auto& pts = e["points"];
                for (size_t i = 1; i < pts.size(); ++i)
                    line_ent(pts[i - 1][0].get<double>(),
                             pts[i - 1][1].get<double>(),
                             pts[i][0].get<double>(),
                             pts[i][1].get<double>());
                if (e.value("closed", false) && pts.size() >= 3)
                    line_ent(pts.back()[0].get<double>(),
                             pts.back()[1].get<double>(),
                             pts[0][0].get<double>(),
                             pts[0][1].get<double>());
            } else if (kind == "dimension") {
                line_ent(e["from"][0].get<double>(),
                         e["from"][1].get<double>(),
                         e["to"][0].get<double>(),
                         e["to"][1].get<double>());
                pair(0, "TEXT");
                pair(8, "0");
                pair(10, fmt((e["from"][0].get<double>() +
                              e["to"][0].get<double>()) /
                             2));
                pair(20, fmt((e["from"][1].get<double>() +
                              e["to"][1].get<double>()) /
                             2));
                pair(30, "0");
                pair(40, "0.1");
                pair(1, fmt(e["value"].get<double>()));
            } else if (kind == "annotation") {
                pair(0, "TEXT");
                pair(8, "0");
                pair(10, fmt(e["at"][0].get<double>()));
                pair(20, fmt(e["at"][1].get<double>()));
                pair(30, "0");
                pair(40, "0.1");
                pair(1, e["text"].get<std::string>());
            }
        }
        pair(0, "ENDSEC");
        pair(0, "EOF");
    }

    const std::string text = out.str();
    std::ofstream f(path, std::ios::binary);
    if (!f) return fail("draft_export: cannot write " + path);
    f << text;
    if (!f) return fail("draft_export: write failed for " + path);
    return ok("draft_export: draft '" + draft_name + "' written as " +
                  format + " to " + path,
              {{"path", path},
               {"format", format},
               {"bytes", static_cast<int>(text.size())},
               {"entities",
                static_cast<int>((*draft)["entities"].size())}});
}


// ---------------------------------------------------------------------------
// Path/CAM
// ---------------------------------------------------------------------------

P15Result cam_toolpath_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    std::string err, mode, shape, path;
    std::array<double, 2> center{0, 0}, size{0, 0};
    double radius = 0.0, tool = 0.0, depth = 0.0, stepdown = 0.0;
    double feed = 0.0, plunge = 0.0, spindle = 0.0, safe_z = 0.005;
    double stepover = 0.5;
    bool inside = true;
    std::vector<std::array<double, 2>> drill_points;
    if (!str_field(op, "mode", "profile", mode, err) ||
        !str_field(op, "shape", "rectangle", shape, err) ||
        !str_field(op, "path", "", path, err) ||
        !vec2_field(op, "center", center, center, err) ||
        !vec2_field(op, "size", size, size, err) ||
        !num_field(op, "radius", 0.0, radius, err) ||
        !num_field(op, "tool_diameter", 0.0, tool, err) ||
        !num_field(op, "depth", 0.0, depth, err) ||
        !num_field(op, "stepdown", 0.0, stepdown, err) ||
        !num_field(op, "feed", 0.0, feed, err) ||
        !num_field(op, "plunge_feed", 0.0, plunge, err) ||
        !num_field(op, "spindle", 0.0, spindle, err) ||
        !num_field(op, "safe_z", safe_z, safe_z, err) ||
        !num_field(op, "stepover", stepover, stepover, err) ||
        !bool_field(op, "inside", true, inside, err) ||
        !points2_field(op, "points", drill_points, err))
        return fail("cam_toolpath: " + err);
    if (mode != "profile" && mode != "pocket" && mode != "drill")
        return fail("cam_toolpath: mode must be profile, pocket or drill");
    if (mode != "drill" && shape != "rectangle" && shape != "circle")
        return fail("cam_toolpath: shape must be rectangle or circle");
    if (tool <= 0.0) return fail("cam_toolpath: tool_diameter must be > 0");
    if (depth <= 0.0) return fail("cam_toolpath: depth must be > 0");
    if (stepdown <= 0.0) stepdown = depth;
    if (feed <= 0.0) return fail("cam_toolpath: feed must be > 0 (mm/min)");
    if (plunge <= 0.0) plunge = feed * 0.5;
    if (spindle <= 0.0)
        return fail("cam_toolpath: spindle must be > 0 (rpm)");
    if (stepover <= 0.0 || stepover > 1.0)
        return fail("cam_toolpath: stepover must be in (0, 1]");
    const double tool_r = tool * 0.5;
    const int passes =
        std::max(1, static_cast<int>(std::ceil(depth / stepdown - 1e-9)));

    // Contours: each is a closed (or single-point, drill) XY loop
    // of tool-centre positions, cut once per pass.
    std::vector<std::vector<std::array<double, 2>>> contours;
    if (mode == "drill") {
        if (drill_points.empty())
            return fail("cam_toolpath: drill needs 'points'");
        for (auto p : drill_points) contours.push_back({p});
    } else if (shape == "rectangle") {
        if (size[0] <= 0.0 || size[1] <= 0.0)
            return fail("cam_toolpath: rectangle size must be positive");
        auto rect_loop = [&](double inset) {
            const double hx = size[0] * 0.5 - inset;
            const double hy = size[1] * 0.5 - inset;
            return std::vector<std::array<double, 2>>{
                {center[0] - hx, center[1] - hy},
                {center[0] + hx, center[1] - hy},
                {center[0] + hx, center[1] + hy},
                {center[0] - hx, center[1] + hy}};
        };
        if (mode == "profile") {
            const double inset = inside ? tool_r : -tool_r;
            if (inside && (size[0] <= tool || size[1] <= tool))
                return fail("cam_toolpath: tool diameter " + fmt(tool) +
                            " does not fit inside a " + fmt(size[0]) + "x" +
                            fmt(size[1]) + " profile");
            contours.push_back(rect_loop(inset));
        } else {
            if (size[0] <= tool || size[1] <= tool)
                return fail("cam_toolpath: tool diameter " + fmt(tool) +
                            " does not fit inside a " + fmt(size[0]) + "x" +
                            fmt(size[1]) + " pocket");
            // Concentric offsets from the wall inward; the last
            // loop may collapse to a centre line/point, which is
            // still cut so the middle is cleared.
            for (double inset = tool_r;; inset += tool * stepover) {
                const double hx = size[0] * 0.5 - inset;
                const double hy = size[1] * 0.5 - inset;
                if (hx < -1e-12 || hy < -1e-12) break;
                contours.push_back(rect_loop(inset));
                if (hx <= 1e-12 || hy <= 1e-12) break;
            }
        }
    } else {  // circle
        if (radius <= 0.0)
            return fail("cam_toolpath: circle radius must be positive");
        auto circle_loop = [&](double r) {
            const int seg = std::max(
                24, static_cast<int>(std::ceil(2.0 * kPi * r / (tool * 0.5))));
            std::vector<std::array<double, 2>> loop;
            for (int i = 0; i < seg; ++i) {
                const double a = 2.0 * kPi * i / seg;
                loop.push_back(
                    {center[0] + r * std::cos(a), center[1] + r * std::sin(a)});
            }
            return loop;
        };
        if (mode == "profile") {
            const double r = inside ? radius - tool_r : radius + tool_r;
            if (r <= 0.0)
                return fail("cam_toolpath: tool diameter " + fmt(tool) +
                            " does not fit inside a circle of radius " +
                            fmt(radius));
            contours.push_back(circle_loop(r));
        } else {
            if (radius <= tool_r)
                return fail("cam_toolpath: tool diameter " + fmt(tool) +
                            " does not fit inside a circle of radius " +
                            fmt(radius));
            for (double r = radius - tool_r; r > 1e-12;
                 r -= tool * stepover) {
                contours.push_back(circle_loop(r));
                if (r - tool * stepover <= 0.0) {
                    contours.push_back({center});
                    break;
                }
            }
        }
    }

    // Emit points + G-code (mm). Cutting points are the XY loops
    // at each pass depth; rapids and plunges are in the G-code
    // and the time estimate, not in the points list.
    json points = json::array();
    double cut_length = 0.0;    // metres, XY cutting moves
    double plunge_length = 0.0; // metres, Z plunges
    std::ostringstream g;
    g << "(Kilnz cam_toolpath " << mode << " " << shape
      << " tool " << fmt(tool * 1000.0, 3) << "mm depth "
      << fmt(depth * 1000.0, 3) << "mm)\n";
    g << "G21\nG90\nG17\nM3 S" << fmt(spindle, 0) << "\n";
    auto mm = [](double m) { return fmt(m * 1000.0, 3); };
    for (int pass = 1; pass <= passes; ++pass) {
        const double z = -std::min(depth, stepdown * pass);
        for (const auto& loop : contours) {
            g << "G0 Z" << mm(safe_z) << "\n";
            g << "G0 X" << mm(loop[0][0]) << " Y" << mm(loop[0][1]) << "\n";
            g << "G1 Z" << mm(z) << " F" << fmt(plunge, 0) << "\n";
            plunge_length += safe_z - z;
            points.push_back(arr3({loop[0][0], loop[0][1], z}));
            if (loop.size() == 1) {
                // Drill / centre point: plunge only, retract.
                g << "G0 Z" << mm(safe_z) << "\n";
                continue;
            }
            for (size_t i = 1; i <= loop.size(); ++i) {
                const auto& p = loop[i % loop.size()];
                const auto& q = loop[i - 1];
                cut_length += dist2(p, q);
                g << "G1 X" << mm(p[0]) << " Y" << mm(p[1]) << " F"
                  << fmt(feed, 0) << "\n";
                points.push_back(arr3({p[0], p[1], z}));
            }
            g << "G0 Z" << mm(safe_z) << "\n";
        }
    }
    g << "M5\nM30\n";
    const std::string gcode = g.str();
    const double est_minutes =
        (cut_length * 1000.0) / feed + (plunge_length * 1000.0) / plunge;

    if (!path.empty()) {
        std::ofstream f(path, std::ios::binary);
        if (!f) return fail("cam_toolpath: cannot write " + path);
        f << gcode;
        if (!f) return fail("cam_toolpath: write failed for " + path);
    }
    json data = {{"mode", mode},
                 {"shape", shape},
                 {"passes", passes},
                 {"contours", static_cast<int>(contours.size())},
                 {"points", points},
                 {"cut_length", cut_length},
                 {"estimated_minutes", est_minutes},
                 {"gcode", gcode},
                 {"feed", feed},
                 {"plunge_feed", plunge},
                 {"spindle", spindle},
                 {"tool_diameter", tool},
                 {"depth", depth},
                 {"units", "mm"},
                 {"note", "scene units are metres; G-code coordinates "
                          "are millimetres (x1000). Toolpath only — "
                          "no machine is controlled."}};
    if (!path.empty()) data["path"] = path;
    return ok("cam_toolpath: " + mode + " " + shape + ", " +
                  std::to_string(passes) + " passes, cut length " +
                  fmt(cut_length) + " m, est " + fmt(est_minutes) + " min",
              data);
}

// ---------------------------------------------------------------------------
// Robot
// ---------------------------------------------------------------------------

struct RobotJoint {
    std::array<double, 3> axis{0, 0, 1};
    std::array<double, 3> link{0, 0, 0};
    double min_deg = -180.0, max_deg = 180.0, angle_deg = 0.0;
};

struct Robot {
    std::string name;
    std::array<double, 3> base{0, 0, 0};
    std::vector<RobotJoint> joints;
};

bool parse_robot(const json& j, Robot& r, std::string& err) {
    r.name = j.value("name", std::string());
    if (j.contains("base") && j["base"].is_array() &&
        j["base"].size() == 3)
        r.base = {j["base"][0].get<double>(), j["base"][1].get<double>(),
                  j["base"][2].get<double>()};
    if (!j.contains("joints") || !j["joints"].is_array() ||
        j["joints"].empty()) {
        err = "robot needs a non-empty 'joints' array";
        return false;
    }
    for (const auto& jj : j["joints"]) {
        RobotJoint joint;
        if (jj.contains("axis")) {
            if (jj["axis"].is_string()) {
                const std::string a = jj["axis"].get<std::string>();
                if (a == "x") joint.axis = {1, 0, 0};
                else if (a == "y") joint.axis = {0, 1, 0};
                else if (a == "z") joint.axis = {0, 0, 1};
                else {
                    err = "joint axis must be x, y, z or [x, y, z]";
                    return false;
                }
            } else if (jj["axis"].is_array() && jj["axis"].size() == 3) {
                joint.axis = {jj["axis"][0].get<double>(),
                              jj["axis"][1].get<double>(),
                              jj["axis"][2].get<double>()};
            } else {
                err = "joint axis must be x, y, z or [x, y, z]";
                return false;
            }
        }
        const double an = std::sqrt(joint.axis[0] * joint.axis[0] +
                                    joint.axis[1] * joint.axis[1] +
                                    joint.axis[2] * joint.axis[2]);
        if (an <= 0.0) {
            err = "joint axis must be non-zero";
            return false;
        }
        for (double& c : joint.axis) c /= an;
        if (jj.contains("link")) {
            if (!jj["link"].is_array() || jj["link"].size() != 3) {
                err = "joint 'link' must be [x, y, z]";
                return false;
            }
            joint.link = {jj["link"][0].get<double>(),
                          jj["link"][1].get<double>(),
                          jj["link"][2].get<double>()};
        } else {
            double length = 0.0;
            if (!num_field(jj, "length", 0.0, length, err)) return false;
            joint.link = {length, 0, 0};
        }
        const double ln = std::sqrt(joint.link[0] * joint.link[0] +
                                    joint.link[1] * joint.link[1] +
                                    joint.link[2] * joint.link[2]);
        if (ln <= 0.0) {
            err = "joint link must be non-zero (length or link)";
            return false;
        }
        if (!num_field(jj, "min_deg", -180.0, joint.min_deg, err) ||
            !num_field(jj, "max_deg", 180.0, joint.max_deg, err) ||
            !num_field(jj, "angle_deg", 0.0, joint.angle_deg, err))
            return false;
        if (joint.min_deg > joint.max_deg) {
            err = "joint min_deg exceeds max_deg";
            return false;
        }
        r.joints.push_back(joint);
    }
    return true;
}

const json* find_robot(const Scene& scene, const std::string& name) {
    for (const auto& r : scene.p15.robots)
        if (r.is_object() && r.value("name", std::string()) == name)
            return &r;
    return nullptr;
}

using Mat3 = std::array<std::array<double, 3>, 3>;

Mat3 rot_axis(std::array<double, 3> axis, double rad) {
    const double c = std::cos(rad), s = std::sin(rad), t = 1.0 - c;
    const double x = axis[0], y = axis[1], z = axis[2];
    return Mat3{{{t * x * x + c, t * x * y - s * z, t * x * z + s * y},
                 {t * x * y + s * z, t * y * y + c, t * y * z - s * x},
                 {t * x * z - s * y, t * y * z + s * x, t * z * z + c}}};
}

Mat3 mul3(const Mat3& a, const Mat3& b) {
    Mat3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] +
                      a[i][2] * b[2][j];
    return r;
}

std::array<double, 3> mul3v(const Mat3& a, std::array<double, 3> v) {
    return {a[0][0] * v[0] + a[0][1] * v[1] + a[0][2] * v[2],
            a[1][0] * v[0] + a[1][1] * v[1] + a[1][2] * v[2],
            a[2][0] * v[0] + a[2][1] * v[1] + a[2][2] * v[2]};
}

/// Forward kinematics: T = base; per joint T = T * Rot(axis,
/// angle) * Trans(link). Returns joint origins (base first, end
/// effector last).
std::vector<std::array<double, 3>> robot_fk(const Robot& r,
                                            const std::vector<double>& deg) {
    Mat3 rot{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    std::array<double, 3> pos = r.base;
    std::vector<std::array<double, 3>> out{pos};
    for (size_t i = 0; i < r.joints.size(); ++i) {
        rot = mul3(rot, rot_axis(r.joints[i].axis, deg[i] * kPi / 180.0));
        const auto step = mul3v(rot, r.joints[i].link);
        pos = {pos[0] + step[0], pos[1] + step[1], pos[2] + step[2]};
        out.push_back(pos);
    }
    return out;
}

bool load_robot(const Scene& scene, const json& op, const char* opname,
                Robot& robot, std::string& err) {
    std::string name;
    if (!str_field(op, "robot", "", name, err)) return false;
    const json* stored = find_robot(scene, name);
    if (!stored) {
        err = std::string(opname) + ": no robot '" + name + "'";
        return false;
    }
    if (!parse_robot(*stored, robot, err)) {
        err = std::string(opname) + ": stored robot invalid: " + err;
        return false;
    }
    return true;
}

P15Result robot_create_op(Scene& scene, const nlohmann::json& op) {
    std::string err, name;
    if (!str_field(op, "name", "", name, err))
        return fail("robot_create: " + err);
    if (name.empty()) return fail("robot_create: 'name' is required");
    if (find_robot(scene, name))
        return fail("robot_create: robot '" + name + "' already exists");
    Robot robot;
    if (!parse_robot(op, robot, err))
        return fail("robot_create: " + err);
    json stored = {{"name", name},
                   {"base", arr3(robot.base)},
                   {"joints", json::array()}};
    double reach = 0.0;
    for (const auto& j : robot.joints) {
        stored["joints"].push_back({{"axis", arr3(j.axis)},
                                    {"link", arr3(j.link)},
                                    {"min_deg", j.min_deg},
                                    {"max_deg", j.max_deg},
                                    {"angle_deg", j.angle_deg}});
        reach += std::sqrt(j.link[0] * j.link[0] + j.link[1] * j.link[1] +
                           j.link[2] * j.link[2]);
    }
    scene.p15.robots.push_back(stored);
    return ok("robot_create: robot '" + name + "' with " +
                  std::to_string(robot.joints.size()) + " joints, reach " +
                  fmt(reach),
              {{"name", name},
               {"joints", static_cast<int>(robot.joints.size())},
               {"reach", reach}});
}

P15Result robot_fk_op(const Scene& scene, const nlohmann::json& op) {
    Robot robot;
    std::string err;
    if (!load_robot(scene, op, "robot_fk", robot, err)) return fail(err);
    std::vector<double> angles;
    for (const auto& j : robot.joints) angles.push_back(j.angle_deg);
    if (op.contains("angles_deg")) {
        if (!op["angles_deg"].is_array() ||
            op["angles_deg"].size() != robot.joints.size())
            return fail("robot_fk: angles_deg must have " +
                        std::to_string(robot.joints.size()) + " entries");
        for (size_t i = 0; i < angles.size(); ++i) {
            if (!op["angles_deg"][i].is_number())
                return fail("robot_fk: angles_deg must be numbers");
            angles[i] = op["angles_deg"][i].get<double>();
        }
    }
    const auto positions = robot_fk(robot, angles);
    json jp = json::array();
    for (auto p : positions) jp.push_back(arr3(p));
    return ok("robot_fk: end effector at " + fmt(positions.back()[0]) +
                  ", " + fmt(positions.back()[1]) + ", " +
                  fmt(positions.back()[2]),
              {{"robot", robot.name},
               {"angles_deg", angles},
               {"joint_positions", jp},
               {"end_effector", arr3(positions.back())}});
}

P15Result robot_ik_op(const Scene& scene, const nlohmann::json& op) {
    Robot robot;
    std::string err;
    if (!load_robot(scene, op, "robot_ik", robot, err)) return fail(err);
    std::array<double, 3> target{0, 0, 0};
    double tolerance = 1e-9, max_iter_d = 200.0;
    if (!vec3_field(op, "target", target, target, err) ||
        !num_field(op, "tolerance", tolerance, tolerance, err) ||
        !num_field(op, "max_iterations", max_iter_d, max_iter_d, err))
        return fail("robot_ik: " + err);
    if (!op.contains("target"))
        return fail("robot_ik: 'target' [x, y, z] is required");
    const int max_iter = std::max(1, static_cast<int>(max_iter_d));
    const size_t n = robot.joints.size();
    std::vector<double> q(n);
    for (size_t i = 0; i < n; ++i) q[i] = robot.joints[i].angle_deg;
    if (op.contains("seed_deg")) {
        if (!op["seed_deg"].is_array() || op["seed_deg"].size() != n)
            return fail("robot_ik: seed_deg must have " +
                        std::to_string(n) + " entries");
        for (size_t i = 0; i < n; ++i) {
            if (!op["seed_deg"][i].is_number())
                return fail("robot_ik: seed_deg must be numbers");
            q[i] = op["seed_deg"][i].get<double>();
        }
    }
    auto clamp_limits = [&]() {
        for (size_t i = 0; i < n; ++i)
            q[i] = std::max(robot.joints[i].min_deg,
                            std::min(robot.joints[i].max_deg, q[i]));
    };
    clamp_limits();
    auto end_error = [&](const std::vector<double>& qq,
                         std::array<double, 3>& end) {
        end = robot_fk(robot, qq).back();
        return std::sqrt((end[0] - target[0]) * (end[0] - target[0]) +
                         (end[1] - target[1]) * (end[1] - target[1]) +
                         (end[2] - target[2]) * (end[2] - target[2]));
    };
    // Damped least squares over a numeric Jacobian (degrees).
    // lambda shrinks as the error falls so the last steps are
    // Newton-like; limits clamp every iteration.
    std::array<double, 3> end{0, 0, 0};
    double error = end_error(q, end);
    int iterations = 0;
    const double h = 1e-6;  // degrees, for the numeric Jacobian
    for (; iterations < max_iter && error > tolerance; ++iterations) {
        // J is 3 x n.
        std::vector<std::array<double, 3>> jac(n);
        for (size_t i = 0; i < n; ++i) {
            std::vector<double> qp = q;
            qp[i] += h;
            const auto ep = robot_fk(robot, qp).back();
            jac[i] = {(ep[0] - end[0]) / h, (ep[1] - end[1]) / h,
                      (ep[2] - end[2]) / h};
        }
        const double lambda = std::max(1e-9, std::min(1e-3, error * 1e-3));
        // Solve (J J^T + lambda^2 I) y = (target - end), dq = J^T y.
        double a[3][3] = {};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) {
                double s = (r == c) ? lambda * lambda : 0.0;
                for (size_t i = 0; i < n; ++i) s += jac[i][r] * jac[i][c];
                a[r][c] = s;
            }
        double b[3] = {target[0] - end[0], target[1] - end[1],
                       target[2] - end[2]};
        // Gaussian elimination with partial pivoting (3x3).
        for (int col = 0; col < 3; ++col) {
            int piv = col;
            for (int r = col + 1; r < 3; ++r)
                if (std::abs(a[r][col]) > std::abs(a[piv][col])) piv = r;
            if (std::abs(a[piv][col]) < 1e-18) continue;
            if (piv != col) {
                for (int c = 0; c < 3; ++c) std::swap(a[piv][c], a[col][c]);
                std::swap(b[piv], b[col]);
            }
            for (int r = col + 1; r < 3; ++r) {
                const double f = a[r][col] / a[col][col];
                for (int c = col; c < 3; ++c) a[r][c] -= f * a[col][c];
                b[r] -= f * b[col];
            }
        }
        double y[3] = {0, 0, 0};
        for (int r = 2; r >= 0; --r) {
            if (std::abs(a[r][r]) < 1e-18) continue;
            double s = b[r];
            for (int c = r + 1; c < 3; ++c) s -= a[r][c] * y[c];
            y[r] = s / a[r][r];
        }
        std::vector<double> q_next = q;
        for (size_t i = 0; i < n; ++i)
            q_next[i] += jac[i][0] * y[0] + jac[i][1] * y[1] +
                         jac[i][2] * y[2];
        // Backtracking: never accept a step that grows the error.
        double step = 1.0;
        bool improved = false;
        for (int bt = 0; bt < 20; ++bt) {
            std::vector<double> trial(n);
            for (size_t i = 0; i < n; ++i)
                trial[i] = q[i] + step * (q_next[i] - q[i]);
            std::vector<double> saved = q;
            q = trial;
            clamp_limits();
            trial = q;
            q = saved;
            std::array<double, 3> trial_end{0, 0, 0};
            const double trial_error = end_error(trial, trial_end);
            if (trial_error < error) {
                q = trial;
                end = trial_end;
                error = trial_error;
                improved = true;
                break;
            }
            step *= 0.5;
        }
        if (!improved) break;
    }
    const bool converged = error <= std::max(tolerance, 1e-9);
    return ok(std::string("robot_ik: ") +
                  (converged ? "converged" : "did not converge") +
                  ", end-effector error " + fmt(error) + " after " +
                  std::to_string(iterations) + " iterations",
              {{"robot", robot.name},
               {"target", arr3(target)},
               {"angles_deg", q},
               {"end_effector", arr3(end)},
               {"error", error},
               {"iterations", iterations},
               {"converged", converged}});
}

// ---------------------------------------------------------------------------
// BIM
// ---------------------------------------------------------------------------

namespace {

/// Append an axis-aligned box (centre + full size) to a mesh as
/// 8 positions / 6 quad faces, outward wound.
void append_box(Mesh& mesh, std::array<double, 3> c,
                std::array<double, 3> s) {
    const uint32_t base = static_cast<uint32_t>(mesh.positions.size());
    const double hx = s[0] * 0.5, hy = s[1] * 0.5, hz = s[2] * 0.5;
    const double v[8][3] = {
        {c[0] - hx, c[1] - hy, c[2] - hz}, {c[0] + hx, c[1] - hy, c[2] - hz},
        {c[0] + hx, c[1] + hy, c[2] - hz}, {c[0] - hx, c[1] + hy, c[2] - hz},
        {c[0] - hx, c[1] - hy, c[2] + hz}, {c[0] + hx, c[1] - hy, c[2] + hz},
        {c[0] + hx, c[1] + hy, c[2] + hz}, {c[0] - hx, c[1] + hy, c[2] + hz}};
    for (auto& p : v)
        mesh.positions.push_back({static_cast<float>(p[0]),
                                  static_cast<float>(p[1]),
                                  static_cast<float>(p[2])});
    const uint32_t f[6][4] = {{0, 3, 2, 1}, {4, 5, 6, 7}, {0, 1, 5, 4},
                              {2, 3, 7, 6}, {0, 4, 7, 3}, {1, 2, 6, 5}};
    for (auto& q : f) {
        Face face;
        face.v = {base + q[0], base + q[1], base + q[2], base + q[3]};
        mesh.faces.push_back(face);
    }
}

}  // namespace

P15Result bim_element_op(Scene& scene, const nlohmann::json& op) {
    std::string err, name, kind;
    double length = 0.0, height = 0.0, thickness = 0.0, width = 0.0;
    double rotation_deg = 0.0;
    std::array<double, 3> at{0, 0, 0};
    if (!str_field(op, "name", "", name, err) ||
        !str_field(op, "kind", "", kind, err) ||
        !num_field(op, "length", 0.0, length, err) ||
        !num_field(op, "height", 0.0, height, err) ||
        !num_field(op, "thickness", 0.0, thickness, err) ||
        !num_field(op, "width", 0.0, width, err) ||
        !num_field(op, "rotation_deg", 0.0, rotation_deg, err) ||
        !vec3_field(op, "at", at, at, err))
        return fail("bim_element: " + err);
    if (name.empty()) return fail("bim_element: 'name' is required");
    if (kind != "wall" && kind != "slab" && kind != "column" &&
        kind != "beam")
        return fail("bim_element: kind must be wall, slab, column or beam");
    if (scene.find_node(name) >= 0)
        return fail("bim_element: node '" + name + "' already exists");
    for (const auto& rec : scene.p15.bim)
        if (rec.value("name", std::string()) == name)
            return fail("bim_element: element '" + name + "' already exists");

    struct Opening {
        double x, w, h, sill;
    };
    std::vector<Opening> openings;
    if (op.contains("openings")) {
        if (kind != "wall")
            return fail("bim_element: openings are a wall feature, not " +
                        kind);
        if (!op["openings"].is_array())
            return fail("bim_element: 'openings' must be an array");
        for (const auto& jo : op["openings"]) {
            Opening o{0, 0, 0, 0};
            if (!num_field(jo, "x", 0.0, o.x, err) ||
                !num_field(jo, "width", 0.0, o.w, err) ||
                !num_field(jo, "height", 0.0, o.h, err) ||
                !num_field(jo, "sill", 0.0, o.sill, err))
                return fail("bim_element: " + err);
            openings.push_back(o);
        }
    }

    // Normalise dimensions per kind; every used dimension must be
    // positive and named in the refusal when it is not.
    auto need = [&](const char* what, double v) {
        return v > 0.0
                   ? std::string()
                   : std::string("bim_element: ") + kind + " needs '" +
                         what + "' > 0";
    };
    std::string bad;
    if (kind == "wall") {
        bad = need("length", length);
        if (bad.empty()) bad = need("height", height);
        if (bad.empty()) bad = need("thickness", thickness);
        width = thickness;
    } else if (kind == "slab") {
        bad = need("length", length);
        if (bad.empty()) bad = need("width", width);
        if (bad.empty()) bad = need("thickness", thickness);
        height = thickness;
    } else if (kind == "column") {
        bad = need("length", length);
        if (bad.empty()) bad = need("width", width);
        if (bad.empty()) bad = need("height", height);
        thickness = width;
    } else {  // beam
        bad = need("length", length);
        if (bad.empty()) bad = need("width", width);
        if (bad.empty()) bad = need("height", height);
        thickness = width;
    }
    if (!bad.empty()) return fail(bad);

    std::sort(openings.begin(), openings.end(),
              [](const Opening& a, const Opening& b) { return a.x < b.x; });
    double opening_area = 0.0;
    for (size_t i = 0; i < openings.size(); ++i) {
        const Opening& o = openings[i];
        if (o.w <= 0.0 || o.h <= 0.0 || o.sill < 0.0)
            return fail("bim_element: opening width/height must be > 0 "
                        "and sill >= 0");
        if (o.x < 0.0 || o.x + o.w > length)
            return fail("bim_element: opening at x=" + fmt(o.x) +
                        " width " + fmt(o.w) + " leaves the " +
                        fmt(length) + " wall");
        if (o.sill + o.h > height)
            return fail("bim_element: opening sill " + fmt(o.sill) +
                        " + height " + fmt(o.h) + " exceeds wall height " +
                        fmt(height));
        if (i > 0 && o.x < openings[i - 1].x + openings[i - 1].w)
            return fail("bim_element: openings overlap at x=" + fmt(o.x));
        opening_area += o.w * o.h;
    }

    Mesh mesh;
    mesh.name = name;
    double volume = 0.0, face_area = 0.0;
    if (kind == "wall") {
        face_area = length * height;
        volume = face_area * thickness - opening_area * thickness;
        // Segment decomposition in wall-local coordinates (x from
        // the left end, y from the bottom), recentred at the end:
        // full-height slabs between openings, plus below/above
        // each opening. The union is exactly the wall minus the
        // openings, so mesh volume must match the analytic one.
        double cursor = 0.0;
        auto slab = [&](double x0, double x1, double y0, double y1) {
            if (x1 - x0 <= 0.0 || y1 - y0 <= 0.0) return;
            append_box(mesh,
                       {(x0 + x1) * 0.5 - length * 0.5,
                        (y0 + y1) * 0.5 - height * 0.5, 0.0},
                       {x1 - x0, y1 - y0, thickness});
        };
        for (const Opening& o : openings) {
            slab(cursor, o.x, 0.0, height);
            slab(o.x, o.x + o.w, 0.0, o.sill);
            slab(o.x, o.x + o.w, o.sill + o.h, height);
            cursor = o.x + o.w;
        }
        slab(cursor, length, 0.0, height);
    } else if (kind == "slab") {
        face_area = length * width;
        volume = face_area * thickness;
        append_box(mesh, {0, 0, 0}, {length, thickness, width});
    } else if (kind == "column") {
        face_area = length * width;
        volume = face_area * height;
        append_box(mesh, {0, 0, 0}, {length, height, width});
    } else {  // beam
        face_area = length * height;
        volume = length * width * height;
        append_box(mesh, {0, 0, 0}, {length, height, width});
    }
    mesh_sync_render(mesh);
    const MeshStats stats = mesh_stats(mesh);
    const double mesh_volume = std::abs(stats.signed_volume);

    const int mesh_index = static_cast<int>(scene.meshes.size());
    scene.meshes.push_back(std::move(mesh));
    Node node;
    node.name = name;
    node.type = NodeType::Mesh;
    node.mesh = mesh_index;
    node.translation = {static_cast<float>(at[0]),
                        static_cast<float>(at[1]),
                        static_cast<float>(at[2])};
    node.rotation_deg = {0, static_cast<float>(rotation_deg), 0};
    const int node_index = scene.add_node(node);
    const std::string node_name =
        scene.nodes[static_cast<size_t>(node_index)].name;

    json record = {{"name", node_name},
                   {"kind", kind},
                   {"length", length},
                   {"height", height},
                   {"thickness", thickness},
                   {"width", width},
                   {"volume", volume},
                   {"face_area", face_area},
                   {"opening_area", opening_area},
                   {"net_face_area", face_area - opening_area},
                   {"openings", static_cast<int>(openings.size())}};
    scene.p15.bim.push_back(record);
    json data = record;
    data["mesh_volume"] = mesh_volume;
    data["triangles"] = stats.faces;
    data["watertight"] = stats.watertight();
    return ok("bim_element: " + kind + " '" + node_name + "' volume " +
                  fmt(volume) + " (mesh " + fmt(mesh_volume) + ")",
              data);
}

P15Result bim_report_op(const Scene& scene, const nlohmann::json& op) {
    (void)op;
    double total_volume = 0.0, total_face = 0.0;
    json by_kind = json::object();
    for (const auto& rec : scene.p15.bim) {
        const double v = rec.value("volume", 0.0);
        total_volume += v;
        total_face += rec.value("net_face_area", 0.0);
        const std::string kind = rec.value("kind", std::string());
        if (!by_kind.contains(kind))
            by_kind[kind] = {{"count", 0}, {"volume", 0.0}};
        by_kind[kind]["count"] = by_kind[kind]["count"].get<int>() + 1;
        by_kind[kind]["volume"] = by_kind[kind]["volume"].get<double>() + v;
    }
    return ok("bim_report: " + std::to_string(scene.p15.bim.size()) +
                  " elements, total volume " + fmt(total_volume),
              {{"count", static_cast<int>(scene.p15.bim.size())},
               {"elements", scene.p15.bim},
               {"total_volume", total_volume},
               {"total_net_face_area", total_face},
               {"by_kind", by_kind}});
}

// ---------------------------------------------------------------------------
// Inspection + Measure
// ---------------------------------------------------------------------------

namespace {

/// World-space triangles of a mesh node.
bool node_triangles(const Scene& scene, const std::string& name,
                    std::vector<std::array<Vec3, 3>>& tris,
                    std::vector<Vec3>& verts, std::string& err) {
    const int ni = scene.find_node(name);
    if (ni < 0) {
        err = "no node '" + name + "'";
        return false;
    }
    const Node& node = scene.nodes[static_cast<size_t>(ni)];
    if (node.mesh < 0 ||
        node.mesh >= static_cast<int>(scene.meshes.size())) {
        err = "node '" + name + "' has no mesh";
        return false;
    }
    const Mesh& mesh = scene.meshes[static_cast<size_t>(node.mesh)];
    const Mat4 world = scene.world_matrix(ni);
    verts.clear();
    for (Vec3 p : mesh.positions) verts.push_back(transform_point(world, p));
    tris.clear();
    for (const Face& f : mesh.faces) {
        if (f.v.size() < 3) continue;
        for (size_t i = 1; i + 1 < f.v.size(); ++i)
            tris.push_back({verts[f.v[0]], verts[f.v[i]], verts[f.v[i + 1]]});
    }
    if (tris.empty()) {
        err = "node '" + name + "' mesh has no triangles";
        return false;
    }
    return true;
}

/// Closest point on a triangle to p (Ericson's region tests),
/// in double precision.
std::array<double, 3> closest_on_triangle(std::array<double, 3> p,
                                          std::array<double, 3> a,
                                          std::array<double, 3> b,
                                          std::array<double, 3> c) {
    auto sub = [](std::array<double, 3> u, std::array<double, 3> v) {
        return std::array<double, 3>{u[0] - v[0], u[1] - v[1], u[2] - v[2]};
    };
    auto dot = [](std::array<double, 3> u, std::array<double, 3> v) {
        return u[0] * v[0] + u[1] * v[1] + u[2] * v[2];
    };
    auto add = [](std::array<double, 3> u, std::array<double, 3> v) {
        return std::array<double, 3>{u[0] + v[0], u[1] + v[1], u[2] + v[2]};
    };
    auto mul = [](std::array<double, 3> u, double s) {
        return std::array<double, 3>{u[0] * s, u[1] * s, u[2] * s};
    };
    const auto ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const double d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) return a;
    const auto bp = sub(p, b);
    const double d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        const double v = d1 / (d1 - d3);
        return add(a, mul(ab, v));
    }
    const auto cp = sub(p, c);
    const double d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        const double w = d2 / (d2 - d6);
        return add(a, mul(ac, w));
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && (d4 - d3) >= 0.0 && (d5 - d6) >= 0.0) {
        const double w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return add(b, mul(sub(c, b), w));
    }
    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom, w = vc * denom;
    return add(a, add(mul(ab, v), mul(ac, w)));
}

}  // namespace

P15Result inspect_deviation_op(const Scene& scene,
                               const nlohmann::json& op) {
    std::string err, mesh_name, ref_name;
    double tolerance = 0.001;
    if (!str_field(op, "mesh", "", mesh_name, err) ||
        !str_field(op, "reference", "", ref_name, err) ||
        !num_field(op, "tolerance", tolerance, tolerance, err))
        return fail("inspect_deviation: " + err);
    if (mesh_name.empty() || ref_name.empty())
        return fail("inspect_deviation: 'mesh' and 'reference' are "
                    "required");
    if (tolerance < 0.0)
        return fail("inspect_deviation: tolerance must be >= 0");
    std::vector<std::array<Vec3, 3>> sample_tris, ref_tris;
    std::vector<Vec3> sample_verts, ref_verts;
    if (!node_triangles(scene, mesh_name, sample_tris, sample_verts, err))
        return fail("inspect_deviation: " + err);
    if (!node_triangles(scene, ref_name, ref_tris, ref_verts, err))
        return fail("inspect_deviation: " + err);

    double max_dev = 0.0, sum = 0.0, sum_sq = 0.0, sum_signed = 0.0;
    int within = 0;
    std::array<double, 3> worst{0, 0, 0};
    for (Vec3 v : sample_verts) {
        const std::array<double, 3> p{v.x, v.y, v.z};
        double best = 1e300;
        double best_signed = 0.0;
        for (const auto& t : ref_tris) {
            const std::array<double, 3> a{t[0].x, t[0].y, t[0].z};
            const std::array<double, 3> b{t[1].x, t[1].y, t[1].z};
            const std::array<double, 3> c{t[2].x, t[2].y, t[2].z};
            const auto q = closest_on_triangle(p, a, b, c);
            const double d = std::sqrt((p[0] - q[0]) * (p[0] - q[0]) +
                                       (p[1] - q[1]) * (p[1] - q[1]) +
                                       (p[2] - q[2]) * (p[2] - q[2]));
            if (d < best) {
                best = d;
                // Sign from the reference face normal: positive
                // outside the reference surface, negative inside.
                const Vec3 n = normalize(cross(t[1] - t[0], t[2] - t[0]));
                const double side =
                    (p[0] - q[0]) * n.x + (p[1] - q[1]) * n.y +
                    (p[2] - q[2]) * n.z;
                best_signed = side >= 0.0 ? d : -d;
            }
        }
        sum += best;
        sum_sq += best * best;
        sum_signed += best_signed;
        if (best <= tolerance) ++within;
        if (best > max_dev) {
            max_dev = best;
            worst = p;
        }
    }
    const double n = static_cast<double>(sample_verts.size());
    return ok("inspect_deviation: max " + fmt(max_dev) + ", RMS " +
                  fmt(std::sqrt(sum_sq / n)) + " over " +
                  std::to_string(sample_verts.size()) + " samples",
              {{"mesh", mesh_name},
               {"reference", ref_name},
               {"samples", static_cast<int>(sample_verts.size())},
               {"max_deviation", max_dev},
               {"rms_deviation", std::sqrt(sum_sq / n)},
               {"mean_deviation", sum / n},
               {"mean_signed_deviation", sum_signed / n},
               {"within_tolerance_pct", 100.0 * within / n},
               {"tolerance", tolerance},
               {"worst_point", arr3(worst)}});
}

P15Result measure_query_op(const Scene& scene, const nlohmann::json& op) {
    std::string err, kind;
    if (!str_field(op, "kind", "", kind, err))
        return fail("measure_query: " + err);
    std::vector<std::array<double, 3>> pts;
    if (!points3_field(op, "points", pts, err))
        return fail("measure_query: " + err);
    auto dist3 = [](std::array<double, 3> a, std::array<double, 3> b) {
        return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) +
                         (a[1] - b[1]) * (a[1] - b[1]) +
                         (a[2] - b[2]) * (a[2] - b[2]));
    };
    double value = 0.0;
    std::string unit = "m";
    if (kind == "distance") {
        if (pts.size() == 2) {
            value = dist3(pts[0], pts[1]);
        } else {
            std::string a, b;
            if (!str_field(op, "a", "", a, err) ||
                !str_field(op, "b", "", b, err))
                return fail("measure_query: " + err);
            const int ia = scene.find_node(a), ib = scene.find_node(b);
            if (ia < 0 || ib < 0)
                return fail("measure_query: distance needs 2 points or "
                            "nodes 'a' and 'b'");
            const Vec3 pa =
                transform_point(scene.world_matrix(ia), Vec3{0, 0, 0});
            const Vec3 pb =
                transform_point(scene.world_matrix(ib), Vec3{0, 0, 0});
            value = dist3({pa.x, pa.y, pa.z}, {pb.x, pb.y, pb.z});
        }
    } else if (kind == "angle") {
        if (pts.size() != 3)
            return fail("measure_query: angle needs 3 points "
                        "(vertex in the middle)");
        std::array<double, 3> u{pts[0][0] - pts[1][0],
                                pts[0][1] - pts[1][1],
                                pts[0][2] - pts[1][2]};
        std::array<double, 3> v{pts[2][0] - pts[1][0],
                                pts[2][1] - pts[1][1],
                                pts[2][2] - pts[1][2]};
        const double lu = dist3(u, {0, 0, 0}), lv = dist3(v, {0, 0, 0});
        if (lu <= 0.0 || lv <= 0.0)
            return fail("measure_query: angle arm has zero length");
        double cosang =
            (u[0] * v[0] + u[1] * v[1] + u[2] * v[2]) / (lu * lv);
        cosang = std::max(-1.0, std::min(1.0, cosang));
        value = std::acos(cosang) * 180.0 / kPi;
        unit = "deg";
    } else if (kind == "length") {
        std::string curve;
        if (!str_field(op, "curve", "", curve, err))
            return fail("measure_query: " + err);
        if (!curve.empty()) {
            // Delegate to the same arc-length machinery curve_measure
            // uses: sample the NURBS curve densely and sum chords.
            const NurbsCurve* found = nullptr;
            for (const auto& c : scene.curves)
                if (c.name == curve) found = &c;
            if (!found)
                return fail("measure_query: no curve '" + curve + "'");
            value = curve_arc_length(*found);
        } else {
            if (pts.size() < 2)
                return fail("measure_query: length needs at least 2 "
                            "points or a 'curve'");
            for (size_t i = 1; i < pts.size(); ++i)
                value += dist3(pts[i - 1], pts[i]);
        }
    } else if (kind == "area" || kind == "volume") {
        std::string mesh_name;
        if (!str_field(op, "mesh", "", mesh_name, err))
            return fail("measure_query: " + err);
        std::vector<std::array<Vec3, 3>> tris;
        std::vector<Vec3> verts;
        if (!node_triangles(scene, mesh_name, tris, verts, err))
            return fail("measure_query: " + err);
        if (kind == "area") {
            for (const auto& t : tris)
                value += 0.5 * length(cross(t[1] - t[0], t[2] - t[0]));
            unit = "m2";
        } else {
            double signed_vol = 0.0;
            for (const auto& t : tris)
                signed_vol += dot(t[0], cross(t[1], t[2])) / 6.0;
            value = std::abs(signed_vol);
            unit = "m3";
        }
    } else {
        return fail("measure_query: kind must be distance, angle, "
                    "length, area or volume");
    }
    return ok("measure_query: " + kind + " = " + fmt(value) + " " + unit,
              {{"kind", kind}, {"value", value}, {"unit", unit}});
}

}  // namespace kiln
