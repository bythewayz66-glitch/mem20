// Family A — Intent compilation (P13 slice 1, v3.0).
//
// A deterministic, rule-based intent compiler. See intent.hpp for what
// this is and what it is not: a documented grammar, no neural model,
// unmapped words reported instead of guessed.

#include "intent.hpp"

#include "p13_registry.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

namespace kiln {
namespace {

IntentResult fail(const std::string& m) { return {false, m, nlohmann::json::object()}; }
IntentResult ok(const std::string& m) { return {true, m, nlohmann::json::object()}; }

std::string lower_copy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool starts_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

std::string cap_first(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

double clamp01(double v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

nlohmann::json vec3j(double x, double y, double z) {
    return nlohmann::json::array({x, y, z});
}

// ---------------------------------------------------------------------------
// Lexicon. Every word the compiler understands is listed here, in one
// place, so the grammar can be audited without reading the parser.
// ---------------------------------------------------------------------------

struct ShapeWord {
    const char* word;
    const char* prim;  // primitive name for `create`
};

const ShapeWord kShapes[] = {
    {"cube", "cube"},   {"cubes", "cube"},   {"box", "cube"},     {"boxes", "cube"},
    {"sphere", "sphere"}, {"spheres", "sphere"}, {"ball", "sphere"}, {"balls", "sphere"},
    {"orb", "sphere"},  {"orbs", "sphere"},
    {"cylinder", "cylinder"}, {"cylinders", "cylinder"},
    {"pillar", "cylinder"}, {"pillars", "cylinder"},
    {"column", "cylinder"}, {"columns", "cylinder"},
    {"tube", "cylinder"}, {"tubes", "cylinder"},
    {"cone", "cone"},   {"cones", "cone"},
    {"torus", "torus"}, {"donut", "torus"},  {"donuts", "torus"},
    {"doughnut", "torus"}, {"doughnuts", "torus"},
    {"ring", "torus"},  {"rings", "torus"},
    {"plane", "plane"}, {"planes", "plane"},
    {"floor", "plane"}, {"floors", "plane"},
    {"ground", "plane"},
};

const char* shape_prim(const std::string& w) {
    for (const auto& s : kShapes)
        if (w == s.word) return s.prim;
    return nullptr;
}

bool is_plural_shape(const std::string& w) {
    static const char* kPlurals[] = {"cubes", "boxes", "spheres", "balls", "orbs",
                                     "cylinders", "pillars", "columns", "tubes",
                                     "cones", "donuts", "doughnuts", "rings",
                                     "planes", "floors"};
    for (const char* p : kPlurals)
        if (w == p) return true;
    return false;
}

struct ColorWord {
    const char* word;
    float r, g, b;  // sRGB, same values as the built-in English intent
};
const ColorWord kColors[] = {
    {"red", 0.82f, 0.18f, 0.14f},   {"orange", 0.90f, 0.45f, 0.16f},
    {"yellow", 0.93f, 0.80f, 0.22f}, {"green", 0.28f, 0.62f, 0.32f},
    {"blue", 0.22f, 0.42f, 0.82f},  {"cyan", 0.22f, 0.72f, 0.78f},
    {"purple", 0.52f, 0.28f, 0.72f}, {"magenta", 0.78f, 0.22f, 0.58f},
    {"pink", 0.90f, 0.48f, 0.62f},  {"white", 0.92f, 0.92f, 0.94f},
    {"black", 0.08f, 0.08f, 0.09f}, {"gray", 0.55f, 0.56f, 0.58f},
    {"grey", 0.55f, 0.56f, 0.58f},  {"gold", 0.83f, 0.65f, 0.22f},
    {"silver", 0.75f, 0.76f, 0.80f}, {"brown", 0.45f, 0.28f, 0.16f},
    {"beige", 0.85f, 0.78f, 0.62f}, {"kiln", 0.88f, 0.42f, 0.18f},
    {"ember", 0.85f, 0.28f, 0.12f},
};

const ColorWord* color_word(const std::string& w) {
    for (const auto& c : kColors)
        if (w == c.word) return &c;
    return nullptr;
}

// Finish words: name -> (roughness, metallic), -1 means "not set".
struct FinishWord {
    const char* word;
    float roughness;
    float metallic;
};
const FinishWord kFinishes[] = {
    {"glossy", 0.10f, -1}, {"shiny", 0.10f, -1}, {"polished", 0.10f, -1},
    {"matte", 0.90f, -1},  {"rough", 1.00f, -1},
    {"metallic", 0.30f, 1.0f}, {"metal", 0.30f, 1.0f},
    {"chrome", 0.05f, 1.0f}, {"smooth", 0.20f, -1},
};

const FinishWord* finish_word(const std::string& w) {
    for (const auto& f : kFinishes)
        if (w == f.word) return &f;
    return nullptr;
}

// Style signatures: name -> palette (colour names), roughness range,
// metallic range, banned shapes. The same table backs intent_style_lock.
struct StyleDef {
    const char* name;
    const char* palette[5];
    float rough_lo, rough_hi;
    float metal_lo, metal_hi;
};
const StyleDef kStyles[] = {
    {"medieval", {"brown", "gray", "gold", "beige", ""}, 0.5f, 1.0f, 0.0f, 0.3f},
    {"modern", {"white", "black", "gray", "silver", ""}, 0.05f, 0.5f, 0.0f, 1.0f},
    {"rustic", {"brown", "beige", "green", "gray", ""}, 0.6f, 1.0f, 0.0f, 0.2f},
    {"industrial", {"gray", "black", "silver", "brown", ""}, 0.2f, 0.8f, 0.3f, 1.0f},
    {"futuristic", {"white", "silver", "blue", "black", ""}, 0.05f, 0.4f, 0.0f, 1.0f},
    {"minimal", {"white", "gray", "black", "", ""}, 0.4f, 0.9f, 0.0f, 0.2f},
};

const StyleDef* style_def(const std::string& name) {
    for (const auto& s : kStyles)
        if (name == s.name) return &s;
    return nullptr;
}

// Words with more than one reading. The parser takes the first reading
// listed; the report names the others.
struct AmbiguousWord {
    const char* word;
    const char* readings[3];  // first is the reading taken
};
const AmbiguousWord kAmbiguous[] = {
    {"ball", {"a sphere (a round object)", "a dance event", ""}},
    {"round", {"a sphere", "a cylinder seen as a disc", ""}},
    {"light", {"a lamp or light source", "pale in colour", "low in weight"}},
    {"bank", {"a building", "a river bank", ""}},
    {"big", {"larger in every dimension", "taller", ""}},
    {"flat", {"a plane", "a thin box", ""}},
    {"ring", {"a torus", "a circular curve", ""}},
};

bool is_filler(const std::string& w) {
    static const char* kFiller[] = {
        "the", "a", "an", "of", "with", "and", "please", "make", "create",
        "build", "model", "asset", "scene", "in", "on", "at", "to", "for",
        "me", "i", "want", "need", "give", "show", "add", "put", "place",
        "spawn", "is", "it", "this", "that", "then", "plus", "or", "by",
        "as", "be", "have", "has", "from", "into", "over", "object",
        "thing", "part", "piece", "sized", "size", "measuring", "meters",
        "metres", "cm", "mm", "please", "kindly", "just", "very", "really",
        // "light" as an adjective is filler: the parser has no
        // light-source primitive, so "a light cube" keeps the cube's
        // own colour and "add a light" is an unmapped word, not a lamp.
        "light",
        // "made" carries no modelling meaning ("a cube made of wood");
        // without it, "made" became an unmapped word next to the real one.
        "made",
    };
    for (const char* f : kFiller)
        if (w == f) return true;
    return false;
}

bool is_count_word(const std::string& w, int& n) {
    static const std::pair<const char*, int> kCounts[] = {
        {"one", 1}, {"two", 2}, {"three", 3}, {"four", 4}, {"five", 5},
        {"six", 6}, {"seven", 7}, {"eight", 8}, {"nine", 9}, {"ten", 10},
        {"eleven", 11}, {"twelve", 12}, {"pair", 2},
    };
    for (const auto& c : kCounts)
        if (w == c.first) {
            n = c.second;
            return true;
        }
    return false;
}

// A number token: digits, optional decimal, optional unit suffix.
// Returns metres, or -1 when the token is not a number.
double number_metres(const std::string& w) {
    if (w.empty() || !(std::isdigit(static_cast<unsigned char>(w[0])) || w[0] == '.')) return -1;
    size_t i = 0;
    while (i < w.size() &&
           (std::isdigit(static_cast<unsigned char>(w[i])) || w[i] == '.'))
        ++i;
    if (i == 0) return -1;
    double v = 0;
    try {
        v = std::stod(w.substr(0, i));
    } catch (...) {
        return -1;
    }
    std::string unit = w.substr(i);
    if (unit.empty() || unit == "m") return v;
    if (unit == "cm") return v / 100.0;
    if (unit == "mm") return v / 1000.0;
    return -1;
}

// ---------------------------------------------------------------------------
// Tokenizer: lowercase, punctuation to spaces (a '.' between digits
// survives, so "1.5" stays one token), split on whitespace.
// ---------------------------------------------------------------------------

std::vector<std::string> tokenize(const std::string& brief) {
    std::string s = lower_copy(brief);
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (std::isalnum(c)) continue;
        if (s[i] == '.' && i > 0 && i + 1 < s.size() &&
            std::isdigit(static_cast<unsigned char>(s[i - 1])) &&
            std::isdigit(static_cast<unsigned char>(s[i + 1])))
            continue;
        s[i] = ' ';
    }
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == ' ') {
            if (!cur.empty()) {
                while (!cur.empty() && cur.back() == '.') cur.pop_back();
                if (!cur.empty()) out.push_back(cur);
                cur.clear();
            }
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) {
        while (!cur.empty() && cur.back() == '.') cur.pop_back();
        if (!cur.empty()) out.push_back(cur);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Parser state: one object clause under construction, plus the spec being
// assembled. Adjectives before a shape attach to it; adjectives after a
// shape attach to the next shape in the same segment, or to the shape
// itself when it is the last one.
// ---------------------------------------------------------------------------

struct ObjBuild {
    std::string shape;  // primitive name
    std::string shape_word;
    int count = 1;
    bool count_given = false;
    double size[3] = {1, 1, 1};
    bool size_given = false;
    bool has_color = false;
    std::string color_name;
    double color[3] = {0.72, 0.73, 0.76};
    bool has_roughness = false;
    double roughness = 0.45;
    bool has_metallic = false;
    double metallic = 0.0;
    bool rounded = false;
    std::string placement = "row";  // row | ground | next_to | above | under | centered
    std::string placement_target;   // shape word of the target object
};

struct ParseWork {
    std::vector<nlohmann::json> clauses;
    std::vector<std::string> assumptions;
    std::vector<std::string> unmapped;
    bool ground = false;
    std::string style;
    std::vector<ObjBuild> objects;
};

void add_assumption(ParseWork& w, const std::string& a) {
    if (std::find(w.assumptions.begin(), w.assumptions.end(), a) == w.assumptions.end())
        w.assumptions.push_back(a);
}

void add_unmapped(ParseWork& w, const std::string& t) {
    if (std::find(w.unmapped.begin(), w.unmapped.end(), t) == w.unmapped.end())
        w.unmapped.push_back(t);
}

// Apply one size adjective to an object under construction.
void apply_size_word(ObjBuild& o, const std::string& w) {
    if (w == "big" || w == "large" || w == "huge") {
        o.size[0] *= 2;
        o.size[1] *= 2;
        o.size[2] *= 2;
        o.size_given = true;
    } else if (w == "small" || w == "tiny" || w == "little") {
        o.size[0] *= 0.5;
        o.size[1] *= 0.5;
        o.size[2] *= 0.5;
        o.size_given = true;
    } else if (w == "tall") {
        o.size[1] *= 2;
        o.size_given = true;
    } else if (w == "short") {
        o.size[1] *= 0.5;
        o.size_given = true;
    } else if (w == "wide") {
        o.size[0] *= 2;
        o.size[2] *= 2;
        o.size_given = true;
    } else if (w == "narrow") {
        o.size[0] *= 0.5;
        o.size[2] *= 0.5;
        o.size_given = true;
    } else if (w == "long") {
        o.size[0] *= 2;
        o.size_given = true;
    } else if (w == "flat") {
        // "flat" thins the height to a quarter; a plane is already flat,
        // so the reading only matters for solid shapes.
        o.size[1] *= 0.25;
        o.size_given = true;
    }
}

bool is_size_word(const std::string& w) {
    static const char* k[] = {"big", "large", "huge", "small", "tiny", "little",
                              "tall", "short", "wide", "narrow", "long", "flat"};
    for (const char* s : k)
        if (w == s) return true;
    return false;
}

// Parse one segment (tokens between "and"/","/"with"/"plus"/"then").
// Attribute windows: tokens before the first shape attach to it, tokens
// between two shapes attach to the following shape, tokens after the
// last shape attach to it.
void parse_segment(const std::vector<std::string>& toks, ParseWork& w) {
    // Placement phrases are extracted before this call; the tokens here
    // are plain words.
    std::vector<int> shape_at;
    for (size_t i = 0; i < toks.size(); ++i)
        if (shape_prim(toks[i])) shape_at.push_back(static_cast<int>(i));
    if (shape_at.empty()) {
        // No shape: adjectives/numbers belong to the previous object, if
        // any; anything else is style, a negative, or unmapped.
        for (size_t i = 0; i < toks.size(); ++i) {
            const std::string& t = toks[i];
            if (style_def(t)) {
                if (w.style.empty()) {
                    w.style = t;
                } else if (w.style != t) {
                    add_assumption(w, "multiple styles named; using '" + w.style + "'");
                }
                continue;
            }
            if (!w.objects.empty()) {
                ObjBuild& o = w.objects.back();
                if (is_size_word(t)) {
                    apply_size_word(o, t);
                    continue;
                }
                double num = number_metres(t);
                if (num > 0) {
                    o.size[0] = o.size[1] = o.size[2] = num;
                    o.size_given = true;
                    continue;
                }
                if (const ColorWord* c = color_word(t)) {
                    o.has_color = true;
                    o.color_name = t;
                    o.color[0] = c->r;
                    o.color[1] = c->g;
                    o.color[2] = c->b;
                    continue;
                }
                if (const FinishWord* f = finish_word(t)) {
                    if (f->roughness >= 0) {
                        o.has_roughness = true;
                        o.roughness = f->roughness;
                    }
                    if (f->metallic >= 0) {
                        o.has_metallic = true;
                        o.metallic = f->metallic;
                    }
                    continue;
                }
                if (t == "rounded" || t == "round") {
                    // "round" reads as rounded edges, not as a sphere;
                    // the ambiguity report names the other reading.
                    o.rounded = true;
                    continue;
                }
            }
            if (!is_filler(t)) add_unmapped(w, t);
        }
        return;
    }
    // One object per shape word, in order.
    for (size_t si = 0; si < shape_at.size(); ++si) {
        int start = shape_at[si];
        // Tokens before this shape (from the previous shape, or the
        // segment start) belong to this shape, except the previous
        // shape word itself.
        int attr_from = si == 0 ? 0 : shape_at[si - 1] + 1;
        int attr_to = si + 1 < shape_at.size() ? shape_at[si + 1]
                                               : static_cast<int>(toks.size());
        // An attribute token applies only to its NEAREST shape word:
        // the window above overlaps the next shape's attributes
        // ("a red cube next to a blue sphere" puts "blue" inside the
        // cube's window). Without this, the cube came out blue. Ties
        // go to the following shape — English attributes are
        // pre-nominal ("blue sphere"), not post-nominal.
        auto nearest_shape = [&](int idx) {
            size_t best = si;
            int bestd = std::abs(idx - start);
            for (size_t sj = 0; sj < shape_at.size(); ++sj) {
                int d = std::abs(idx - shape_at[sj]);
                if (d < bestd || (d == bestd && shape_at[sj] > idx)) {
                    best = sj;
                    bestd = d;
                }
            }
            return best;
        };
        ObjBuild o;
        o.shape = shape_prim(toks[start]);
        o.shape_word = toks[start];
        // Walk the attribute window, skipping the shape word itself.
        for (int i = attr_from; i < attr_to; ++i) {
            if (i == start) continue;
            if (nearest_shape(i) != si) continue;
            const std::string& t = toks[i];
            if (t == "a" || t == "an") {
                // An article is a weak count signal: it must not
                // overwrite an explicit number ("three cubes in a
                // row" came out as one cube because the trailing "a"
                // from "in a row" reset the count to 1).
                if (!o.count_given) {
                    o.count = 1;
                    o.count_given = true;
                }
                continue;
            }
            int n = 0;
            if (is_count_word(t, n)) {
                o.count = n;
                o.count_given = true;
                continue;
            }
            if (t == "several" || t == "few") {
                o.count = 3;
                o.count_given = true;
                add_assumption(w, "'several'/'few' taken as 3");
                continue;
            }
            if (t == "many") {
                o.count = 5;
                o.count_given = true;
                add_assumption(w, "'many' taken as 5");
                continue;
            }
            if (t == "pair") {
                o.count = 2;
                o.count_given = true;
                continue;
            }
            if (is_size_word(t)) {
                apply_size_word(o, t);
                continue;
            }
            double num = number_metres(t);
            if (num > 0) {
                o.size[0] = o.size[1] = o.size[2] = num;
                o.size_given = true;
                continue;
            }
            if (const ColorWord* c = color_word(t)) {
                o.has_color = true;
                o.color_name = t;
                o.color[0] = c->r;
                o.color[1] = c->g;
                o.color[2] = c->b;
                continue;
            }
            if (const FinishWord* f = finish_word(t)) {
                if (f->roughness >= 0) {
                    o.has_roughness = true;
                    o.roughness = f->roughness;
                }
                if (f->metallic >= 0) {
                    o.has_metallic = true;
                    o.metallic = f->metallic;
                }
                continue;
            }
            if (t == "rounded" || t == "round") {
                o.rounded = true;
                continue;
            }
            if (style_def(t)) {
                if (w.style.empty()) {
                    w.style = t;
                } else if (w.style != t) {
                    add_assumption(w, "multiple styles named; using '" + w.style + "'");
                }
                continue;
            }
            if (!is_filler(t)) add_unmapped(w, t);
        }
        if (is_plural_shape(toks[start]) && !o.count_given) {
            o.count = 2;
            o.count_given = true;
            add_assumption(w, "plural '" + toks[start] + "' without a number taken as 2");
        }
        // "ground"/"floor" as a bare object word means a ground plane.
        if (o.shape == "plane" && (o.shape_word == "ground" || o.shape_word == "floor"))
            w.ground = true;
        w.objects.push_back(o);
    }
}

// ---------------------------------------------------------------------------
// Placement phrases. Extracted from the token stream before segmentation:
// "on the ground", "next to X", "above X", "under X", "behind X",
// "in front of X", "centered". The preposition tokens are removed; the
// target shape token stays, so the target object is still built. The
// placement attaches to the most recent shape before the phrase.
// ---------------------------------------------------------------------------

// A placement mark is (attach key, mark): the attach key is
// "<shape word>#<occurrence>" — "cube#2" is the second cube in the
// brief — so a placement phrase attaches to the right object when the
// same shape is named twice. The mark is "ground", "centered", or
// "<type>:<target shape word>".
std::vector<std::string> extract_placements(std::vector<std::string> toks,
                                            std::vector<std::pair<std::string, std::string>>& marks,
                                            bool& ground) {
    std::vector<std::string> out;
    std::string last_key;
    std::map<std::string, int> seen;
    auto note_shape = [&](const std::string& w) {
        int n = ++seen[w];
        last_key = w + "#" + std::to_string(n);
    };
    auto is_target_shape = [](const std::string& t) { return shape_prim(t) != nullptr; };
    for (size_t i = 0; i < toks.size(); ++i) {
        const std::string& t = toks[i];
        // "on the ground" / "on the floor"
        if (t == "on" && i + 2 < toks.size() && toks[i + 1] == "the" &&
            (toks[i + 2] == "ground" || toks[i + 2] == "floor")) {
            ground = true;
            marks.push_back({last_key, "ground"});
            i += 2;
            continue;
        }
        // "in a row": a layout phrase, consumed with no mark — a row
        // is the default layout, so there is nothing to record. Left
        // in the stream, "row" became an unmapped word and asked the
        // user "what shape is 'row'?".
        if (t == "in" && i + 2 < toks.size() && toks[i + 1] == "a" && toks[i + 2] == "row") {
            i += 2;
            continue;
        }
        // The target of a placement phrase is rarely the very next
        // token: "next to a blue sphere" puts an article and a colour
        // between the preposition and the shape. Skip articles and
        // attribute words (colours, sizes, finishes, numbers) to find
        // the target shape, and re-emit the skipped tokens so the
        // target keeps its attributes. Without the skip, "next to a
        // blue sphere" matched nothing and "next" became an unmapped
        // word while the sphere lost its colour.
        auto find_target = [&](size_t from) -> size_t {
            size_t j = from;
            while (j < toks.size()) {
                const std::string& u = toks[j];
                int dummy = 0;
                if (u == "a" || u == "an" || u == "the" || is_size_word(u) ||
                    color_word(u) || finish_word(u) || is_count_word(u, dummy) ||
                    number_metres(u) > 0) {
                    ++j;
                    continue;
                }
                break;
            }
            return (j < toks.size() && is_target_shape(toks[j])) ? j : std::string::npos;
        };
        // "in front of X"
        if (t == "in" && i + 3 < toks.size() && toks[i + 1] == "front" && toks[i + 2] == "of") {
            size_t j = find_target(i + 3);
            if (j != std::string::npos) {
                marks.push_back({last_key, "front:" + toks[j]});
                for (size_t k = i + 3; k <= j; ++k) {
                    out.push_back(toks[k]);
                    if (k == j) note_shape(toks[k]);
                }
                i = j;  // the loop's ++i moves past the target
                continue;
            }
        }
        // "next to X" / "beside X" / "above X" / "under X" / "below X" / "behind X"
        if ((t == "next" && i + 2 < toks.size() && toks[i + 1] == "to") ||
            (t == "beside" || t == "above" || t == "under" || t == "below" || t == "behind")) {
            size_t from = t == "next" ? i + 2 : i + 1;
            size_t j = find_target(from);
            if (j != std::string::npos) {
                std::string target = toks[j];
                // The placement vocabulary says "next_to"; the brief
                // says "next to". Normalise here so the plan builder
                // and the evaluator see one spelling.
                std::string type = t == "next" ? "next_to" : t;
                marks.push_back({last_key, type + ":" + target});
                // Re-emit the skipped attributes and the target shape
                // token, so the target still becomes an object with
                // its attributes.
                for (size_t k = from; k <= j; ++k) {
                    out.push_back(toks[k]);
                    if (k == j) note_shape(toks[k]);
                }
                i = j;  // the loop's ++i moves past the target
                continue;
            }
        }
        // "centered" / "in the center" / "at the center"
        if (t == "centered" ||
            ((t == "in" || t == "at") && i + 2 < toks.size() && toks[i + 1] == "the" &&
             toks[i + 2] == "center")) {
            marks.push_back({last_key, "centered"});
            if (t != "centered") i += 2;
            continue;
        }
        if (shape_prim(t)) note_shape(t);
        out.push_back(t);
    }
    return out;
}

// ---------------------------------------------------------------------------
// Negatives: "no X", "not X", "avoid X", "without X", "never X" where X is
// a shape, a finish, a colour, "metal", or "sharp edges".
// ---------------------------------------------------------------------------

// Negatives are extracted AND consumed: the phrase tokens are removed
// from the stream, so a forbidden shape is never also built as an
// object. "a cube, no cylinders" used to build both a Cube and a
// Cylinder, because "cylinders" stayed in the stream as a shape word.
// The trigger may carry attributes before its target ("no red
// cylinders" bans the cylinder, not the colour red).
std::vector<std::string> extract_negatives(std::vector<std::string> toks, ParseWork& w) {
    static const char* kTriggers[] = {"no", "not", "avoid", "without", "never"};
    std::vector<std::string> out;
    auto record = [&](nlohmann::json neg) {
        bool dup = false;
        for (const auto& c : w.clauses)
            if (c.value("kind", "") == "negative" && c.value("target", "") == neg["target"])
                dup = true;
        if (!dup) w.clauses.push_back(neg);
    };
    auto skippable = [](const std::string& u) {
        int dummy = 0;
        return u == "a" || u == "an" || u == "the" || is_size_word(u) || color_word(u) ||
               finish_word(u) || is_count_word(u, dummy) || number_metres(u) > 0;
    };
    for (size_t i = 0; i < toks.size();) {
        bool trig = false;
        for (const char* k : kTriggers)
            if (toks[i] == k) trig = true;
        if (!trig || i + 1 >= toks.size()) {
            out.push_back(toks[i]);
            ++i;
            continue;
        }
        const std::string& nxt = toks[i + 1];
        nlohmann::json neg = nlohmann::json::object();
        neg["kind"] = "negative";
        if (nxt == "sharp" && i + 2 < toks.size() && toks[i + 2] == "edges") {
            neg["target"] = "sharp_edges";
            neg["target_kind"] = "edge";
            neg["text"] = "no sharp edges";
            record(neg);
            i += 3;
            continue;
        }
        // A shape word after optional articles/attributes: "no red
        // cylinders" bans the cylinder.
        size_t j = i + 1;
        while (j < toks.size() && skippable(toks[j])) ++j;
        if (j < toks.size() && shape_prim(toks[j])) {
            neg["target"] = shape_prim(toks[j]);
            neg["target_kind"] = "shape";
            std::string text;
            for (size_t k = i; k <= j; ++k) {
                if (!text.empty()) text += " ";
                text += toks[k];
            }
            neg["text"] = text;
            record(neg);
            i = j + 1;
            continue;
        }
        if (finish_word(nxt) || nxt == "metal") {
            neg["target"] = nxt == "metal" ? "metallic" : nxt;
            neg["target_kind"] = "finish";
            neg["text"] = toks[i] + " " + nxt;
            record(neg);
            i += 2;
            continue;
        }
        if (color_word(nxt)) {
            neg["target"] = nxt;
            neg["target_kind"] = "color";
            neg["text"] = toks[i] + " " + nxt;
            record(neg);
            i += 2;
            continue;
        }
        // Trigger with no recognised target: leave it in the stream so
        // it becomes an unmapped word, not a silent drop.
        out.push_back(toks[i]);
        ++i;
    }
    return out;
}

// ---------------------------------------------------------------------------
// Blocking questions: only the ones that stop a build. A missing size is
// not blocking (default 1 m, recorded as an assumption); a missing object,
// an unmapped word, a conflict, or an unknown style is.
// ---------------------------------------------------------------------------

std::vector<std::string> blocking_questions(const ParseWork& w) {
    std::vector<std::string> q;
    if (w.objects.empty() && w.style.empty()) {
        q.push_back("What should I build? Name a shape: cube, sphere, cylinder, cone, torus or plane.");
        return q;
    }
    for (const auto& u : w.unmapped) {
        q.push_back("What shape is '" + u +
                    "'? I can build cube, sphere, cylinder, cone, torus or plane.");
    }
    // Conflicts: a finish asked for and banned at once.
    std::set<std::string> banned_finish;
    std::set<std::string> wanted_finish;
    for (const auto& c : w.clauses)
        if (c.value("kind", "") == "negative" && c.value("target_kind", "") == "finish")
            banned_finish.insert(c.value("target", ""));
    for (const auto& o : w.objects) {
        if (o.has_metallic && o.metallic > 0.5) wanted_finish.insert("metallic");
        if (o.has_roughness && o.roughness < 0.2) wanted_finish.insert("glossy");
    }
    for (const auto& f : wanted_finish)
        if (banned_finish.count(f))
            q.push_back("The brief asks for '" + f +
                        "' and also says no " + f + " — which one should I build?");
    return q;
}

double completeness_score(const ParseWork& w, std::vector<std::string>& present,
                          std::vector<std::string>& missing) {
    // Five categories that make a brief buildable without guessing.
    bool has_object = !w.objects.empty();
    bool has_size = false;
    bool has_count = false;
    bool has_color = false;
    bool has_placement = w.ground;
    for (const auto& o : w.objects) {
        if (o.size_given) has_size = true;
        if (o.count_given) has_count = true;
        if (o.has_color) has_color = true;
        if (o.placement != "row") has_placement = true;
    }
    const std::pair<const char*, bool> cats[] = {
        {"object", has_object}, {"size", has_size}, {"count", has_count},
        {"color", has_color}, {"placement", has_placement},
    };
    int got = 0;
    for (const auto& c : cats) {
        if (c.second) {
            ++got;
            present.push_back(c.first);
        } else {
            missing.push_back(c.first);
        }
    }
    return static_cast<double>(got) / 5.0;
}

}  // namespace

// ---------------------------------------------------------------------------
// Public entry points.
// ---------------------------------------------------------------------------

nlohmann::json intent_parse_brief(const std::string& brief) {
    std::vector<std::string> toks = tokenize(brief);
    std::vector<std::pair<std::string, std::string>> marks;
    bool ground = false;
    toks = extract_placements(toks, marks, ground);
    ParseWork w;
    w.ground = ground;
    toks = extract_negatives(toks, w);
    // Split into segments on and/,/with/plus/then.
    std::vector<std::string> seg;
    auto flush = [&]() {
        if (!seg.empty()) {
            parse_segment(seg, w);
            seg.clear();
        }
    };
    for (const auto& t : toks) {
        if (t == "and" || t == "with" || t == "plus" || t == "then") {
            flush();
        } else {
            seg.push_back(t);
        }
    }
    flush();
    // Apply placement marks: each mark names the shape word and
    // occurrence it attaches to ("cube#2" = the second cube); find that
    // object in brief order.
    for (const auto& m : marks) {
        const std::string& key = m.first;
        const std::string& mark = m.second;
        if (key.empty()) continue;
        size_t hash = key.find('#');
        if (hash == std::string::npos) continue;
        std::string word = key.substr(0, hash);
        int want = 0;
        try {
            want = std::stoi(key.substr(hash + 1)) - 1;
        } catch (...) {
            continue;
        }
        int seen = -1;
        for (auto& o : w.objects) {
            if (o.shape_word != word) continue;
            if (++seen != want) continue;
            if (mark == "ground") {
                o.placement = "ground";
            } else if (mark == "centered") {
                o.placement = "centered";
            } else {
                size_t colon = mark.find(':');
                if (colon != std::string::npos) {
                    o.placement = mark.substr(0, colon);
                    o.placement_target = mark.substr(colon + 1);
                }
            }
            break;
        }
    }
    // Default assumptions: size 1 m when nothing said it, row layout when
    // nothing placed it.
    for (const auto& o : w.objects) {
        if (!o.size_given)
            add_assumption(w, "no size given for the " + o.shape + "; using 1 m");
        if (o.rounded)
            add_assumption(w, "rounded edges requested on the " + o.shape +
                              "; the plan builds a plain primitive — apply solid_fillet "
                              "after converting to a solid if rounding is required");
    }
    if (w.objects.size() > 1)
        add_assumption(w, "no explicit layout; objects are placed in a row with a 0.2 m gap");
    if (w.ground)
        add_assumption(w, "a ground plane is added first (12 m square)");

    nlohmann::json spec = nlohmann::json::object();
    spec["brief"] = brief;
    spec["ground"] = w.ground;
    nlohmann::json clauses = nlohmann::json::array();
    // Object clauses first, in brief order, then negatives, then style.
    {
        std::map<std::string, int> seen;
        for (const auto& o : w.objects) {
            std::string base = cap_first(o.shape);
            int k = seen[base]++;
            std::string name = k == 0 ? base : base + "_" + std::to_string(k + 1);
            nlohmann::json c = nlohmann::json::object();
            c["kind"] = "object";
            c["shape"] = o.shape;
            c["shape_word"] = o.shape_word;
            c["name"] = name;
            c["count"] = o.count;
            c["count_given"] = o.count_given;
            c["size"] = vec3j(o.size[0], o.size[1], o.size[2]);
            c["size_given"] = o.size_given;
            c["color"] = o.has_color ? vec3j(o.color[0], o.color[1], o.color[2])
                                     : nlohmann::json(nullptr);
            c["color_name"] = o.has_color ? o.color_name : std::string("");
            c["roughness"] = o.has_roughness ? nlohmann::json(o.roughness) : nlohmann::json(nullptr);
            c["metallic"] = o.has_metallic ? nlohmann::json(o.metallic) : nlohmann::json(nullptr);
            c["rounded"] = o.rounded;
            c["placement"] = {{"type", o.placement}, {"target", o.placement_target}};
            clauses.push_back(c);
        }
    }
    for (const auto& c : w.clauses) clauses.push_back(c);
    if (!w.style.empty()) {
        nlohmann::json c = nlohmann::json::object();
        c["kind"] = "style";
        c["style"] = w.style;
        clauses.push_back(c);
    }
    spec["clauses"] = std::move(clauses);
    spec["assumptions"] = w.assumptions;
    spec["unmapped"] = w.unmapped;
    std::vector<std::string> qs = blocking_questions(w);
    spec["questions"] = qs;
    std::vector<std::string> present, missing;
    double score = completeness_score(w, present, missing);
    spec["completeness"] = {{"score", score}, {"present", present}, {"missing", missing}};
    return spec;
}

// ---------------------------------------------------------------------------
// Plan builder: spec -> executable op steps. Every step is a real op dict
// the engine can run (create / light_add); nothing in a plan is a
// placeholder. A step that cannot be built is not emitted — the reason
// is recorded as an assumption instead.
// ---------------------------------------------------------------------------

struct Placed {
    std::string name;
    std::string shape;
    double size[3];
    double center[3];
};

nlohmann::json intent_plan_from_spec(const Scene& scene, const nlohmann::json& spec) {
    nlohmann::json plan = nlohmann::json::object();
    nlohmann::json steps = nlohmann::json::array();
    nlohmann::json objects = nlohmann::json::array();
    std::vector<std::string> assumptions;
    for (const auto& a : spec.value("assumptions", nlohmann::json::array()))
        assumptions.push_back(a.get<std::string>());
    std::set<std::string> used;
    for (const auto& n : scene.nodes) used.insert(n.name);
    auto unique_plan_name = [&](const std::string& base) {
        if (!used.count(base)) {
            used.insert(base);
            return base;
        }
        for (int k = 2;; ++k) {
            std::string cand = base + "_" + std::to_string(k);
            if (!used.count(cand)) {
                used.insert(cand);
                return cand;
            }
        }
    };

    std::vector<Placed> placed;
    double cursor = 0;  // row layout cursor along x
    auto place_on_row = [&](double sx, double sy) {
        double x = cursor + sx / 2.0;
        cursor += sx + 0.2;
        return std::array<double, 3>{x, sy / 2.0, 0.0};
    };
    auto find_placed = [&](const std::string& shape) -> const Placed* {
        for (const auto& p : placed)
            if (p.shape == shape) return &p;
        return nullptr;
    };

    // The ground plane: 12 m square, or the size the brief gave the
    // ground clause ("a 5m ground" makes a 5 m ground).
    double ground_size = 12;
    for (const auto& c : spec.value("clauses", nlohmann::json::array())) {
        if (c.value("kind", "") == "object" &&
            (c.value("shape_word", "") == "ground" || c.value("shape_word", "") == "floor") &&
            c.value("size_given", false) && c.contains("size") && c["size"].is_array() &&
            c["size"].size() >= 1)
            ground_size = c["size"][0].get<double>();
    }
    if (spec.value("ground", false)) {
        nlohmann::json step = {{"op", "create"},
                               {"primitive", "plane"},
                               {"name", unique_plan_name("Ground")},
                               {"size", vec3j(ground_size, 1, ground_size)},
                               {"translation", vec3j(0, 0, 0)},
                               {"albedo", vec3j(0.42, 0.43, 0.45)},
                               {"intent_clause", "Ground"}};
        steps.push_back(step);
        placed.push_back({"Ground", "plane", {ground_size, 1, ground_size}, {0, 0, 0}});
    }

    // Build order: an object placed relative to another object is built
    // after its anchor. "a cube next to a sphere" places the sphere
    // first (the anchor), then the cube next to it — otherwise the
    // cube's target is not built yet and it falls back to a row, which
    // is not what the brief said. Kahn's algorithm, stable in brief
    // order among ready objects; a placement cycle (each object placed
    // relative to the other) falls back to brief order with an
    // assumption instead of building nothing.
    // NOTE: take the clauses by reference, not through value() — value()
    // returns a copy, and pointers into that copy dangle the moment the
    // building loop ends. (That exact mistake crashed the engine here.)
    static const nlohmann::json kEmptyClauses = nlohmann::json::array();
    const nlohmann::json& clauses =
        spec.contains("clauses") && spec["clauses"].is_array() ? spec["clauses"] : kEmptyClauses;
    std::vector<const nlohmann::json*> objs;
    for (const auto& c : clauses) {
        if (c.value("kind", "") != "object") continue;
        if (c.value("shape_word", "") == "ground" || c.value("shape_word", "") == "floor")
            continue;  // the ground plane above IS this clause
        objs.push_back(&c);
    }
    auto anchor_of = [&](const nlohmann::json* o) -> const nlohmann::json* {
        std::string ptype = o->value("placement", nlohmann::json::object()).value("type", "row");
        std::string target = o->value("placement", nlohmann::json::object()).value("target", "");
        if (target.empty()) return nullptr;
        if (ptype != "next_to" && ptype != "beside" && ptype != "above" && ptype != "under" &&
            ptype != "below" && ptype != "front" && ptype != "behind")
            return nullptr;
        for (const auto* q : objs)
            if (q->value("shape", "") == target) return q;  // first clause of that shape
        return nullptr;
    };
    std::vector<const nlohmann::json*> ordered;
    {
        std::set<const nlohmann::json*> done;
        while (ordered.size() < objs.size()) {
            bool progressed = false;
            for (const auto* o : objs) {
                if (done.count(o)) continue;
                const nlohmann::json* a = anchor_of(o);
                if (a && !done.count(a)) continue;
                ordered.push_back(o);
                done.insert(o);
                progressed = true;
            }
            if (!progressed) {
                assumptions.push_back("placement cycle: objects placed relative to each other; "
                                      "building the rest in brief order");
                for (const auto* o : objs)
                    if (!done.count(o)) {
                        ordered.push_back(o);
                        done.insert(o);
                    }
            }
        }
    }

    for (const auto* cp : ordered) {
        const nlohmann::json& c = *cp;
        std::string shape = c.value("shape", "cube");
        std::string base_name = c.value("name", cap_first(shape));
        double size[3] = {1, 1, 1};
        if (c.contains("size") && c["size"].is_array() && c["size"].size() >= 3) {
            size[0] = c["size"][0].get<double>();
            size[1] = c["size"][1].get<double>();
            size[2] = c["size"][2].get<double>();
        }
        int count = c.value("count", 1);
        if (count < 1) count = 1;
        std::string placement = c.value("placement", nlohmann::json::object()).value("type", "row");
        std::string target = c.value("placement", nlohmann::json::object()).value("target", "");
        for (int inst = 0; inst < count; ++inst) {
            std::string name = inst == 0 ? unique_plan_name(base_name)
                                         : unique_plan_name(base_name + "_" + std::to_string(inst + 1));
            std::array<double, 3> at = {0, size[1] / 2.0, 0};
            if (placement == "ground" || placement == "centered") {
                at = {0, size[1] / 2.0, 0};
            } else if (placement == "next_to" || placement == "beside") {
                const Placed* t = find_placed(target);
                if (t) {
                    at = {t->center[0] + t->size[0] / 2.0 + 0.1 + size[0] / 2.0, size[1] / 2.0,
                          t->center[2]};
                } else {
                    at = place_on_row(size[0], size[1]);
                    assumptions.push_back("placement target '" + target + "' for " + name +
                                          " was not built yet; placed in a row");
                }
            } else if (placement == "above") {
                const Placed* t = find_placed(target);
                if (t) {
                    at = {t->center[0], t->center[1] + t->size[1] / 2.0 + size[1] / 2.0,
                          t->center[2]};
                } else {
                    at = place_on_row(size[0], size[1]);
                    assumptions.push_back("placement target '" + target + "' for " + name +
                                          " was not built yet; placed in a row");
                }
            } else if (placement == "under" || placement == "below") {
                const Placed* t = find_placed(target);
                if (t) {
                    at = {t->center[0], t->center[1] - t->size[1] / 2.0 - size[1] / 2.0,
                          t->center[2]};
                } else {
                    at = place_on_row(size[0], size[1]);
                    assumptions.push_back("placement target '" + target + "' for " + name +
                                          " was not built yet; placed in a row");
                }
            } else if (placement == "front") {
                const Placed* t = find_placed(target);
                if (t) {
                    at = {t->center[0], size[1] / 2.0,
                          t->center[2] + t->size[2] / 2.0 + 0.1 + size[2] / 2.0};
                } else {
                    at = place_on_row(size[0], size[1]);
                    assumptions.push_back("placement target '" + target + "' for " + name +
                                          " was not built yet; placed in a row");
                }
            } else if (placement == "behind") {
                const Placed* t = find_placed(target);
                if (t) {
                    at = {t->center[0], size[1] / 2.0,
                          t->center[2] - t->size[2] / 2.0 - 0.1 - size[2] / 2.0};
                } else {
                    at = place_on_row(size[0], size[1]);
                    assumptions.push_back("placement target '" + target + "' for " + name +
                                          " was not built yet; placed in a row");
                }
            } else {
                at = place_on_row(size[0], size[1]);
            }
            double sx = size[0], sy = size[1], sz = size[2];
            if (shape == "plane") {
                // A plane is flat in XZ; the create op copies size.x into
                // size.z when size.z is 1, so the plan states it plainly.
                sx = std::max(size[0], size[2]);
                sz = sx;
                sy = 1;
            }
            nlohmann::json step = {{"op", "create"},
                                   {"primitive", shape},
                                   {"name", name},
                                   {"size", vec3j(sx, sy, sz)},
                                   {"translation", vec3j(at[0], at[1], at[2])},
                                   {"intent_clause", base_name}};
            if (!c["color"].is_null()) {
                step["albedo"] = c["color"];
            }
            if (!c["roughness"].is_null()) step["roughness"] = c["roughness"];
            if (!c["metallic"].is_null()) step["metallic"] = c["metallic"];
            steps.push_back(step);
            placed.push_back({name, shape, {sx, sy, sz}, {at[0], at[1], at[2]}});
            objects.push_back({{"name", name},
                               {"shape", shape},
                               {"size", vec3j(sx, sy, sz)},
                               {"translation", vec3j(at[0], at[1], at[2])}});
        }
    }
    plan["steps"] = std::move(steps);
    plan["objects"] = std::move(objects);
    plan["assumptions"] = assumptions;
    plan["unmapped"] = spec.value("unmapped", nlohmann::json::array());
    return plan;
}

// ---------------------------------------------------------------------------
// Conformance: checks from a spec + plan, evaluated against the live scene.
// A check is one measurable claim; the score is 0..1 with the measured
// value attached, so a failure names the number that failed.
// ---------------------------------------------------------------------------

namespace {

void mesh_bounds(const Mesh& m, double lo[3], double hi[3]) {
    for (int a = 0; a < 3; ++a) {
        lo[a] = 1e30;
        hi[a] = -1e30;
    }
    for (const auto& p : m.positions) {
        lo[0] = std::min(lo[0], static_cast<double>(p.x));
        hi[0] = std::max(hi[0], static_cast<double>(p.x));
        lo[1] = std::min(lo[1], static_cast<double>(p.y));
        hi[1] = std::max(hi[1], static_cast<double>(p.y));
        lo[2] = std::min(lo[2], static_cast<double>(p.z));
        hi[2] = std::max(hi[2], static_cast<double>(p.z));
    }
}

const Node* find_mesh_node(const Scene& s, const std::string& name) {
    const Node* exact = s.node_by_name(name);
    if (exact && exact->type == NodeType::Mesh) return exact;
    // The plan asked for "Cube" and the scene uniquified it to "Cube_2"
    // because a Cube already existed: a name-prefix match is the same
    // asset, and the check says so in its reason.
    for (const auto& n : s.nodes)
        if (n.type == NodeType::Mesh && starts_with(n.name, name)) return &n;
    return nullptr;
}

bool journal_has_create(const std::vector<nlohmann::json>& journal, const std::string& prim,
                        const std::string& name) {
    for (const auto& e : journal) {
        if (!e.contains("op") || !e["op"].is_object()) continue;
        const auto& o = e["op"];
        if (o.value("op", "") != "create") continue;
        if (o.value("primitive", "") != prim) continue;
        if (!name.empty() && o.value("name", "") != name) continue;
        if (e.value("ok", false)) return true;
    }
    return false;
}

double color_distance(const nlohmann::json& a, const nlohmann::json& b) {
    if (!a.is_array() || !b.is_array() || a.size() < 3 || b.size() < 3) return 1.0;
    double d2 = 0;
    for (int i = 0; i < 3; ++i) {
        double d = a[i].get<double>() - b[i].get<double>();
        d2 += d * d;
    }
    return std::sqrt(d2) / std::sqrt(3.0);
}

}  // namespace

nlohmann::json intent_checks_from_spec(const Scene& scene, const nlohmann::json& spec,
                                       const nlohmann::json& plan,
                                       const nlohmann::json& style) {
    nlohmann::json checks = nlohmann::json::array();
    int n = 0;
    auto next_id = [&]() { return "c" + std::to_string(++n); };
    // One exists/size/color/finish check per planned create step.
    std::map<std::string, int> clause_count;
    for (const auto& step : plan.value("steps", nlohmann::json::array())) {
        if (step.value("op", "") != "create") continue;
        std::string name = step.value("name", "");
        std::string prim = step.value("primitive", "");
        std::string clause = step.value("intent_clause", name);
        clause_count[clause]++;
        nlohmann::json ex = {{"id", next_id()},
                             {"kind", "exists"},
                             {"target", name},
                             {"shape", prim},
                             {"description", "mesh '" + name + "' (" + prim + ") exists in the scene"}};
        checks.push_back(ex);
        nlohmann::json sz = {{"id", next_id()},
                             {"kind", "size"},
                             {"target", name},
                             {"shape", prim},
                             {"expected", step["size"]},
                             {"tolerance", 0.01},
                             {"description", "mesh '" + name + "' measures " +
                                                step["size"].dump() + " m"}};
        checks.push_back(sz);
        if (step.contains("albedo")) {
            nlohmann::json co = {{"id", next_id()},
                                 {"kind", "color"},
                                 {"target", name},
                                 {"expected", step["albedo"]},
                                 {"tolerance", 0.05},
                                 {"description", "mesh '" + name + "' has the asked colour"}};
            checks.push_back(co);
        }
        if (step.contains("roughness") || step.contains("metallic")) {
            nlohmann::json fi = {{"id", next_id()},
                                 {"kind", "finish"},
                                 {"target", name},
                                 {"expected_roughness",
                                  step.value("roughness", nlohmann::json(nullptr))},
                                 {"expected_metallic",
                                  step.value("metallic", nlohmann::json(nullptr))},
                                 {"tolerance", 0.05},
                                 {"description", "mesh '" + name + "' has the asked finish"}};
            checks.push_back(fi);
        }
        // Placement: the plan step's own translation is the expectation;
        // a later move shows up here.
        nlohmann::json pl = {{"id", next_id()},
                             {"kind", "placement"},
                             {"target", name},
                             {"expected", step["translation"]},
                             {"tolerance", 0.01},
                             {"description", "mesh '" + name + "' sits where the plan put it"}};
        checks.push_back(pl);
    }
    // One count check per object clause.
    for (const auto& c : spec.value("clauses", nlohmann::json::array())) {
        if (c.value("kind", "") != "object") continue;
        std::string name = c.value("name", "");
        nlohmann::json cnt = {{"id", next_id()},
                              {"kind", "count"},
                              {"target", name},
                              {"shape", c.value("shape", "")},
                              {"expected", c.value("count", 1)},
                              {"planned", clause_count[name]},
                              {"description", std::to_string(c.value("count", 1)) + " " +
                                                 c.value("shape", "") + "(s) named '" + name + "'"}};
        checks.push_back(cnt);
    }
    // Negative checks.
    for (const auto& c : spec.value("clauses", nlohmann::json::array())) {
        if (c.value("kind", "") != "negative") continue;
        std::string target = c.value("target", "");
        std::string tkind = c.value("target_kind", "");
        nlohmann::json nc = {{"id", next_id()},
                             {"kind", "absent"},
                             {"target", target},
                             {"target_kind", tkind},
                             {"description", "the brief forbids '" + target + "'"}};
        checks.push_back(nc);
    }
    // Style checks: one per mesh material, when a lock is active. The
    // lock's expectations are embedded in the check, so the check is
    // self-contained and the evaluator needs no other state.
    if (!style.is_null() && style.is_object() && !style.empty()) {
        for (const auto& node : scene.nodes) {
            if (node.type != NodeType::Mesh) continue;
            nlohmann::json sc = {{"id", next_id()},
                                 {"kind", "style"},
                                 {"target", node.name},
                                 {"palette", style.value("palette", nlohmann::json::array())},
                                 {"roughness", style.value("roughness", nlohmann::json::array())},
                                 {"metallic", style.value("metallic", nlohmann::json::array())},
                                 {"banned", style.value("banned", nlohmann::json::array())},
                                 {"description", "mesh '" + node.name + "' honours the style lock '" +
                                                    style.value("name", "") + "'"}};
            checks.push_back(sc);
        }
    }
    return checks;
}

nlohmann::json intent_evaluate_checks(const Scene& scene,
                                      const std::vector<nlohmann::json>& journal,
                                      const nlohmann::json& checks) {
    nlohmann::json out = nlohmann::json::array();
    double total = 0;
    int count = 0;
    nlohmann::json violations = nlohmann::json::array();
    for (const auto& check : checks) {
        std::string kind = check.value("kind", "");
        std::string target = check.value("target", "");
        double score = 0;
        nlohmann::json measured = nullptr;
        std::string reason;
        if (kind == "exists") {
            const Node* n = find_mesh_node(scene, target);
            if (n) {
                score = 1;
                measured = n->name;
                bool by_plan = journal_has_create(journal, check.value("shape", ""), n->name);
                reason = by_plan ? "built by a plan step"
                                 : "present in the scene (pre-existing, not built by the plan)";
            } else {
                reason = "no mesh named '" + target + "' in the scene";
            }
        } else if (kind == "size") {
            const Node* n = find_mesh_node(scene, target);
            if (n && n->mesh >= 0 && n->mesh < static_cast<int>(scene.meshes.size())) {
                const Mesh& m = scene.meshes[n->mesh];
                double lo[3], hi[3];
                mesh_bounds(m, lo, hi);
                double got[3] = {(hi[0] - lo[0]) * n->scale.x, (hi[1] - lo[1]) * n->scale.y,
                                 (hi[2] - lo[2]) * n->scale.z};
                double worst = 0;
                bool skip_y = check.value("shape", "") == "plane";
                for (int a = 0; a < 3; ++a) {
                    if (skip_y && a == 1) continue;
                    double exp = check["expected"][a].get<double>();
                    double err = exp > 0 ? std::abs(got[a] - exp) / exp : std::abs(got[a] - exp);
                    worst = std::max(worst, err);
                }
                score = clamp01(1.0 - worst);
                measured = vec3j(got[0], got[1], got[2]);
                reason = worst <= check.value("tolerance", 0.01)
                             ? "measured size matches the plan"
                             : "measured size differs from the plan by " +
                                   std::to_string(worst * 100.0) + "% on the worst axis";
            } else {
                reason = "no mesh named '" + target + "' to measure";
            }
        } else if (kind == "color") {
            const Node* n = find_mesh_node(scene, target);
            if (n && n->material >= 0 && n->material < static_cast<int>(scene.materials.size())) {
                const Material& mat = scene.materials[n->material];
                nlohmann::json got = vec3j(mat.albedo.x, mat.albedo.y, mat.albedo.z);
                double d = color_distance(got, check["expected"]);
                score = clamp01(1.0 - d);
                measured = got;
                reason = d <= check.value("tolerance", 0.05)
                             ? "colour matches the brief"
                             : "colour is " + std::to_string(d) + " away from the asked colour";
            } else {
                reason = "no material on '" + target + "' to compare";
            }
        } else if (kind == "finish") {
            const Node* n = find_mesh_node(scene, target);
            if (n && n->material >= 0 && n->material < static_cast<int>(scene.materials.size())) {
                const Material& mat = scene.materials[n->material];
                double worst = 0;
                if (!check["expected_roughness"].is_null())
                    worst = std::max(worst, std::abs(mat.roughness - check["expected_roughness"].get<double>()));
                if (!check["expected_metallic"].is_null())
                    worst = std::max(worst, std::abs(mat.metallic - check["expected_metallic"].get<double>()));
                score = clamp01(1.0 - worst);
                measured = {{"roughness", mat.roughness}, {"metallic", mat.metallic}};
                reason = worst <= check.value("tolerance", 0.05)
                             ? "finish matches the brief"
                             : "finish differs from the brief by " + std::to_string(worst);
            } else {
                reason = "no material on '" + target + "' to compare";
            }
        } else if (kind == "placement") {
            const Node* n = find_mesh_node(scene, target);
            if (n) {
                double worst = 0;
                for (int a = 0; a < 3; ++a) {
                    double exp = check["expected"][a].get<double>();
                    double got = a == 0 ? n->translation.x : a == 1 ? n->translation.y : n->translation.z;
                    worst = std::max(worst, std::abs(got - exp));
                }
                score = worst <= check.value("tolerance", 0.01) ? 1.0 : clamp01(1.0 - worst);
                measured = vec3j(n->translation.x, n->translation.y, n->translation.z);
                reason = score == 1.0 ? "sits where the plan put it"
                                      : "moved " + std::to_string(worst) + " m from the plan";
            } else {
                reason = "no mesh named '" + target + "' to place-check";
            }
        } else if (kind == "count") {
            // Measured: how many of the clause's planned instance names
            // are live meshes. Instance names are "<Name>", "<Name>_2", ...
            int expected = check.value("expected", 1);
            int planned = check.value("planned", expected);
            int present = 0;
            for (int i = 0; i < planned; ++i) {
                std::string nm = i == 0 ? target : target + "_" + std::to_string(i + 1);
                if (find_mesh_node(scene, nm)) ++present;
            }
            score = expected > 0 ? clamp01(static_cast<double>(present) / expected) : 0;
            measured = present;
            reason = present == expected ? "all instances present"
                                         : std::to_string(present) + " of " +
                                               std::to_string(expected) + " present";
        } else if (kind == "absent") {
            std::string tkind = check.value("target_kind", "");
            std::string t = check.value("target", "");
            if (tkind == "shape") {
                // A live mesh node is that shape when the journal records
                // a successful create of the primitive under its name, or
                // when its name starts with the capitalised primitive
                // name (create names nodes after the primitive). A shape
                // that was built and then deleted is absent, correctly.
                bool found = false;
                std::string who;
                for (const auto& node : scene.nodes) {
                    if (node.type != NodeType::Mesh) continue;
                    if (journal_has_create(journal, t, node.name) ||
                        starts_with(node.name, cap_first(t))) {
                        found = true;
                        who = node.name;
                        break;
                    }
                }
                score = found ? 0 : 1;
                measured = found;
                reason = found ? "'" + who + "' is a '" + t + "' in the scene"
                               : "no '" + t + "' in the scene";
            } else if (tkind == "finish") {
                bool violated = false;
                std::string who;
                for (const auto& node : scene.nodes) {
                    if (node.type != NodeType::Mesh || node.material < 0 ||
                        node.material >= static_cast<int>(scene.materials.size()))
                        continue;
                    const Material& mat = scene.materials[node.material];
                    if ((t == "glossy" && mat.roughness < 0.4) ||
                        (t == "metallic" && mat.metallic > 0.5)) {
                        violated = true;
                        who = node.name;
                        break;
                    }
                }
                score = violated ? 0 : 1;
                measured = violated;
                reason = violated ? "'" + who + "' violates the ban on '" + t + "'"
                                  : "no material violates the ban on '" + t + "'";
            } else if (tkind == "color") {
                const ColorWord* c = color_word(t);
                bool violated = false;
                std::string who;
                if (c) {
                    nlohmann::json want = vec3j(c->r, c->g, c->b);
                    for (const auto& node : scene.nodes) {
                        if (node.type != NodeType::Mesh || node.material < 0 ||
                            node.material >= static_cast<int>(scene.materials.size()))
                            continue;
                        const Material& mat = scene.materials[node.material];
                        nlohmann::json got = vec3j(mat.albedo.x, mat.albedo.y, mat.albedo.z);
                        if (color_distance(got, want) < 0.1) {
                            violated = true;
                            who = node.name;
                            break;
                        }
                    }
                }
                score = violated ? 0 : 1;
                measured = violated;
                reason = violated ? "'" + who + "' uses the banned colour '" + t + "'"
                                  : "no material uses the banned colour '" + t + "'";
            } else if (tkind == "edge") {
                // Sharp edges: the measurable proxy is smooth shading — a
                // smooth-shaded mesh reads as having no sharp edges, a
                // flat-shaded one does not. The proxy is named here and in
                // the docs; it is not a dihedral-angle census.
                int total = 0, smooth = 0;
                for (const auto& node : scene.nodes) {
                    if (node.type != NodeType::Mesh || node.mesh < 0 ||
                        node.mesh >= static_cast<int>(scene.meshes.size()))
                        continue;
                    ++total;
                    if (scene.meshes[node.mesh].smooth) ++smooth;
                }
                score = total > 0 ? clamp01(static_cast<double>(smooth) / total) : 1;
                measured = {{"smooth", smooth}, {"total", total}};
                reason = total == 0 ? "no meshes to check"
                                    : std::to_string(smooth) + " of " + std::to_string(total) +
                                          " meshes are smooth-shaded (the sharp-edge proxy)";
            } else {
                score = 1;
                measured = true;
                reason = "unknown negative kind; nothing to check";
            }
        } else if (kind == "style") {
            // The lock's expectations ride in the check itself (palette
            // as sRGB triples, roughness/metallic ranges, banned shapes).
            const Node* n = find_mesh_node(scene, target);
            if (n && n->material >= 0 && n->material < static_cast<int>(scene.materials.size())) {
                const Material& mat = scene.materials[n->material];
                double color_ok = 0;
                double best = 1e30;
                nlohmann::json got = vec3j(mat.albedo.x, mat.albedo.y, mat.albedo.z);
                for (const auto& pc : check.value("palette", nlohmann::json::array())) {
                    if (pc.is_array() && pc.size() >= 3)
                        best = std::min(best, color_distance(got, pc));
                }
                if (best <= 0.2) color_ok = 1;
                double rough_ok = 1, metal_ok = 1;
                if (check.contains("roughness") && check["roughness"].is_array() &&
                    check["roughness"].size() >= 2) {
                    double lo = check["roughness"][0].get<double>();
                    double hi = check["roughness"][1].get<double>();
                    rough_ok = (mat.roughness >= lo && mat.roughness <= hi) ? 1 : 0;
                }
                if (check.contains("metallic") && check["metallic"].is_array() &&
                    check["metallic"].size() >= 2) {
                    double lo = check["metallic"][0].get<double>();
                    double hi = check["metallic"][1].get<double>();
                    metal_ok = (mat.metallic >= lo && mat.metallic <= hi) ? 1 : 0;
                }
                bool banned_hit = false;
                for (const auto& b : check.value("banned", nlohmann::json::array())) {
                    if (journal_has_create(journal, b.get<std::string>(), n->name)) banned_hit = true;
                }
                score = (color_ok + rough_ok + metal_ok + (banned_hit ? 0 : 1)) / 4.0;
                measured = {{"color_ok", color_ok},
                            {"roughness_ok", rough_ok},
                            {"metallic_ok", metal_ok},
                            {"banned_hit", banned_hit}};
                reason = score == 1.0 ? "material honours the style lock"
                                      : "material breaks the style lock (colour/roughness/metallic/banned)";
            } else {
                reason = "no material on '" + target + "' to check against the style lock";
            }
        } else {
            score = 1;
            measured = true;
            reason = "unknown check kind; nothing to check";
        }
        nlohmann::json r = check;
        r["measured"] = measured;
        r["score"] = score;
        r["reason"] = reason;
        out.push_back(r);
        total += score;
        ++count;
        if (score < 0.999) violations.push_back(r);
    }
    nlohmann::json result = nlohmann::json::object();
    result["checks"] = std::move(out);
    result["overall"] = count > 0 ? total / count : 1.0;
    result["conform"] = count > 0 && (total / count) >= 0.999;
    result["violations"] = std::move(violations);
    return result;
}

// ---------------------------------------------------------------------------
// State serialization.
// ---------------------------------------------------------------------------

nlohmann::json intent_state_to_json(const IntentState& st) {
    nlohmann::json j = nlohmann::json::object();
    j["has_spec"] = st.has_spec;
    j["has_plan"] = st.has_plan;
    j["has_suite"] = st.has_suite;
    j["has_style"] = st.has_style;
    j["brief"] = st.brief;
    if (st.has_spec) j["spec"] = st.spec;
    if (st.has_plan) j["plan"] = st.plan;
    if (st.has_suite) j["suite"] = st.suite;
    if (st.has_style) j["style"] = st.style;
    return j;
}

void intent_state_from_json(const nlohmann::json& j, IntentState& st) {
    st = IntentState{};
    if (!j.is_object()) return;
    st.has_spec = j.value("has_spec", false) && j.contains("spec") && j["spec"].is_object();
    st.has_plan = j.value("has_plan", false) && j.contains("plan") && j["plan"].is_object();
    st.has_suite = j.value("has_suite", false) && j.contains("suite") && j["suite"].is_object();
    st.has_style = j.value("has_style", false) && j.contains("style") && j["style"].is_object();
    st.brief = j.value("brief", "");
    if (st.has_spec) st.spec = j["spec"];
    if (st.has_plan) st.plan = j["plan"];
    if (st.has_suite) st.suite = j["suite"];
    if (st.has_style) st.style = j["style"];
}

nlohmann::json intent_describe_state(const IntentState& st) {
    if (!st.has_spec && !st.has_plan && !st.has_suite && !st.has_style)
        return nlohmann::json::object();
    nlohmann::json j = nlohmann::json::object();
    if (!st.brief.empty()) j["brief"] = st.brief;
    if (st.has_spec) j["clauses"] = static_cast<int>(st.spec.value("clauses", nlohmann::json::array()).size());
    if (st.has_plan) j["plan_steps"] = static_cast<int>(st.plan.value("steps", nlohmann::json::array()).size());
    if (st.has_suite) j["suite_checks"] = static_cast<int>(st.suite.value("checks", nlohmann::json::array()).size());
    if (st.has_style) j["style_lock"] = st.style.value("name", "");
    return j;
}

// ---------------------------------------------------------------------------
// Op functions.
// ---------------------------------------------------------------------------

namespace {

std::string brief_param(const nlohmann::json& op) {
    if (op.contains("brief") && op["brief"].is_string()) return op["brief"].get<std::string>();
    return {};
}

// The spec an op works from: an explicit brief wins; otherwise the
// scene's stored spec, compiled earlier. Fails loudly when neither
// exists instead of scoring against nothing.
bool resolve_spec(Scene& scene, const nlohmann::json& op, nlohmann::json& spec, std::string& err) {
    std::string brief = brief_param(op);
    if (!brief.empty()) {
        spec = intent_parse_brief(brief);
        return true;
    }
    if (scene.intent.has_spec) {
        spec = scene.intent.spec;
        return true;
    }
    err = "no brief given and no compiled spec in the scene; run intent_compile first";
    return false;
}

IntentResult need_brief(const nlohmann::json& op, std::string& brief) {
    brief = brief_param(op);
    if (trim(brief).empty()) return fail("brief is required and must not be empty");
    return ok("");
}

}  // namespace

IntentResult intent_compile_op(Scene& scene, const nlohmann::json& op) {
    std::string brief;
    IntentResult chk = need_brief(op, brief);
    if (!chk.ok) return chk;
    nlohmann::json spec = intent_parse_brief(brief);
    int objects = 0;
    for (const auto& c : spec.value("clauses", nlohmann::json::array()))
        if (c.value("kind", "") == "object") ++objects;
    if (objects == 0) {
        std::string qs;
        for (const auto& q : spec.value("questions", nlohmann::json::array())) {
            if (!qs.empty()) qs += " ";
            qs += q.get<std::string>();
        }
        return fail("intent_compile: no buildable object in the brief. " + qs);
    }
    nlohmann::json plan = intent_plan_from_spec(scene, spec);
    scene.intent.brief = brief;
    scene.intent.spec = spec;
    scene.intent.has_spec = true;
    scene.intent.plan = plan;
    scene.intent.has_plan = true;
    IntentResult r = ok("compiled '" + brief + "' into " +
                        std::to_string(plan.value("steps", nlohmann::json::array()).size()) +
                        " op step(s)");
    r.data["spec"] = spec;
    r.data["plan"] = plan;
    return r;
}

IntentResult intent_clarify_op(Scene& scene, const nlohmann::json& op) {
    nlohmann::json spec;
    std::string err;
    if (!resolve_spec(scene, op, spec, err)) return fail("intent_clarify: " + err);
    IntentResult r = ok("blocking questions for the brief");
    r.data["questions"] = spec.value("questions", nlohmann::json::array());
    r.data["unmapped"] = spec.value("unmapped", nlohmann::json::array());
    return r;
}

IntentResult intent_conformance_op(Scene& scene, const nlohmann::json& op,
                                   const std::vector<nlohmann::json>& journal) {
    nlohmann::json checks;
    if (!brief_param(op).empty()) {
        nlohmann::json spec = intent_parse_brief(brief_param(op));
        nlohmann::json plan = intent_plan_from_spec(scene, spec);
        checks = intent_checks_from_spec(scene, spec, plan,
                                         scene.intent.has_style ? scene.intent.style
                                                                : nlohmann::json::object());
    } else if (scene.intent.has_suite) {
        checks = scene.intent.suite.value("checks", nlohmann::json::array());
    } else if (scene.intent.has_spec) {
        checks = intent_checks_from_spec(scene, scene.intent.spec, scene.intent.plan,
                                         scene.intent.has_style ? scene.intent.style
                                                                : nlohmann::json::object());
    } else {
        return fail("intent_conformance: no brief given and nothing compiled in the scene; "
                    "run intent_compile first");
    }
    nlohmann::json result = intent_evaluate_checks(scene, journal, checks);
    IntentResult r = ok(result.value("conform", false)
                            ? "asset conforms to the brief"
                            : "asset deviates from the brief");
    r.data = result;
    return r;
}

IntentResult intent_deviate_op(Scene& scene, const nlohmann::json& op,
                               const std::vector<nlohmann::json>& journal) {
    IntentResult conf = intent_conformance_op(scene, op, journal);
    if (!conf.ok) return conf;
    IntentResult r = ok("deviations from the brief");
    r.data["violations"] = conf.data.value("violations", nlohmann::json::array());
    r.data["overall"] = conf.data.value("overall", 1.0);
    r.data["conform"] = conf.data.value("conform", true);
    return r;
}

IntentResult intent_infer_params_op(Scene& scene, const nlohmann::json& op) {
    std::string brief;
    IntentResult chk = need_brief(op, brief);
    if (!chk.ok) return chk;
    nlohmann::json spec = intent_parse_brief(brief);
    IntentResult r = ok("inferred parameters for the brief");
    nlohmann::json objects = nlohmann::json::array();
    for (const auto& c : spec.value("clauses", nlohmann::json::array()))
        if (c.value("kind", "") == "object") objects.push_back(c);
    r.data["objects"] = std::move(objects);
    r.data["style"] = nullptr;
    for (const auto& c : spec.value("clauses", nlohmann::json::array()))
        if (c.value("kind", "") == "style") r.data["style"] = c.value("style", "");
    r.data["assumptions"] = spec.value("assumptions", nlohmann::json::array());
    r.data["unmapped"] = spec.value("unmapped", nlohmann::json::array());
    (void)scene;
    return r;
}

IntentResult intent_negatives_op(Scene& scene, const nlohmann::json& op,
                                 const std::vector<nlohmann::json>& journal) {
    nlohmann::json spec;
    std::string err;
    if (!resolve_spec(scene, op, spec, err)) return fail("intent_negatives: " + err);
    nlohmann::json neg_checks = nlohmann::json::array();
    for (const auto& c : spec.value("clauses", nlohmann::json::array()))
        if (c.value("kind", "") == "negative") {
            nlohmann::json nc = {{"id", "neg"},
                                 {"kind", "absent"},
                                 {"target", c.value("target", "")},
                                 {"target_kind", c.value("target_kind", "")},
                                 {"description", "the brief forbids '" + c.value("target", "") + "'"}};
            neg_checks.push_back(nc);
        }
    nlohmann::json result = intent_evaluate_checks(scene, journal, neg_checks);
    IntentResult r = ok("negative constraints checked against the scene");
    r.data["negatives"] = result["checks"];
    r.data["satisfied"] = result.value("conform", true);
    return r;
}

IntentResult intent_multimodal_op(Scene& scene, const nlohmann::json& op) {
    bool any = false;
    nlohmann::json spec = nlohmann::json::object();
    std::string text;
    if (op.contains("text") && op["text"].is_string() && !op["text"].get<std::string>().empty()) {
        text = op["text"].get<std::string>();
        spec = intent_parse_brief(text);
        any = true;
    } else {
        spec = intent_parse_brief("");
    }
    if (op.contains("image") && op["image"].is_string() && !op["image"].get<std::string>().empty()) {
        std::string name = op["image"].get<std::string>();
        bool found = false;
        for (const auto& t : scene.textures)
            if (t.name == name) found = true;
        if (!found) return fail("intent_multimodal: no texture named '" + name + "' in the scene");
        nlohmann::json c = {{"kind", "reference_image"}, {"texture", name}};
        spec["clauses"].push_back(c);
        any = true;
    }
    if (op.contains("mesh") && op["mesh"].is_string() && !op["mesh"].get<std::string>().empty()) {
        std::string name = op["mesh"].get<std::string>();
        const Node* n = scene.node_by_name(name);
        if (!n || n->type != NodeType::Mesh)
            return fail("intent_multimodal: no mesh node named '" + name + "' in the scene");
        double lo[3], hi[3];
        nlohmann::json c = nlohmann::json::object();
        c["kind"] = "reference_mesh";
        c["name"] = name;
        if (n->mesh >= 0 && n->mesh < static_cast<int>(scene.meshes.size())) {
            mesh_bounds(scene.meshes[n->mesh], lo, hi);
            c["size"] = vec3j((hi[0] - lo[0]) * n->scale.x, (hi[1] - lo[1]) * n->scale.y,
                              (hi[2] - lo[2]) * n->scale.z);
            c["verts"] = static_cast<int>(scene.meshes[n->mesh].positions.size());
            c["faces"] = static_cast<int>(scene.meshes[n->mesh].faces.size());
        }
        if (n->material >= 0 && n->material < static_cast<int>(scene.materials.size())) {
            const Material& m = scene.materials[n->material];
            c["color"] = vec3j(m.albedo.x, m.albedo.y, m.albedo.z);
        }
        spec["clauses"].push_back(c);
        any = true;
    }
    if (op.contains("sketch") && op["sketch"].is_string() && !op["sketch"].get<std::string>().empty()) {
        std::string name = op["sketch"].get<std::string>();
        bool found = false;
        for (const auto& sk : scene.sketches)
            if (sk.name == name) found = true;
        if (!found) return fail("intent_multimodal: no sketch named '" + name + "' in the scene");
        nlohmann::json c = {{"kind", "shape_hint"}, {"sketch", name},
                            {"hint", "extruded profile from sketch '" + name + "'"}};
        spec["clauses"].push_back(c);
        any = true;
    }
    if (!any)
        return fail("intent_multimodal: needs at least one of text, image, mesh, sketch");
    spec["brief"] = text;
    nlohmann::json plan = intent_plan_from_spec(scene, spec);
    scene.intent.brief = text;
    scene.intent.spec = spec;
    scene.intent.has_spec = true;
    scene.intent.plan = plan;
    scene.intent.has_plan = true;
    IntentResult r = ok("combined multimodal spec stored");
    r.data["spec"] = spec;
    r.data["plan"] = plan;
    return r;
}

IntentResult intent_spec_diff_op(Scene& scene, const nlohmann::json& op) {
    std::string a = op.contains("brief_a") && op["brief_a"].is_string()
                        ? op["brief_a"].get<std::string>() : "";
    std::string b = op.contains("brief_b") && op["brief_b"].is_string()
                        ? op["brief_b"].get<std::string>() : "";
    if (trim(a).empty() || trim(b).empty())
        return fail("intent_spec_diff: 'brief_a' and 'brief_b' are both required");
    nlohmann::json sa = intent_parse_brief(a);
    nlohmann::json sb = intent_parse_brief(b);
    auto canon = [](const nlohmann::json& c) {
        std::string k = c.value("kind", "");
        if (k == "object") {
            return "object|" + c.value("shape", "") + "|" + c["size"].dump() + "|" +
                   std::to_string(c.value("count", 1)) + "|" + c.value("color_name", "") + "|" +
                   (c["roughness"].is_null() ? std::string("-")
                                             : std::to_string(c["roughness"].get<double>())) +
                   "|" +
                   (c["metallic"].is_null() ? std::string("-")
                                            : std::to_string(c["metallic"].get<double>())) +
                   "|" + c.value("placement", nlohmann::json::object()).value("type", "row");
        }
        if (k == "negative") return "negative|" + c.value("target", "");
        if (k == "style") return "style|" + c.value("style", "");
        return k + "|" + c.dump();
    };
    auto clause_strings = [&](const nlohmann::json& spec) {
        std::vector<std::string> out;
        for (const auto& c : spec.value("clauses", nlohmann::json::array())) out.push_back(canon(c));
        std::sort(out.begin(), out.end());
        return out;
    };
    std::vector<std::string> va = clause_strings(sa);
    std::vector<std::string> vb = clause_strings(sb);
    std::multiset<std::string> ma(va.begin(), va.end()), mb(vb.begin(), vb.end());
    std::vector<std::string> added, removed;
    std::multiset<std::string> inter;
    for (const auto& s : mb) {
        auto it = ma.find(s);
        if (it != ma.end()) {
            ma.erase(it);
            inter.insert(s);
        } else {
            added.push_back(s);
        }
    }
    for (const auto& s : ma) removed.push_back(s);
    // Changed: a shape present in both briefs with different parameters.
    auto shapes_of = [](const std::vector<std::string>& v) {
        std::map<std::string, std::vector<std::string>> m;
        for (const auto& s : v)
            if (starts_with(s, "object|")) {
                size_t p = s.find('|', 7);
                m[s.substr(7, p == std::string::npos ? std::string::npos : p - 7)].push_back(s);
            }
        return m;
    };
    nlohmann::json changed = nlohmann::json::array();
    auto sha = shapes_of(va), shb = shapes_of(vb);
    for (const auto& kv : sha) {
        auto it = shb.find(kv.first);
        if (it != shb.end() && it->second != kv.second)
            changed.push_back({{"shape", kv.first}, {"from", kv.second}, {"to", it->second}});
    }
    double similarity = (va.size() + vb.size()) > 0
                            ? 2.0 * static_cast<double>(inter.size()) /
                                  static_cast<double>(va.size() + vb.size())
                            : 1.0;
    IntentResult r = ok("semantic diff between the two briefs");
    r.data["added"] = added;
    r.data["removed"] = removed;
    r.data["changed"] = std::move(changed);
    r.data["similarity"] = similarity;
    (void)scene;
    return r;
}

IntentResult intent_to_tests_op(Scene& scene, const nlohmann::json& op) {
    nlohmann::json spec;
    std::string err;
    if (!resolve_spec(scene, op, spec, err)) return fail("intent_to_tests: " + err);
    // The suite must name the meshes the plan actually built. Rebuilding
    // the plan here dedupes names against the live nodes, so a suite
    // generated after the plan ran would name Cube_2/Sphere_2 — meshes
    // that do not exist — and score 2/10. When no brief was given the
    // resolved spec is the stored spec, so reuse the stored plan (v3.0
    // P13 slice 3: Family A suite-ordering wart fix).
    nlohmann::json plan;
    if (brief_param(op).empty() && scene.intent.has_plan &&
        scene.intent.spec.dump() == spec.dump())
        plan = scene.intent.plan;
    else
        plan = intent_plan_from_spec(scene, spec);
    nlohmann::json checks = intent_checks_from_spec(
        scene, spec, plan, scene.intent.has_style ? scene.intent.style : nlohmann::json::object());
    nlohmann::json suite = nlohmann::json::object();
    suite["checks"] = checks;
    suite["brief"] = spec.value("brief", "");
    scene.intent.suite = suite;
    scene.intent.has_suite = true;
    IntentResult r = ok("compiled the brief into " + std::to_string(checks.size()) +
                        " conformance check(s)");
    r.data["suite"] = suite;
    return r;
}

IntentResult intent_from_doc_op(Scene& scene, const nlohmann::json& op) {
    std::string doc;
    if (op.contains("doc") && op["doc"].is_string()) doc = op["doc"].get<std::string>();
    if (trim(doc).empty()) return fail("intent_from_doc: 'doc' is required and must not be empty");
    nlohmann::json reqs = nlohmann::json::array();
    int ignored = 0;
    std::string line;
    size_t pos = 0;
    auto next_line = [&]() -> bool {
        if (pos >= doc.size()) return false;
        size_t nl = doc.find('\n', pos);
        line = doc.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? doc.size() : nl + 1;
        return true;
    };
    while (next_line()) {
        std::string t = trim(line);
        if (t.empty()) continue;
        std::string low = lower_copy(t);
        bool req = false;
        std::string body = t;
        if (starts_with(t, "- ") || starts_with(t, "* ")) {
            req = true;
            body = trim(t.substr(2));
        } else if (t.size() > 1 && std::isdigit(static_cast<unsigned char>(t[0])) &&
                   (t[1] == '.' || t[1] == ')')) {
            req = true;
            body = trim(t.substr(2));
        } else if (low.find("must") != std::string::npos ||
                   low.find("shall") != std::string::npos ||
                   low.find("should") != std::string::npos ||
                   low.find("needs to") != std::string::npos ||
                   low.find("required") != std::string::npos ||
                   low.find("has to") != std::string::npos) {
            req = true;
        }
        if (!req) {
            ++ignored;
            continue;
        }
        nlohmann::json mini = intent_parse_brief(body);
        nlohmann::json r = nlohmann::json::object();
        r["text"] = body;
        r["clauses"] = mini.value("clauses", nlohmann::json::array());
        r["assumptions"] = mini.value("assumptions", nlohmann::json::array());
        reqs.push_back(r);
    }
    IntentResult r = ok("extracted " + std::to_string(reqs.size()) + " requirement(s) from the document");
    r.data["requirements"] = std::move(reqs);
    r.data["ignored_lines"] = ignored;
    (void)scene;
    return r;
}

IntentResult intent_completeness_op(Scene& scene, const nlohmann::json& op) {
    nlohmann::json spec;
    std::string err;
    if (!resolve_spec(scene, op, spec, err)) return fail("intent_completeness: " + err);
    IntentResult r = ok("brief completeness scored");
    r.data = spec.value("completeness", nlohmann::json::object());
    return r;
}

IntentResult intent_assumptions_op(Scene& scene, const nlohmann::json& op) {
    nlohmann::json spec;
    std::string err;
    if (!resolve_spec(scene, op, spec, err)) return fail("intent_assumptions: " + err);
    IntentResult r = ok("assumptions recorded where the brief was silent");
    r.data["assumptions"] = spec.value("assumptions", nlohmann::json::array());
    r.data["brief"] = spec.value("brief", "");
    return r;
}

IntentResult intent_decompose_op(Scene& scene, const nlohmann::json& op) {
    nlohmann::json spec;
    std::string err;
    if (!resolve_spec(scene, op, spec, err)) return fail("intent_decompose: " + err);
    nlohmann::json plan = intent_plan_from_spec(scene, spec);
    // Group plan steps by their clause name.
    std::map<std::string, nlohmann::json> by_clause;
    std::vector<std::string> clause_order;
    for (const auto& step : plan.value("steps", nlohmann::json::array())) {
        std::string cl = step.value("intent_clause", "");
        if (!by_clause.count(cl)) {
            by_clause[cl] = nlohmann::json::array();
            clause_order.push_back(cl);
        }
        by_clause[cl].push_back(step);
    }
    nlohmann::json tasks = nlohmann::json::array();
    std::vector<std::string> ids;
    auto task_id = [](const std::string& cl) {
        return cl == "Ground" ? "ground" : "build_" + cl;
    };
    for (const auto& cl : clause_order) {
        nlohmann::json t = nlohmann::json::object();
        t["id"] = task_id(cl);
        t["title"] = cl == "Ground" ? "Build the ground plane" : "Build " + cl;
        t["ops"] = by_clause[cl];
        nlohmann::json deps = nlohmann::json::array();
        // Placement dependencies: a build that sits next to / above /
        // under another object depends on that object's build.
        for (const auto& c : spec.value("clauses", nlohmann::json::array())) {
            if (c.value("kind", "") != "object" || c.value("name", "") != cl) continue;
            std::string ptype = c.value("placement", nlohmann::json::object()).value("type", "row");
            std::string ptarget = c.value("placement", nlohmann::json::object()).value("target", "");
            if ((ptype == "next_to" || ptype == "beside" || ptype == "above" || ptype == "under" ||
                 ptype == "below" || ptype == "front" || ptype == "behind") &&
                !ptarget.empty()) {
                for (const auto& oc : spec.value("clauses", nlohmann::json::array())) {
                    if (oc.value("kind", "") == "object" && oc.value("shape", "") == ptarget) {
                        std::string dep = task_id(oc.value("name", ""));
                        if (dep != t["id"]) deps.push_back(dep);
                    }
                }
            }
        }
        if (cl != "Ground" && spec.value("ground", false)) deps.push_back("ground");
        t["depends_on"] = std::move(deps);
        tasks.push_back(t);
        ids.push_back(t["id"].get<std::string>());
    }
    nlohmann::json verify = {{"id", "verify"},
                            {"title", "Verify the asset against the brief"},
                            {"ops", nlohmann::json::array({{{"op", "intent_conformance"}}})},
                            {"depends_on", ids}};
    tasks.push_back(verify);
    ids.push_back("verify");
    IntentResult r = ok("decomposed the brief into " + std::to_string(tasks.size()) + " subtask(s)");
    r.data["tasks"] = std::move(tasks);
    r.data["order"] = ids;
    return r;
}

IntentResult intent_expand_set_op(Scene& scene, const nlohmann::json& op) {
    std::string theme;
    if (op.contains("theme") && op["theme"].is_string()) theme = lower_copy(op["theme"].get<std::string>());
    if (theme.empty()) return fail("intent_expand_set: 'theme' is required");
    // Deterministic theme templates: fixed layouts, no randomness, so
    // the same theme always expands to the same set.
    struct Asset {
        const char* name;
        const char* prim;
        double sx, sy, sz;
        double x, y, z;
        double r, g, b;
    };
    std::vector<Asset> assets;
    std::string layout;
    if (theme == "medieval street") {
        layout = "a street along x: three buildings, two lamps, a ground plane";
        assets = {
            {"Ground", "plane", 14, 1, 14, 0, 0, 0, 0.42, 0.43, 0.45},
            {"Building", "cube", 2, 3, 2, -4, 1.5, -2, 0.45, 0.28, 0.16},
            {"Building_2", "cube", 2.5, 4, 2.5, 0, 2, -2, 0.55, 0.56, 0.58},
            {"Building_3", "cube", 2, 2.5, 2, 4, 1.25, -2, 0.45, 0.28, 0.16},
            {"Lamp", "cylinder", 0.15, 2, 0.15, -2, 1, 2, 0.08, 0.08, 0.09},
            {"LampBulb", "sphere", 0.4, 0.4, 0.4, -2, 2.2, 2, 0.83, 0.65, 0.22},
            {"Lamp_2", "cylinder", 0.15, 2, 0.15, 2, 1, 2, 0.08, 0.08, 0.09},
            {"LampBulb_2", "sphere", 0.4, 0.4, 0.4, 2, 2.2, 2, 0.83, 0.65, 0.22},
        };
    } else if (theme == "forest") {
        layout = "a clearing: five trees, three rocks, a ground plane";
        assets = {
            {"Ground", "plane", 12, 1, 12, 0, 0, 0, 0.28, 0.62, 0.32},
            {"Trunk", "cylinder", 0.3, 1.5, 0.3, -3, 0.75, -2, 0.45, 0.28, 0.16},
            {"Canopy", "cone", 1.8, 2.5, 1.8, -3, 2.75, -2, 0.28, 0.62, 0.32},
            {"Trunk_2", "cylinder", 0.3, 1.2, 0.3, 1, 0.6, -3, 0.45, 0.28, 0.16},
            {"Canopy_2", "cone", 1.5, 2, 1.5, 1, 2.2, -3, 0.28, 0.62, 0.32},
            {"Trunk_3", "cylinder", 0.35, 1.8, 0.35, 3, 0.9, 1, 0.45, 0.28, 0.16},
            {"Canopy_3", "cone", 2, 2.8, 2, 3, 3.2, 1, 0.28, 0.62, 0.32},
            {"Trunk_4", "cylinder", 0.25, 1, 0.25, -1, 0.5, 3, 0.45, 0.28, 0.16},
            {"Canopy_4", "cone", 1.2, 1.8, 1.2, -1, 1.9, 3, 0.28, 0.62, 0.32},
            {"Trunk_5", "cylinder", 0.3, 1.4, 0.3, 4, 0.7, 3, 0.45, 0.28, 0.16},
            {"Canopy_5", "cone", 1.6, 2.2, 1.6, 4, 2.5, 3, 0.28, 0.62, 0.32},
            {"Rock", "sphere", 1, 0.6, 1, -2, 0.3, 0, 0.55, 0.56, 0.58},
            {"Rock_2", "sphere", 0.7, 0.4, 0.7, 2, 0.2, -1, 0.55, 0.56, 0.58},
            {"Rock_3", "sphere", 0.5, 0.3, 0.5, 0, 0.15, 4, 0.55, 0.56, 0.58},
        };
    } else if (theme == "village") {
        layout = "a village green: three houses, a well, a lamp";
        assets = {
            {"Ground", "plane", 12, 1, 12, 0, 0, 0, 0.28, 0.62, 0.32},
            {"House", "cube", 3, 2, 3, -3.5, 1, -2, 0.85, 0.78, 0.62},
            {"Roof", "cone", 3.5, 1.5, 3.5, -3.5, 2.75, -2, 0.45, 0.28, 0.16},
            {"House_2", "cube", 3, 2.5, 3, 0, 1.25, -2, 0.85, 0.78, 0.62},
            {"Roof_2", "cone", 3.5, 1.8, 3.5, 0, 3.4, -2, 0.45, 0.28, 0.16},
            {"House_3", "cube", 2.5, 2, 2.5, 3.5, 1, -2, 0.85, 0.78, 0.62},
            {"Roof_3", "cone", 3, 1.4, 3, 3.5, 2.7, -2, 0.45, 0.28, 0.16},
            {"Well", "cylinder", 1, 1, 1, 0, 0.5, 2, 0.55, 0.56, 0.58},
            {"Lamp", "cylinder", 0.15, 2, 0.15, 3, 1, 2, 0.08, 0.08, 0.09},
            {"LampBulb", "sphere", 0.4, 0.4, 0.4, 3, 2.2, 2, 0.83, 0.65, 0.22},
        };
    } else {
        return fail("intent_expand_set: unknown theme '" + theme +
                    "'; supported themes are 'medieval street', 'forest', 'village'");
    }
    nlohmann::json list = nlohmann::json::array();
    nlohmann::json steps = nlohmann::json::array();
    for (const auto& a : assets) {
        // The plan step and the asset list share the same uniquified
        // name, so the list describes what the plan actually builds.
        std::string step_name = scene.unique_name(a.name);
        list.push_back({{"name", step_name},
                        {"shape", a.prim},
                        {"size", vec3j(a.sx, a.sy, a.sz)},
                        {"translation", vec3j(a.x, a.y, a.z)}});
        nlohmann::json step = {{"op", "create"},
                               {"primitive", a.prim},
                               {"name", step_name},
                               {"size", vec3j(a.sx, a.sy, a.sz)},
                               {"translation", vec3j(a.x, a.y, a.z)},
                               {"albedo", vec3j(a.r, a.g, a.b)}};
        steps.push_back(step);
    }
    IntentResult r = ok("expanded '" + theme + "' into " + std::to_string(assets.size()) + " assets");
    r.data["theme"] = theme;
    r.data["layout"] = layout;
    r.data["assets"] = std::move(list);
    r.data["plan"] = nlohmann::json::object({{"steps", std::move(steps)}});
    return r;
}

IntentResult intent_ambiguity_op(Scene& scene, const nlohmann::json& op) {
    nlohmann::json spec;
    std::string err;
    if (!resolve_spec(scene, op, spec, err)) return fail("intent_ambiguity_report: " + err);
    std::string brief = spec.value("brief", "");
    std::vector<std::string> toks = tokenize(brief);
    nlohmann::json found = nlohmann::json::array();
    for (const auto& amb : kAmbiguous) {
        if (std::find(toks.begin(), toks.end(), amb.word) == toks.end()) continue;
        std::string taken = amb.readings[0];
        std::string note;
        if (amb.word == std::string("round")) {
            taken = "rounded edges on the shape it describes";
            note = "the parser reads 'round' as rounded edges, not as a sphere";
        } else if (amb.word == std::string("light")) {
            bool unmapped = false;
            for (const auto& u : spec.value("unmapped", nlohmann::json::array()))
                if (u.get<std::string>() == "light") unmapped = true;
            taken = unmapped ? "a lamp or light source (unresolved — no light primitive)"
                             : "ignored as a filler adjective; the object keeps its own colour";
            note = "the parser has no light-source primitive to build";
        } else if (amb.word == std::string("bank")) {
            taken = "a building (unresolved — no building primitive)";
            note = "the word becomes a blocking question instead of a guessed shape";
        } else if (amb.word == std::string("flat")) {
            taken = "a thin box (the parser thins the height to a quarter)";
            note = "a plane is already flat, so the reading only matters for solid shapes";
        }
        nlohmann::json readings = nlohmann::json::array();
        for (const char* rd : amb.readings)
            if (rd && rd[0]) readings.push_back(rd);
        found.push_back({{"word", amb.word}, {"readings", readings},
                         {"reading_taken", taken}, {"note", note}});
    }
    IntentResult r = ok("ambiguity report for the brief");
    r.data["ambiguous"] = std::move(found);
    r.data["brief"] = brief;
    return r;
}

IntentResult intent_style_lock_op(Scene& scene, const nlohmann::json& op) {
    nlohmann::json style = nlohmann::json::object();
    if (op.contains("style") && op["style"].is_string()) {
        std::string name = lower_copy(op["style"].get<std::string>());
        const StyleDef* def = style_def(name);
        if (!def) {
            return fail("intent_style_lock: unknown style '" + name +
                        "'; supported styles are medieval, modern, rustic, industrial, "
                        "futuristic, minimal — or pass palette/roughness/metallic/banned directly");
        }
        style["name"] = name;
        nlohmann::json palette = nlohmann::json::array();
        for (const char* c : def->palette) {
            if (!c || !c[0]) break;
            const ColorWord* cw = color_word(c);
            if (cw) palette.push_back(vec3j(cw->r, cw->g, cw->b));
        }
        style["palette"] = std::move(palette);
        style["palette_names"] = nlohmann::json::array();
        for (const char* c : def->palette) {
            if (!c || !c[0]) break;
            style["palette_names"].push_back(c);
        }
        style["roughness"] = nlohmann::json::array({def->rough_lo, def->rough_hi});
        style["metallic"] = nlohmann::json::array({def->metal_lo, def->metal_hi});
        style["banned"] = nlohmann::json::array();
    } else if (op.contains("palette") || op.contains("roughness") || op.contains("metallic") ||
               op.contains("banned")) {
        style["name"] = op.contains("name") && op["name"].is_string()
                            ? op["name"].get<std::string>() : "custom";
        nlohmann::json palette = nlohmann::json::array();
        if (op.contains("palette") && op["palette"].is_array()) {
            for (const auto& p : op["palette"]) {
                if (p.is_string()) {
                    const ColorWord* cw = color_word(lower_copy(p.get<std::string>()));
                    if (!cw) return fail("intent_style_lock: unknown palette colour '" +
                                         p.get<std::string>() + "'");
                    palette.push_back(vec3j(cw->r, cw->g, cw->b));
                } else if (p.is_array() && p.size() >= 3) {
                    palette.push_back(vec3j(p[0].get<double>(), p[1].get<double>(), p[2].get<double>()));
                } else {
                    return fail("intent_style_lock: palette entries must be colour names or [r,g,b]");
                }
            }
        }
        style["palette"] = std::move(palette);
        auto range_param = [&](const char* key, double lo_d, double hi_d) {
            nlohmann::json arr = nlohmann::json::array({lo_d, hi_d});
            if (op.contains(key) && op[key].is_array() && op[key].size() >= 2)
                arr = nlohmann::json::array({op[key][0].get<double>(), op[key][1].get<double>()});
            return arr;
        };
        style["roughness"] = range_param("roughness", 0.0, 1.0);
        style["metallic"] = range_param("metallic", 0.0, 1.0);
        style["banned"] = op.contains("banned") && op["banned"].is_array()
                              ? op["banned"] : nlohmann::json::array();
    } else {
        return fail("intent_style_lock: pass 'style' (a named style) or palette/roughness/metallic/banned");
    }
    scene.intent.style = style;
    scene.intent.has_style = true;
    IntentResult r = ok("style lock bound: '" + style.value("name", "") + "'");
    r.data["style"] = style;
    return r;
}

// ---------------------------------------------------------------------------
// Registry ops.
// ---------------------------------------------------------------------------

IntentResult p13_list_op(const nlohmann::json& op) {
    std::string family;
    if (op.contains("family") && op["family"].is_string()) family = op["family"].get<std::string>();
    std::string status;
    if (op.contains("status") && op["status"].is_string()) status = op["status"].get<std::string>();
    bool novel_only = false, parity_only = false;
    if (op.contains("novel") && op["novel"].is_boolean())
        novel_only = op["novel"].get<bool>();
    if (op.contains("parity") && op["parity"].is_boolean())
        parity_only = op["parity"].get<bool>();
    nlohmann::json list = nlohmann::json::array();
    int built = 0, total = 0;
    for (const auto& f : p13_features()) {
        if (!family.empty() && family != f.family) continue;
        if (!status.empty() && status != f.status) continue;
        if (novel_only && !f.novel) continue;
        if (parity_only && f.novel) continue;
        list.push_back({{"id", f.id},
                        {"family", f.family},
                        {"novel", f.novel},
                        {"code", f.code},
                        {"title", f.title},
                        {"status", f.status},
                        {"ops", f.ops}});
        ++total;
        if (std::string(f.status) == "built") ++built;
    }
    IntentResult r = ok("P13 registry: " + std::to_string(total) + " feature(s), " +
                        std::to_string(built) + " built");
    r.data["features"] = std::move(list);
    r.data["count"] = total;
    r.data["built"] = built;
    return r;
}

IntentResult p13_status_op() {
    nlohmann::json fams = nlohmann::json::object();
    int novel_total = 0, novel_built = 0, parity_total = 0, parity_built = 0;
    for (const auto& f : p13_features()) {
        if (!fams.contains(f.family))
            fams[f.family] = {{"total", 0}, {"built", 0}, {"novel", f.novel}};
        fams[f.family]["total"] = fams[f.family].value("total", 0) + 1;
        if (std::string(f.status) == "built")
            fams[f.family]["built"] = fams[f.family].value("built", 0) + 1;
        if (f.novel) {
            ++novel_total;
            if (std::string(f.status) == "built") ++novel_built;
        } else {
            ++parity_total;
            if (std::string(f.status) == "built") ++parity_built;
        }
    }
    IntentResult r = ok("P13 status");
    r.data["families"] = std::move(fams);
    r.data["novel"] = {{"total", novel_total}, {"built", novel_built}};
    r.data["parity"] = {{"total", parity_total}, {"built", parity_built}};
    r.data["tracked"] = novel_total + parity_total;
    r.data["built"] = novel_built + parity_built;
    return r;
}

}  // namespace kiln
