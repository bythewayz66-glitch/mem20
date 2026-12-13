#include "reflib.hpp"

#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <regex>
#include <set>
#include <vector>

namespace kiln {
namespace {

using nlohmann::json;

RefLibResult fail(const std::string& msg) {
    RefLibResult r;
    r.ok = false;
    r.message = msg;
    return r;
}

RefLibResult ok(const std::string& msg, json data) {
    RefLibResult r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

std::string str_field(const json& j, const char* key) {
    if (j.is_object() && j.contains(key) && j[key].is_string())
        return j[key].get<std::string>();
    return "";
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool read_file(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    std::streamoff n = f.tellg();
    if (n < 0) return false;
    f.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(n));
    if (n > 0) f.read(reinterpret_cast<char*>(out.data()), n);
    return static_cast<bool>(f) || n == 0;
}

// SHA-256 (FIPS 180-4), same implementation as market.cpp: a
// reference view's content hash needs collision resistance so a
// changed file on disk is detected, not silently trusted.
// and recipe hashes: a buyer verifying delivered bytes against a
// listing needs collision resistance, and tests check this against
// Python's hashlib.
// ---------------------------------------------------------------------------

class Sha256 {
  public:
    Sha256() { reset(); }

    void reset() {
        h_[0] = 0x6a09e667; h_[1] = 0xbb67ae85; h_[2] = 0x3c6ef372;
        h_[3] = 0xa54ff53a; h_[4] = 0x510e527f; h_[5] = 0x9b05688c;
        h_[6] = 0x1f83d9ab; h_[7] = 0x5be0cd19;
        buf_len_ = 0;
        total_ = 0;
    }

    void update(const uint8_t* data, size_t len) {
        total_ += len;
        while (len > 0) {
            size_t take = std::min(len, 64 - buf_len_);
            std::memcpy(buf_ + buf_len_, data, take);
            buf_len_ += take;
            data += take;
            len -= take;
            if (buf_len_ == 64) {
                block(buf_);
                buf_len_ = 0;
            }
        }
    }

    std::string hex_digest() {
        uint64_t bits = total_ * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (buf_len_ != 56) update(&zero, 1);
        uint8_t lenbuf[8];
        for (int i = 0; i < 8; ++i)
            lenbuf[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        // Feed the length without counting it in total_ again: it
        // lands exactly at the end of the final block.
        std::memcpy(buf_ + buf_len_, lenbuf, 8);
        block(buf_);
        static const char* hex = "0123456789abcdef";
        std::string out;
        for (uint32_t v : h_)
            for (int i = 7; i >= 0; --i) out += hex[(v >> (4 * i)) & 0xf];
        return out;
    }

  private:
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b,
            0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
            0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7,
            0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
            0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152,
            0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
            0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc,
            0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
            0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
            0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
            0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
            0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(p[4 * i]) << 24) | (uint32_t(p[4 * i + 1]) << 16) |
                   (uint32_t(p[4 * i + 2]) << 8) | uint32_t(p[4 * i + 3]);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
        uint32_t e = h_[4], f = h_[5], g = h_[6], hh = h_[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + s1 + ch + k[i] + w[i];
            uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = s0 + maj;
            hh = g; g = f; f = e; e = d + t1;
            d = c; c = b; b = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
        h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
    }

    uint32_t h_[8];
    uint8_t buf_[64];
    size_t buf_len_ = 0;
    uint64_t total_ = 0;
};

std::string sha256_hex(const std::vector<uint8_t>& bytes) {
    Sha256 h;
    if (!bytes.empty()) h.update(bytes.data(), bytes.size());
    return h.hex_digest();
}

// ---------------------------------------------------------------------------

const std::set<std::string>& view_names() {
    static const std::set<std::string> k = {
        "front", "back", "left", "right", "top", "bottom",
        "three_quarter", "texture", "detail", "other"};
    return k;
}

json* find_subject(RefLibState& st, const std::string& name) {
    for (auto& s : st.subjects)
        if (str_field(s, "name") == name) return &s;
    return nullptr;
}

const json* find_subject(const RefLibState& st, const std::string& name) {
    for (const auto& s : st.subjects)
        if (str_field(s, "name") == name) return &s;
    return nullptr;
}

json provenance_fields(const json& op) {
    return {{"source", str_field(op, "source")},
            {"licence", str_field(op, "licence")},
            {"measurer", str_field(op, "measurer")},
            {"date", str_field(op, "date")}};
}

json subject_index(const json& s) {
    json views = json::array();
    for (const auto& v : s.value("views", json::array()))
        views.push_back({{"view", str_field(v, "view")},
                         {"stage", v.value("stage", 0)},
                         {"width", v.value("width", 0)},
                         {"height", v.value("height", 0)}});
    json measures = json::array();
    for (const auto& m : s.value("measurements", json::array()))
        measures.push_back(str_field(m, "name"));
    return {{"name", str_field(s, "name")},
            {"kind", str_field(s, "kind")},
            {"views", views},
            {"measurement_names", measures},
            {"has_palette", s.contains("palette") && !s["palette"].is_null()}};
}

std::string shell_quote(const std::string& s) {
    std::string o = "'";
    for (char c : s) {
        if (c == '\'') o += "'\\''";
        else o += c;
    }
    o += "'";
    return o;
}

struct OcrBackend {
    bool available = false;
    std::string path;
    std::string version;
};

OcrBackend ocr_backend() {
    OcrBackend b;
    FILE* p = popen("command -v tesseract 2>/dev/null", "r");
    if (!p) return b;
    char buf[512];
    std::string out;
    while (fgets(buf, sizeof(buf), p)) out += buf;
    pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    if (out.empty()) return b;
    b.path = out;
    FILE* v = popen("tesseract --version 2>/dev/null | head -1", "r");
    if (v) {
        std::string ver;
        while (fgets(buf, sizeof(buf), v)) ver += buf;
        pclose(v);
        while (!ver.empty() && (ver.back() == '\n' || ver.back() == '\r')) ver.pop_back();
        b.version = ver;
    }
    b.available = true;
    return b;
}

}  // namespace

json reflib_to_json(const RefLibState& st) {
    return {{"subjects", st.subjects}};
}

void reflib_from_json(const json& j, RefLibState& st) {
    st = RefLibState{};
    if (j.is_object() && j.contains("subjects") && j["subjects"].is_array())
        st.subjects = j["subjects"];
}

RefLibResult ref_subject_add_op(Scene& scene, const json& op) {
    std::string name = str_field(op, "name");
    if (name.empty()) return fail("ref_subject_add: name required");
    if (find_subject(scene.reflib, name))
        return fail("ref_subject_add: subject '" + name + "' already exists");
    json s = {{"name", name},
              {"kind", str_field(op, "kind")},
              {"note", str_field(op, "note")},
              {"views", json::array()},
              {"measurements", json::array()},
              {"palette", nullptr}};
    scene.reflib.subjects.push_back(s);
    return ok("reference subject '" + name + "' added",
              {{"subject", subject_index(s)},
               {"subjects", scene.reflib.subjects.size()}});
}

RefLibResult ref_view_add_op(Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    std::string view = lower(str_field(op, "view"));
    std::string path = str_field(op, "path");
    if (subject.empty() || view.empty() || path.empty())
        return fail("ref_view_add: subject, view and path required");
    if (!view_names().count(view))
        return fail("ref_view_add: unknown view '" + view +
                    "' (front/back/left/right/top/bottom/three_quarter/"
                    "texture/detail/other)");
    json* s = find_subject(scene.reflib, subject);
    if (!s) return fail("ref_view_add: no subject '" + subject +
                        "' (ref_subject_add first)");
    std::vector<uint8_t> bytes;
    if (!read_file(path, bytes))
        return fail("ref_view_add: cannot read '" + path + "'");
    std::string mime;
    int w = 0, h = 0;
    if (!parse_image_dimensions(bytes, mime, w, h))
        return fail("ref_view_add: '" + path +
                    "' is not a PNG or JPEG image (dimensions unreadable)");
    int stage = op.value("stage", 1);
    json v = {{"view", view},
              {"stage", stage},
              {"path", path},
              {"sha256", sha256_hex(bytes)},
              {"bytes", bytes.size()},
              {"width", w},
              {"height", h},
              {"mime", mime}};
    json prov = provenance_fields(op);
    for (auto& [k, val] : prov.items()) v[k] = val;
    // One entry per (view, stage): re-adding replaces, named in result.
    bool replaced = false;
    for (auto& old : (*s)["views"]) {
        if (str_field(old, "view") == view && old.value("stage", 0) == stage) {
            old = v;
            replaced = true;
            break;
        }
    }
    if (!replaced) (*s)["views"].push_back(v);
    return ok("reference view " + subject + "/" + view + " stored",
              {{"subject", subject}, {"view", v}, {"replaced", replaced}});
}

RefLibResult ref_measure_add_op(Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    std::string name = str_field(op, "name");
    std::string kind = lower(str_field(op, "kind"));
    if (subject.empty() || name.empty())
        return fail("ref_measure_add: subject and name required");
    static const std::set<std::string> kKinds = {
        "ratio", "angle", "length", "colour", "count", "note"};
    if (!kKinds.count(kind))
        return fail("ref_measure_add: kind must be ratio/angle/length/"
                    "colour/count/note");
    if (!op.contains("value"))
        return fail("ref_measure_add: value required");
    json* s = find_subject(scene.reflib, subject);
    if (!s) return fail("ref_measure_add: no subject '" + subject + "'");
    json m = {{"name", name},
              {"kind", kind},
              {"value", op["value"]},
              {"unit", str_field(op, "unit")},
              {"stage", op.value("stage", 3)},
              {"note", str_field(op, "note")}};
    json prov = provenance_fields(op);
    for (auto& [k, val] : prov.items()) m[k] = val;
    bool replaced = false;
    for (auto& old : (*s)["measurements"]) {
        if (str_field(old, "name") == name) {
            old = m;
            replaced = true;
            break;
        }
    }
    if (!replaced) (*s)["measurements"].push_back(m);
    return ok("measurement " + subject + "/" + name + " stored",
              {{"subject", subject}, {"measurement", m}, {"replaced", replaced}});
}

RefLibResult ref_palette_set_op(Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    if (subject.empty() || !op.contains("colours") || !op["colours"].is_array() ||
        op["colours"].empty())
        return fail("ref_palette_set: subject and non-empty colours array required");
    for (const auto& c : op["colours"]) {
        if (!c.is_array() || c.size() != 3)
            return fail("ref_palette_set: each colour must be [r,g,b]");
        for (const auto& ch : c)
            if (!ch.is_number() || ch.get<double>() < 0.0 || ch.get<double>() > 1.0)
                return fail("ref_palette_set: channels must be numbers in [0,1]");
    }
    json* s = find_subject(scene.reflib, subject);
    if (!s) return fail("ref_palette_set: no subject '" + subject + "'");
    json p = {{"colours", op["colours"]}};
    json prov = provenance_fields(op);
    for (auto& [k, val] : prov.items()) p[k] = val;
    (*s)["palette"] = p;
    return ok("palette stored for '" + subject + "'",
              {{"subject", subject}, {"palette", p}});
}

RefLibResult ref_query_op(const Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    std::string what = lower(str_field(op, "what"));
    if (subject.empty() || what.empty())
        return fail("ref_query: subject and what required "
                    "(view/measurement/palette/subject)");
    const json* s = find_subject(scene.reflib, subject);
    if (!s) return fail("ref_query: no subject '" + subject + "'");
    if (what == "subject") {
        return ok("reference subject index", {{"subject", subject_index(*s)}});
    }
    if (what == "view") {
        std::string view = lower(str_field(op, "view"));
        int stage = op.value("stage", -1);
        for (const auto& v : s->value("views", json::array())) {
            if (str_field(v, "view") == view &&
                (stage < 0 || v.value("stage", 0) == stage)) {
                json out = v;
                // Live integrity: name a missing/changed file instead
                // of handing back a stale path as if it were good.
                std::vector<uint8_t> bytes;
                if (!read_file(str_field(v, "path"), bytes))
                    out["file_status"] = "missing";
                else
                    out["file_status"] =
                        sha256_hex(bytes) == str_field(v, "sha256") ? "ok" : "changed";
                return ok("reference view " + subject + "/" + view,
                          {{"subject", subject}, {"view", out}});
            }
        }
        return fail("ref_query: subject '" + subject + "' has no view '" + view + "'");
    }
    if (what == "measurement") {
        std::string name = str_field(op, "name");
        for (const auto& m : s->value("measurements", json::array()))
            if (str_field(m, "name") == name)
                return ok("measurement " + subject + "/" + name,
                          {{"subject", subject}, {"measurement", m}});
        return fail("ref_query: subject '" + subject +
                    "' has no measurement '" + name + "'");
    }
    if (what == "palette") {
        if (!s->contains("palette") || (*s)["palette"].is_null())
            return fail("ref_query: subject '" + subject + "' has no palette");
        return ok("palette for '" + subject + "'",
                  {{"subject", subject}, {"palette", (*s)["palette"]}});
    }
    return fail("ref_query: what must be view/measurement/palette/subject");
}

RefLibResult ref_list_op(const Scene& scene, const json& op) {
    (void)op;
    json subjects = json::array();
    for (const auto& s : scene.reflib.subjects) subjects.push_back(subject_index(s));
    return ok("reference library index",
              {{"subjects", subjects}, {"count", subjects.size()}});
}

RefLibResult ref_brief_op(const Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    if (subject.empty()) return fail("ref_brief: subject required");
    const json* s = find_subject(scene.reflib, subject);
    if (!s) return fail("ref_brief: no subject '" + subject + "'");
    // The shared brief shape: beauty_critique consumes
    // brief.observations (ratio measurements by name, e.g. "y/x")
    // and brief.palette; the lens cross-section consumes the same
    // observations as profile targets; reference ghost pulls
    // brief.references paths live.
    json observations = json::object();
    json lengths = json::object();
    for (const auto& m : s->value("measurements", json::array())) {
        if (str_field(m, "kind") == "ratio" && m.contains("value") &&
            m["value"].is_number())
            observations[str_field(m, "name")] = m["value"];
        else if (str_field(m, "kind") == "length" && m.contains("value") &&
                 m["value"].is_number())
            lengths[str_field(m, "name")] =
                {{"value", m["value"]}, {"unit", str_field(m, "unit")}};
    }
    json references = json::object();
    for (const auto& v : s->value("views", json::array()))
        references[str_field(v, "view")] = str_field(v, "path");
    json brief = {{"observations", observations},
                  {"lengths", lengths},
                  {"references", references}};
    if (s->contains("palette") && !(*s)["palette"].is_null())
        brief["palette"] = (*s)["palette"]["colours"];
    return ok("brief assembled from reference subject '" + subject + "'",
              {{"subject", subject}, {"brief", brief}});
}

RefLibResult ref_verify_op(const Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    json rows = json::array();
    int ok_count = 0, missing = 0, changed = 0;
    for (const auto& s : scene.reflib.subjects) {
        if (!subject.empty() && str_field(s, "name") != subject) continue;
        for (const auto& v : s.value("views", json::array())) {
            std::vector<uint8_t> bytes;
            std::string status;
            if (!read_file(str_field(v, "path"), bytes)) {
                status = "missing";
                ++missing;
            } else if (sha256_hex(bytes) != str_field(v, "sha256")) {
                status = "changed";
                ++changed;
            } else {
                status = "ok";
                ++ok_count;
            }
            rows.push_back({{"subject", str_field(s, "name")},
                            {"view", str_field(v, "view")},
                            {"stage", v.value("stage", 0)},
                            {"path", str_field(v, "path")},
                            {"status", status}});
        }
    }
    return ok("reference files verified",
              {{"views", rows},
               {"ok", ok_count},
               {"missing", missing},
               {"changed", changed}});
}

RefLibResult ref_remove_op(Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    if (subject.empty()) return fail("ref_remove: subject required");
    std::string view = lower(str_field(op, "view"));
    std::string name = str_field(op, "name");
    auto& subjects = scene.reflib.subjects;
    for (size_t i = 0; i < subjects.size(); ++i) {
        if (str_field(subjects[i], "name") != subject) continue;
        if (view.empty() && name.empty()) {
            subjects.erase(subjects.begin() + static_cast<long>(i));
            return ok("reference subject '" + subject + "' removed",
                      {{"removed", "subject"}, {"subject", subject}});
        }
        json& arr = subjects[i][view.empty() ? "measurements" : "views"];
        std::string key = view.empty() ? "name" : "view";
        std::string want = view.empty() ? name : view;
        for (size_t k = 0; k < arr.size(); ++k) {
            if (str_field(arr[k], key.c_str()) == want) {
                arr.erase(arr.begin() + static_cast<long>(k));
                return ok("removed " + subject + "/" + want,
                          {{"removed", view.empty() ? "measurement" : "view"},
                           {"subject", subject},
                           {"name", want}});
            }
        }
        return fail("ref_remove: subject '" + subject + "' has no '" + want + "'");
    }
    return fail("ref_remove: no subject '" + subject + "'");
}

RefLibResult ref_ocr_status_op(const Scene& scene, const json& op) {
    (void)scene;
    (void)op;
    OcrBackend b = ocr_backend();
    json data = {{"backend", b.available ? "tesseract" : "none"},
                 {"available", b.available},
                 {"path", b.path},
                 {"version", b.version},
                 {"manual_path", "ref_measure_add"}};
    if (!b.available)
        data["note"] = "no OCR backend installed; ref_ocr_ingest will "
                       "refuse by name — use ref_measure_add";
    return ok(b.available ? "OCR backend: " + b.version
                          : "no OCR backend installed",
              data);
}

RefLibResult ref_ocr_ingest_op(Scene& scene, const json& op) {
    std::string subject = str_field(op, "subject");
    std::string path = str_field(op, "path");
    if (subject.empty() || path.empty())
        return fail("ref_ocr_ingest: subject and path required");
    json* s = find_subject(scene.reflib, subject);
    if (!s) return fail("ref_ocr_ingest: no subject '" + subject + "'");
    std::vector<uint8_t> bytes;
    if (!read_file(path, bytes))
        return fail("ref_ocr_ingest: cannot read '" + path + "'");
    OcrBackend b = ocr_backend();
    if (!b.available) {
        RefLibResult r = fail(
            "ref_ocr_ingest: no OCR backend installed (tesseract not "
            "found on PATH); nothing extracted, nothing faked — use "
            "ref_measure_add for structured manual entry");
        r.data = {{"backend", "none"}, {"manual_path", "ref_measure_add"}};
        return r;
    }
    std::string cmd = "tesseract " + shell_quote(path) +
                      " stdout --psm 6 2>/dev/null";
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) return fail("ref_ocr_ingest: failed to run tesseract");
    std::string text;
    char buf[4096];
    while (fgets(buf, sizeof(buf), p)) text += buf;
    int rc = pclose(p);
    if (rc != 0)
        return fail("ref_ocr_ingest: tesseract exited non-zero on '" + path + "'");

    // Dimension labels: "NAME = 12.5 mm", "12.5 mm", "45 deg",
    // ratios "3:2". Every extracted number keeps the raw line it
    // came from in its note, so the agent can audit the extraction
    // against the returned recognised text.
    struct Found {
        std::string name, kind, unit, line;
        double value;
    };
    std::vector<Found> found;
    std::regex labelled(
        R"(([A-Za-z][A-Za-z0-9_ /-]*?)\s*[:=]\s*([0-9]+(?:\.[0-9]+)?)\s*(mm|cm|m|in|ft|deg)?\b)");
    std::regex dimension(
        R"(([0-9]+(?:\.[0-9]+)?)\s*(mm|cm|in|ft|deg)\b)");
    std::regex ratio(R"(\b([0-9]+(?:\.[0-9]+)?)\s*:\s*([0-9]+(?:\.[0-9]+)?)\b)");
    std::set<std::string> seen;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos
                                                ? std::string::npos
                                                : nl - pos);
        pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
        if (line.empty()) continue;
        std::smatch m;
        std::string rest = line;
        bool labelled_hit = false;
        if (std::regex_search(rest, m, labelled) && m[3].matched) {
            std::string name = m[1].str();
            // Trim trailing spaces from the label.
            while (!name.empty() && name.back() == ' ') name.pop_back();
            std::string unit = m[3].str();
            Found f{name, unit == "deg" ? "angle" : "length", unit, line,
                    std::stod(m[2].str())};
            if (seen.insert(f.name + "=" + m[2].str() + unit).second)
                found.push_back(f);
            labelled_hit = true;
        }
        if (!labelled_hit) {
            auto begin = std::sregex_iterator(rest.begin(), rest.end(), dimension);
            for (auto it = begin; it != std::sregex_iterator(); ++it) {
                std::string unit = (*it)[2].str();
                Found f{"dim_" + std::to_string(found.size() + 1),
                        unit == "deg" ? "angle" : "length", unit, line,
                        std::stod((*it)[1].str())};
                if (seen.insert(f.line + (*it)[0].str()).second)
                    found.push_back(f);
            }
        }
        auto rbegin = std::sregex_iterator(rest.begin(), rest.end(), ratio);
        for (auto it = rbegin; it != std::sregex_iterator(); ++it) {
            double denom = std::stod((*it)[2].str());
            if (denom == 0.0) continue;
            Found f{"ratio_" + std::to_string(found.size() + 1), "ratio", "",
                    line, std::stod((*it)[1].str()) / denom};
            if (seen.insert(f.line + (*it)[0].str()).second)
                found.push_back(f);
        }
    }

    bool store = op.value("store", true);
    json extracted = json::array();
    for (const auto& f : found) {
        json m = {{"name", f.name},
                  {"kind", f.kind},
                  {"value", f.value},
                  {"unit", f.unit},
                  {"stage", op.value("stage", 3)},
                  {"source", "ocr:" + b.version},
                  {"licence", str_field(op, "licence")},
                  {"measurer", "tesseract"},
                  {"date", str_field(op, "date")},
                  {"note", "OCR line: " + f.line}};
        extracted.push_back(m);
        if (store) {
            bool replaced = false;
            for (auto& old : (*s)["measurements"]) {
                if (str_field(old, "name") == f.name) {
                    old = m;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) (*s)["measurements"].push_back(m);
        }
    }
    return ok("OCR extracted " + std::to_string(found.size()) +
                  " dimension labels via " + b.version,
              {{"subject", subject},
               {"backend", "tesseract"},
               {"version", b.version},
               {"stored", store},
               {"extracted", extracted},
               {"recognised_text", text}});
}

}  // namespace kiln
