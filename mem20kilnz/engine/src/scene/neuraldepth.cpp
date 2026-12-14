#include "neuraldepth.hpp"

#include "neural.hpp"
#include "scene.hpp"
#include "texture.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <numeric>
#include <utility>
#include <vector>

namespace kiln {
namespace {

using json = nlohmann::json;

NeuralDepthResult ok(std::string msg, json data) {
    NeuralDepthResult r;
    r.ok = true;
    r.message = std::move(msg);
    r.data = std::move(data);
    return r;
}
NeuralDepthResult fail(std::string msg) {
    NeuralDepthResult r;
    r.ok = false;
    r.message = std::move(msg);
    return r;
}

std::string req_str(const json& op, const char* key) {
    if (op.contains(key) && op[key].is_string()) return op[key].get<std::string>();
    return "";
}
double req_num(const json& op, const char* key, double dflt) {
    if (op.contains(key) && op[key].is_number()) return op[key].get<double>();
    return dflt;
}
double clamp01(double v) { return std::max(0.0, std::min(1.0, v)); }
double clamp255(double v) { return std::max(0.0, std::min(255.0, v)); }

// --- SHA-256 (provenance verification; same algorithm genpipe uses) ---
struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    uint64_t len = 0;
    uint8_t buf[64];
    size_t bufn = 0;
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(p[i*4]) << 24) | (uint32_t(p[i*4+1]) << 16) |
                   (uint32_t(p[i*4+2]) << 8) | uint32_t(p[i*4+3]);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i-15],7) ^ rotr(w[i-15],18) ^ (w[i-15] >> 3);
            uint32_t s1 = rotr(w[i-2],17) ^ rotr(w[i-2],19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e,6) ^ rotr(e,11) ^ rotr(e,25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = rotr(a,2) ^ rotr(a,13) ^ rotr(a,22);
            uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + mj;
            hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    void update(const uint8_t* p, size_t n) {
        len += n;
        while (n) {
            size_t take = std::min(n, 64 - bufn);
            std::memcpy(buf + bufn, p, take);
            bufn += take; p += take; n -= take;
            if (bufn == 64) { block(buf); bufn = 0; }
        }
    }
    std::string finish() {
        uint64_t bits = len * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (bufn != 56) update(&zero, 1);
        uint8_t lb[8];
        for (int i = 0; i < 8; ++i) lb[i] = uint8_t(bits >> (56 - 8*i));
        // Feed length without counting it: write directly into buffer.
        std::memcpy(buf + 56, lb, 8);
        block(buf);
        const char* hex = "0123456789abcdef";
        std::string out;
        for (int i = 0; i < 8; ++i)
            for (int s = 28; s >= 0; s -= 4) out += hex[(h[i] >> s) & 15];
        return out;
    }
};

bool read_bytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}
std::string sha256_of_file(const std::string& path, bool& present) {
    std::vector<uint8_t> bytes;
    present = read_bytes(path, bytes);
    if (!present) return "";
    Sha256 s;
    if (!bytes.empty()) s.update(bytes.data(), bytes.size());
    return s.finish();
}

// --- image ---
struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
    const uint8_t* px(int x, int y) const {
        return &rgba[(static_cast<size_t>(y) * w + x) * 4];
    }
    uint8_t* px(int x, int y) { return &rgba[(static_cast<size_t>(y) * w + x) * 4]; }
};

bool load_image(const std::string& path, Image& img, std::string& err) {
    std::vector<uint8_t> bytes;
    if (!read_bytes(path, bytes)) { err = "cannot read " + path; return false; }
    if (!decode_png_rgba(bytes, img.w, img.h, img.rgba, err)) {
        err = path + ": " + err + " (PNG only; kiln has no JPEG decoder)";
        return false;
    }
    return true;
}
bool save_image(const Image& img, const std::string& path, std::string& err) {
    std::vector<uint8_t> png;
    if (!encode_png_rgba(img.w, img.h, img.rgba, png, err)) return false;
    std::ofstream f(path, std::ios::binary);
    if (!f) { err = "cannot write " + path; return false; }
    f.write(reinterpret_cast<const char*>(png.data()),
            static_cast<std::streamsize>(png.size()));
    if (!f) { err = "write failed for " + path; return false; }
    return true;
}

double luminance(const uint8_t* p) {
    return (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) / 255.0;
}
double saturation_px(const uint8_t* p) {
    double mx = std::max({p[0], p[1], p[2]}) / 255.0;
    double mn = std::min({p[0], p[1], p[2]}) / 255.0;
    if (mx <= 0.0) return 0.0;
    return (mx - mn) / mx;
}

struct Stats {
    std::array<double, 3> mean{0, 0, 0};   // 0..1
    std::array<double, 3> stddev{0, 0, 0};
    double lum_mean = 0, lum_std = 0, sat_mean = 0;
};
Stats image_stats(const Image& img) {
    Stats s;
    const double n = static_cast<double>(img.w) * img.h;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const uint8_t* p = img.px(x, y);
            for (int c = 0; c < 3; ++c) s.mean[c] += p[c] / 255.0;
            s.lum_mean += luminance(p);
            s.sat_mean += saturation_px(p);
        }
    for (int c = 0; c < 3; ++c) s.mean[c] /= n;
    s.lum_mean /= n;
    s.sat_mean /= n;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const uint8_t* p = img.px(x, y);
            for (int c = 0; c < 3; ++c) {
                double d = p[c] / 255.0 - s.mean[c];
                s.stddev[c] += d * d;
            }
            double d = luminance(p) - s.lum_mean;
            s.lum_std += d * d;
        }
    for (int c = 0; c < 3; ++c) s.stddev[c] = std::sqrt(s.stddev[c] / n);
    s.lum_std = std::sqrt(s.lum_std / n);
    return s;
}

// Deterministic k-means palette: seeds are luminance quantiles of a
// strided sample, fixed iterations, no RNG — same image, same palette.
struct PaletteEntry { std::array<double, 3> rgb; double coverage; };
std::vector<PaletteEntry> extract_palette(const Image& img, int k) {
    std::vector<std::array<double, 3>> sample;
    const int stride = std::max(1, (img.w * img.h) / 8192);
    int idx = 0;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x, ++idx) {
            if (idx % stride) continue;
            const uint8_t* p = img.px(x, y);
            sample.push_back({p[0] / 255.0, p[1] / 255.0, p[2] / 255.0});
        }
    if (sample.empty()) return {};
    k = std::max(1, std::min(k, static_cast<int>(sample.size())));
    std::vector<std::array<double, 3>> sorted = sample;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return 0.2126*a[0] + 0.7152*a[1] + 0.0722*a[2] <
               0.2126*b[0] + 0.7152*b[1] + 0.0722*b[2];
    });
    std::vector<std::array<double, 3>> centres;
    for (int i = 0; i < k; ++i)
        centres.push_back(sorted[static_cast<size_t>((i + 0.5) * sorted.size() / k)]);
    std::vector<int> assign(sample.size(), 0);
    for (int iter = 0; iter < 24; ++iter) {
        for (size_t i = 0; i < sample.size(); ++i) {
            double best = 1e30; int bi = 0;
            for (int c = 0; c < k; ++c) {
                double d = 0;
                for (int ch = 0; ch < 3; ++ch) {
                    double dd = sample[i][ch] - centres[c][ch];
                    d += dd * dd;
                }
                if (d < best) { best = d; bi = c; }
            }
            assign[i] = bi;
        }
        std::vector<std::array<double, 3>> sum(k, {0, 0, 0});
        std::vector<int> cnt(k, 0);
        for (size_t i = 0; i < sample.size(); ++i) {
            for (int ch = 0; ch < 3; ++ch) sum[assign[i]][ch] += sample[i][ch];
            cnt[assign[i]]++;
        }
        for (int c = 0; c < k; ++c)
            if (cnt[c] > 0)
                for (int ch = 0; ch < 3; ++ch) centres[c][ch] = sum[c][ch] / cnt[c];
    }
    std::vector<int> cnt(k, 0);
    for (int a : assign) cnt[a]++;
    std::vector<PaletteEntry> out;
    for (int c = 0; c < k; ++c)
        if (cnt[c] > 0)
            out.push_back({centres[c],
                           static_cast<double>(cnt[c]) / sample.size()});
    std::sort(out.begin(), out.end(),
              [](const PaletteEntry& a, const PaletteEntry& b) {
                  return a.coverage > b.coverage;
              });
    return out;
}

double colour_dist(const std::array<double, 3>& a, const std::array<double, 3>& b) {
    double d = 0;
    for (int c = 0; c < 3; ++c) { double dd = a[c] - b[c]; d += dd * dd; }
    return std::sqrt(d / 3.0);
}

// Tile seam error: mean colour distance across the wrap boundary.
double seam_error(const Image& img, double* vertical, double* horizontal) {
    double v = 0, hz = 0;
    for (int y = 0; y < img.h; ++y) {
        const uint8_t* a = img.px(0, y);
        const uint8_t* b = img.px(img.w - 1, y);
        double d = 0;
        for (int c = 0; c < 3; ++c) {
            double dd = (a[c] - b[c]) / 255.0; d += dd * dd;
        }
        v += std::sqrt(d / 3.0);
    }
    for (int x = 0; x < img.w; ++x) {
        const uint8_t* a = img.px(x, 0);
        const uint8_t* b = img.px(x, img.h - 1);
        double d = 0;
        for (int c = 0; c < 3; ++c) {
            double dd = (a[c] - b[c]) / 255.0; d += dd * dd;
        }
        hz += std::sqrt(d / 3.0);
    }
    v /= std::max(1, img.h);
    hz /= std::max(1, img.w);
    if (vertical) *vertical = v;
    if (horizontal) *horizontal = hz;
    return (v + hz) * 0.5;
}

// Dominant period by luminance autocorrelation along each axis.
// Returns period in px (0 = no period above threshold) and strength.
void dominant_period(const Image& img, int& period_x, double& strength_x,
                     int& period_y, double& strength_y) {
    auto axis = [&](bool horizontal, int& period, double& strength) {
        const int n = horizontal ? img.w : img.h;
        period = 0; strength = 0;
        if (n < 8) return;
        std::vector<double> prof(n, 0.0);
        for (int i = 0; i < n; ++i) {
            double s = 0;
            const int m = horizontal ? img.h : img.w;
            for (int j = 0; j < m; ++j)
                s += luminance(horizontal ? img.px(i, j) : img.px(j, i));
            prof[i] = s / m;
        }
        double mean = std::accumulate(prof.begin(), prof.end(), 0.0) / n;
        double var = 0;
        for (double v : prof) var += (v - mean) * (v - mean);
        var /= n;
        if (var < 1e-9) return;
        double best = 0.25;  // threshold: below this, no claimed period
        for (int lag = 2; lag <= n / 2; ++lag) {
            double cov = 0;
            for (int i = 0; i + lag < n; ++i)
                cov += (prof[i] - mean) * (prof[i + lag] - mean);
            cov /= (n - lag);
            double corr = cov / var;
            if (corr > best) { best = corr; period = lag; strength = corr; }
        }
    };
    axis(true, period_x, strength_x);
    axis(false, period_y, strength_y);
}

// Gradient energy per octave: mean |gradient| at downsample factors
// 1,2,4,8,16. Detail scale = energy-weighted mean feature size.
json detail_octaves(const Image& img, double& detail_scale_px) {
    json arr = json::array();
    double wsum = 0, esum = 0;
    for (int factor : {1, 2, 4, 8, 16}) {
        const int w = img.w / factor, h = img.h / factor;
        if (w < 4 || h < 4) break;
        auto lum = [&](int x, int y) {
            double s = 0;
            for (int dy = 0; dy < factor; ++dy)
                for (int dx = 0; dx < factor; ++dx)
                    s += luminance(img.px(x * factor + dx, y * factor + dy));
            return s / (factor * factor);
        };
        double e = 0; int cnt = 0;
        for (int y = 0; y + 1 < h; ++y)
            for (int x = 0; x + 1 < w; ++x) {
                double gx = lum(x + 1, y) - lum(x, y);
                double gy = lum(x, y + 1) - lum(x, y);
                e += std::sqrt(gx * gx + gy * gy);
                ++cnt;
            }
        e = cnt ? e / cnt : 0;
        arr.push_back({{"factor", factor}, {"gradient_energy", e}});
        // Feature size at this octave ~2*factor px.
        wsum += e * 2.0 * factor;
        esum += e;
    }
    detail_scale_px = esum > 1e-12 ? wsum / esum : 0.0;
    return arr;
}

struct Defects {
    double seam = 0, blur_laplacian_var = 0, clip_fraction = 0,
           noise_estimate = 0, anisotropy = 0, score = 0;
};
Defects measure_defects(const Image& img) {
    Defects d;
    d.seam = seam_error(img, nullptr, nullptr);
    double lap_mean = 0, lap_sq = 0, abs_lap = 0;
    double gx_e = 0, gy_e = 0;
    long cnt = 0, clip = 0;
    for (int y = 1; y + 1 < img.h; ++y)
        for (int x = 1; x + 1 < img.w; ++x) {
            double c = luminance(img.px(x, y));
            double lap = luminance(img.px(x-1,y)) + luminance(img.px(x+1,y)) +
                         luminance(img.px(x,y-1)) + luminance(img.px(x,y+1)) - 4*c;
            lap_mean += lap;
            lap_sq += lap * lap;
            abs_lap += std::fabs(lap);
            double gx = luminance(img.px(x+1,y)) - luminance(img.px(x-1,y));
            double gy = luminance(img.px(x,y+1)) - luminance(img.px(x,y-1));
            gx_e += gx * gx; gy_e += gy * gy;
            ++cnt;
        }
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const uint8_t* p = img.px(x, y);
            if (p[0] <= 2 || p[0] >= 253 || p[1] <= 2 || p[1] >= 253 ||
                p[2] <= 2 || p[2] >= 253) ++clip;
        }
    if (cnt) {
        lap_mean /= cnt;
        d.blur_laplacian_var = lap_sq / cnt - lap_mean * lap_mean;
        d.noise_estimate = abs_lap / cnt;
    }
    d.clip_fraction = static_cast<double>(clip) / (img.w * img.h);
    double tot = gx_e + gy_e;
    d.anisotropy = tot > 1e-12 ? std::fabs(gx_e - gy_e) / tot : 0.0;
    // Defect score 0..1, higher = worse. Components stated in result.
    double blur_term = clamp01(1.0 - std::sqrt(std::max(0.0, d.blur_laplacian_var)) / 0.05);
    d.score = clamp01(0.35 * clamp01(d.seam / 0.25) + 0.25 * blur_term +
                      0.2 * clamp01(d.clip_fraction / 0.5) +
                      0.2 * clamp01(d.noise_estimate / 0.2));
    return d;
}

json defects_json(const Defects& d) {
    return {{"seam_error", d.seam},
            {"laplacian_variance", d.blur_laplacian_var},
            {"clip_fraction", d.clip_fraction},
            {"noise_estimate", d.noise_estimate},
            {"gradient_anisotropy", d.anisotropy},
            {"defect_score", d.score},
            {"score_model", "0.35*seam/0.25 + 0.25*blur + 0.2*clip/0.5 + "
                            "0.2*noise/0.2, each clamped 0..1"}};
}

// --- briefs ---
const char* kPatterns[] = {"none", "stripes", "spots", "scales",
                           "noise", "grid", "organic"};
bool valid_pattern(const std::string& p) {
    for (const char* k : kPatterns) if (p == k) return true;
    return false;
}

struct Brief {
    std::string name, subject, style, pattern = "none";
    std::vector<std::array<double, 3>> palette;  // 0..1
    double detail_scale_px = 0;   // 0 = unspecified
    double contrast = -1;         // target luminance std, -1 unspecified
    double saturation = -1;       // target mean saturation
    bool tileable = false;
    long long seed = 42;
    int size = 256;
};

bool parse_palette(const json& v, std::vector<std::array<double, 3>>& out,
                   std::string& err) {
    if (!v.is_array()) { err = "palette must be an array of [r,g,b]"; return false; }
    for (const auto& e : v) {
        if (!e.is_array() || e.size() != 3) {
            err = "palette entries must be [r,g,b]";
            return false;
        }
        std::array<double, 3> c;
        for (int i = 0; i < 3; ++i) {
            if (!e[i].is_number()) { err = "palette values must be numbers"; return false; }
            double x = e[i].get<double>();
            if (x > 1.0) x /= 255.0;  // accept 0..255, store 0..1
            if (x < 0.0 || x > 1.0) { err = "palette value out of range"; return false; }
            c[i] = x;
        }
        out.push_back(c);
    }
    return true;
}

bool brief_from_json(const json& j, Brief& b, std::string& err) {
    b.name = j.value("name", std::string());
    b.subject = j.value("subject", std::string());
    b.style = j.value("style", std::string());
    b.pattern = j.value("pattern", std::string("none"));
    if (!valid_pattern(b.pattern)) {
        err = "unknown pattern \"" + b.pattern +
              "\" (none/stripes/spots/scales/noise/grid/organic)";
        return false;
    }
    if (j.contains("palette") && !parse_palette(j["palette"], b.palette, err))
        return false;
    b.detail_scale_px = j.value("detail_scale_px", 0.0);
    if (b.detail_scale_px < 0) { err = "detail_scale_px must be >= 0"; return false; }
    b.contrast = j.value("contrast", -1.0);
    b.saturation = j.value("saturation", -1.0);
    if (b.contrast > 0.5) { err = "contrast is luminance std, max 0.5"; return false; }
    if (b.saturation > 1.0) { err = "saturation must be 0..1"; return false; }
    b.tileable = j.value("tileable", false);
    b.seed = j.value("seed", 42LL);
    b.size = j.value("size", 256);
    if (b.size < 64 || b.size > 512 || b.size % 8 != 0) {
        err = "size must be a multiple of 8 between 64 and 512 (backend cap)";
        return false;
    }
    return true;
}

json brief_to_json(const Brief& b) {
    json pal = json::array();
    for (auto& c : b.palette) pal.push_back({c[0], c[1], c[2]});
    return {{"name", b.name}, {"subject", b.subject}, {"style", b.style},
            {"pattern", b.pattern}, {"palette", pal},
            {"detail_scale_px", b.detail_scale_px}, {"contrast", b.contrast},
            {"saturation", b.saturation}, {"tileable", b.tileable},
            {"seed", b.seed}, {"size", b.size}};
}

std::string colour_name(const std::array<double, 3>& c) {
    double mx = std::max({c[0], c[1], c[2]}), mn = std::min({c[0], c[1], c[2]});
    if (mx - mn < 0.08) {
        if (mx < 0.15) return "near-black";
        if (mx > 0.85) return "near-white";
        return "grey";
    }
    double h;
    if (mx == c[0]) h = std::fmod((c[1] - c[2]) / (mx - mn), 6.0);
    else if (mx == c[1]) h = (c[2] - c[0]) / (mx - mn) + 2;
    else h = (c[0] - c[1]) / (mx - mn) + 4;
    h *= 60;
    if (h < 0) h += 360;
    static const char* names[] = {"red", "orange", "yellow", "green",
                                  "teal", "blue", "violet", "magenta"};
    return names[static_cast<int>(std::fmod(h + 22.5, 360.0) / 45.0) % 8];
}

// Deterministic brief -> prompt compilation. Same brief, same prompt.
json compile_prompt(const Brief& b) {
    std::string prompt = b.subject.empty() ? "seamless texture" : b.subject;
    if (b.pattern != "none") prompt += ", " + b.pattern + " pattern";
    if (!b.palette.empty()) {
        prompt += ", palette of";
        for (size_t i = 0; i < b.palette.size(); ++i) {
            prompt += (i ? ", " : " ") + colour_name(b.palette[i]);
        }
    }
    if (b.detail_scale_px > 0)
        prompt += b.detail_scale_px <= 6 ? ", fine detail"
                  : b.detail_scale_px <= 16 ? ", medium detail"
                                            : ", bold large-scale detail";
    if (b.tileable) prompt += ", seamless tiling texture";
    if (!b.style.empty()) prompt += ", " + b.style;
    return {{"prompt", prompt},
            {"negative_prompt", "blurry, watermark, text, border, frame"},
            {"seed", b.seed}, {"width", b.size}, {"height", b.size},
            {"steps", 4}, {"guidance", 8.0},
            {"compiler", "deterministic brief compilation v1"}};
}

// Resolve brief from op: {"brief": name} stored, or inline {"brief_def": {...}}
// or brief fields inline at top level.
bool resolve_brief(const Scene& scene, const json& op, Brief& b, std::string& err) {
    std::string name = req_str(op, "brief");
    if (!name.empty()) {
        const json& store = scene.genpipe.neural_briefs;
        if (!store.is_object() || !store.contains(name)) {
            err = "no stored brief named \"" + name + "\" (neural_brief_create first)";
            return false;
        }
        return brief_from_json(store[name], b, err);
    }
    if (op.contains("brief_def")) return brief_from_json(op["brief_def"], b, err);
    return brief_from_json(op, b, err);
}

struct Conformance {
    double score = 0;
    json components = json::object();
    std::vector<std::string> failures;
};

Conformance measure_conformance(const Image& img, const Brief& b) {
    Conformance cf;
    Stats st = image_stats(img);
    double weighted = 0, weights = 0;
    auto add = [&](const char* key, double value, double weight, bool pass,
                   const std::string& fail_msg) {
        cf.components[key] = value;
        weighted += value * weight;
        weights += weight;
        if (!pass) cf.failures.push_back(fail_msg);
    };
    if (!b.palette.empty()) {
        auto pal = extract_palette(img, 6);
        double dist = 0, cover = 0;
        for (auto& e : pal) {
            double best = 1e30;
            for (auto& t : b.palette) best = std::min(best, colour_dist(e.rgb, t));
            dist += best * e.coverage;
            if (best <= 0.15) cover += e.coverage;
        }
        cf.components["palette_mean_distance"] = dist;
        cf.components["palette_coverage_within_0.15"] = cover;
        double v = clamp01(1.0 - dist / 0.35) * 0.6 + cover * 0.4;
        add("palette_score", v, 3.0, v >= 0.5,
            "palette: mean distance " + std::to_string(dist) +
                ", coverage " + std::to_string(cover));
    }
    if (b.pattern != "none") {
        int px, py; double sx, sy;
        dominant_period(img, px, sx, py, sy);
        cf.components["period_x_px"] = px;
        cf.components["period_y_px"] = py;
        cf.components["period_strength"] = std::max(sx, sy);
        double v;
        if (b.pattern == "noise" || b.pattern == "organic")
            v = clamp01(1.0 - std::max(sx, sy));  // aperiodicity is the point
        else
            v = clamp01(std::max(sx, sy) / 0.7);
        add("pattern_score", v, 2.0, v >= 0.4,
            "pattern " + b.pattern + ": periodicity strength " +
                std::to_string(std::max(sx, sy)));
    }
    if (b.detail_scale_px > 0) {
        double measured = 0;
        detail_octaves(img, measured);
        cf.components["detail_scale_measured_px"] = measured;
        double ratio = measured > 0
            ? std::max(measured / b.detail_scale_px, b.detail_scale_px / measured)
            : 99.0;
        double v = clamp01(1.0 - std::log2(std::max(1.0, ratio)) / 3.0);
        add("detail_scale_score", v, 2.0, v >= 0.5,
            "detail scale: measured " + std::to_string(measured) +
                "px vs brief " + std::to_string(b.detail_scale_px) + "px");
    }
    if (b.contrast >= 0) {
        cf.components["contrast_measured"] = st.lum_std;
        double v = clamp01(1.0 - std::fabs(st.lum_std - b.contrast) / 0.2);
        add("contrast_score", v, 1.0, v >= 0.5,
            "contrast: measured " + std::to_string(st.lum_std) +
                " vs brief " + std::to_string(b.contrast));
    }
    if (b.saturation >= 0) {
        cf.components["saturation_measured"] = st.sat_mean;
        double v = clamp01(1.0 - std::fabs(st.sat_mean - b.saturation) / 0.4);
        add("saturation_score", v, 1.0, v >= 0.5,
            "saturation: measured " + std::to_string(st.sat_mean) +
                " vs brief " + std::to_string(b.saturation));
    }
    if (b.tileable) {
        double seam = seam_error(img, nullptr, nullptr);
        cf.components["seam_error"] = seam;
        double v = clamp01(1.0 - seam / 0.2);
        add("tileability_score", v, 2.0, seam <= 0.08,
            "tileability: seam error " + std::to_string(seam) + " > 0.08");
    }
    cf.score = weights > 0 ? weighted / weights : 0.0;
    if (weights == 0)
        cf.failures.push_back("brief declares no measurable constraints");
    return cf;
}

json conformance_json(const Conformance& cf, const Brief& b) {
    json fails = json::array();
    for (auto& f : cf.failures) fails.push_back(f);
    return {{"score", cf.score}, {"components", cf.components},
            {"failures", fails}, {"brief", brief_to_json(b)},
            {"model", "weighted mean of declared-constraint scores; "
                      "palette x3, pattern/detail/tile x2, contrast/saturation x1"}};
}

bool load_op_image(const json& op, const char* key, Image& img, std::string& path,
                   std::string& err) {
    path = req_str(op, key);
    if (path.empty()) path = req_str(op, "path");
    if (path.empty()) { err = std::string("needs \"") + key + "\" PNG path"; return false; }
    return load_image(path, img, err);
}

uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

// Edge-map correlation: content preservation across a transform.
double edge_correlation(const Image& a, const Image& b) {
    const int w = std::min(a.w, b.w), h = std::min(a.h, b.h);
    if (w < 3 || h < 3) return 0;
    auto edge = [](const Image& img, int x, int y) {
        double gx = luminance(img.px(x+1,y)) - luminance(img.px(x-1,y));
        double gy = luminance(img.px(x,y+1)) - luminance(img.px(x,y-1));
        return std::sqrt(gx*gx + gy*gy);
    };
    double ma = 0, mb = 0; long n = 0;
    for (int y = 1; y + 1 < h; ++y)
        for (int x = 1; x + 1 < w; ++x) { ma += edge(a,x,y); mb += edge(b,x,y); ++n; }
    ma /= n; mb /= n;
    double cov = 0, va = 0, vb = 0;
    for (int y = 1; y + 1 < h; ++y)
        for (int x = 1; x + 1 < w; ++x) {
            double da = edge(a,x,y) - ma, db = edge(b,x,y) - mb;
            cov += da*db; va += da*da; vb += db*db;
        }
    if (va < 1e-12 || vb < 1e-12) return 0;
    return cov / std::sqrt(va * vb);
}

}  // namespace

// --- read-only ops -------------------------------------------------------

NeuralDepthResult neural_brief_inspect_op(const Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err)) return fail("neural_brief_inspect: " + err);
    return ok("brief \"" + b.name + "\"", {{"brief", brief_to_json(b)},
                                           {"compiled", compile_prompt(b)}});
}

NeuralDepthResult neural_brief_list_op(const Scene& scene, const json& op) {
    (void)op;
    json names = json::array();
    const json& store = scene.genpipe.neural_briefs;
    if (store.is_object())
        for (auto it = store.begin(); it != store.end(); ++it)
            names.push_back(it.key());
    return ok(std::to_string(names.size()) + " stored briefs",
              {{"briefs", names}, {"count", names.size()}});
}

NeuralDepthResult neural_prompt_compile_op(const Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err)) return fail("neural_prompt_compile: " + err);
    json data = compile_prompt(b);
    data["brief"] = brief_to_json(b);
    return ok("compiled prompt: " + data["prompt"].get<std::string>(), data);
}

NeuralDepthResult neural_seed_plan_op(const Scene& scene, const json& op) {
    (void)scene;
    long long base = static_cast<long long>(req_num(op, "seed", 42));
    int count = static_cast<int>(req_num(op, "count", 4));
    if (count < 1 || count > 64) return fail("neural_seed_plan: count must be 1..64");
    uint64_t state = static_cast<uint64_t>(base) ^ 0x6b696c6e7aull;
    json seeds = json::array();
    for (int i = 0; i < count; ++i)
        seeds.push_back(static_cast<long long>(splitmix64(state) % 1000000000ull));
    return ok(std::to_string(count) + " seeds derived from base " +
                  std::to_string(base),
              {{"base_seed", base}, {"seeds", seeds},
               {"derivation", "splitmix64(base ^ 'kilnz'), mod 1e9"}});
}

NeuralDepthResult neural_conformance_report_op(const Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err))
        return fail("neural_conformance_report: " + err);
    Image img; std::string path;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_conformance_report: " + err);
    Conformance cf = measure_conformance(img, b);
    json data = conformance_json(cf, b);
    data["image"] = path;
    data["width"] = img.w;
    data["height"] = img.h;
    return ok("conformance " + std::to_string(cf.score) + " for " + path, data);
}

NeuralDepthResult neural_palette_report_op(const Scene& scene, const json& op) {
    (void)scene;
    Image img; std::string path, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_palette_report: " + err);
    int k = static_cast<int>(req_num(op, "k", 6));
    if (k < 1 || k > 16) return fail("neural_palette_report: k must be 1..16");
    auto pal = extract_palette(img, k);
    json arr = json::array();
    for (auto& e : pal)
        arr.push_back({{"rgb", {e.rgb[0], e.rgb[1], e.rgb[2]}},
                       {"name", colour_name(e.rgb)},
                       {"coverage", e.coverage}});
    Stats st = image_stats(img);
    return ok("palette of " + path,
              {{"image", path}, {"palette", arr},
               {"mean_rgb", {st.mean[0], st.mean[1], st.mean[2]}},
               {"method", "deterministic k-means, luminance-quantile seeds"}});
}

NeuralDepthResult neural_pattern_report_op(const Scene& scene, const json& op) {
    (void)scene;
    Image img; std::string path, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_pattern_report: " + err);
    int px, py; double sx, sy;
    dominant_period(img, px, sx, py, sy);
    double v, hz;
    double seam = seam_error(img, &v, &hz);
    return ok("pattern report for " + path,
              {{"image", path}, {"period_x_px", px}, {"period_y_px", py},
               {"strength_x", sx}, {"strength_y", sy},
               {"seam_error", seam}, {"seam_vertical", v}, {"seam_horizontal", hz},
               {"tileable", seam <= 0.08},
               {"method", "luminance-profile autocorrelation, lag>=2, "
                          "claim threshold corr>0.25"}});
}

NeuralDepthResult neural_detail_scale_report_op(const Scene& scene, const json& op) {
    (void)scene;
    Image img; std::string path, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_detail_scale_report: " + err);
    double scale = 0;
    json oct = detail_octaves(img, scale);
    Stats st = image_stats(img);
    return ok("detail scale " + std::to_string(scale) + "px for " + path,
              {{"image", path}, {"detail_scale_px", scale}, {"octaves", oct},
               {"contrast_lum_std", st.lum_std},
               {"saturation_mean", st.sat_mean},
               {"method", "gradient energy by downsample octave, "
                          "energy-weighted feature size"}});
}

NeuralDepthResult neural_defect_report_op(const Scene& scene, const json& op) {
    (void)scene;
    Image img; std::string path, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_defect_report: " + err);
    Defects d = measure_defects(img);
    json data = defects_json(d);
    data["image"] = path;
    json named = json::array();
    if (d.seam > 0.08) named.push_back("seam discontinuity");
    if (std::sqrt(std::max(0.0, d.blur_laplacian_var)) < 0.01)
        named.push_back("blur/smear (low laplacian variance)");
    if (d.clip_fraction > 0.25) named.push_back("tonal clipping");
    if (d.noise_estimate > 0.1) named.push_back("high-frequency noise");
    if (d.anisotropy > 0.6) named.push_back("directional smear (anisotropic gradient)");
    data["named_defects"] = named;
    return ok("defect score " + std::to_string(d.score) + " for " + path, data);
}

NeuralDepthResult neural_style_score_op(const Scene& scene, const json& op) {
    (void)scene;
    Image img, style; std::string path, spath, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_style_score: " + err);
    if (!load_op_image(op, "style", style, spath, err))
        return fail("neural_style_score: style " + err);
    Stats a = image_stats(img), s = image_stats(style);
    double mean_dist = colour_dist(a.mean, s.mean);
    double std_dist = colour_dist(a.stddev, s.stddev);
    auto pa = extract_palette(img, 6), ps = extract_palette(style, 6);
    double pal_dist = 0;
    for (auto& e : pa) {
        double best = 1e30;
        for (auto& t : ps) best = std::min(best, colour_dist(e.rgb, t.rgb));
        pal_dist += best * e.coverage;
    }
    double score = clamp01(1.0 - (0.4 * mean_dist / 0.4 + 0.3 * std_dist / 0.25 +
                                  0.3 * pal_dist / 0.35));
    json data = {{"image", path}, {"style", spath}, {"style_score", score},
                 {"mean_colour_distance", mean_dist},
                 {"std_distance", std_dist},
                 {"palette_distance", pal_dist},
                 {"saturation_delta", std::fabs(a.sat_mean - s.sat_mean)},
                 {"contrast_delta", std::fabs(a.lum_std - s.lum_std)}};
    std::string ref_path = req_str(op, "reference");
    if (!ref_path.empty()) {
        Image ref;
        if (!load_image(ref_path, ref, err))
            return fail("neural_style_score: reference " + err);
        data["content_preservation"] = edge_correlation(ref, img);
        data["reference"] = ref_path;
    }
    return ok("style score " + std::to_string(score), data);
}

namespace {
// Score one candidate image against a brief (+ defect penalty).
json score_candidate(const std::string& path, const std::string& label,
                     const Brief& b, std::string& err) {
    Image img;
    if (!load_image(path, img, err)) return json();
    Conformance cf = measure_conformance(img, b);
    Defects d = measure_defects(img);
    double total = clamp01(0.8 * cf.score + 0.2 * (1.0 - d.score));
    return {{"path", path}, {"label", label}, {"score", total},
            {"conformance", cf.score}, {"defect_score", d.score},
            {"failures", conformance_json(cf, b)["failures"]}};
}

bool candidate_list(const json& op, std::vector<std::pair<std::string, std::string>>& out,
                    std::string& err) {
    if (op.contains("candidates") && op["candidates"].is_array()) {
        for (const auto& c : op["candidates"]) {
            if (c.is_string()) out.push_back({c.get<std::string>(), c.get<std::string>()});
            else if (c.is_object() && c.contains("path"))
                out.push_back({c["path"].get<std::string>(),
                               c.value("label", c["path"].get<std::string>())});
            else { err = "candidates entries must be paths or {path,label}"; return false; }
        }
    } else if (op.contains("paths") && op["paths"].is_array()) {
        for (const auto& c : op["paths"])
            if (c.is_string()) out.push_back({c.get<std::string>(), c.get<std::string>()});
    }
    if (out.empty()) { err = "needs \"candidates\" or \"paths\" (non-empty)"; return false; }
    if (out.size() > 64) { err = "at most 64 candidates"; return false; }
    return true;
}
}  // namespace

NeuralDepthResult neural_variation_rank_op(const Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err)) return fail("neural_variation_rank: " + err);
    std::vector<std::pair<std::string, std::string>> cands;
    if (!candidate_list(op, cands, err)) return fail("neural_variation_rank: " + err);
    json ranked = json::array();
    for (auto& c : cands) {
        json s = score_candidate(c.first, c.second, b, err);
        if (s.is_null()) return fail("neural_variation_rank: " + err);
        ranked.push_back(s);
    }
    std::sort(ranked.begin(), ranked.end(), [](const json& a, const json& c) {
        return a["score"].get<double>() > c["score"].get<double>();
    });
    for (size_t i = 0; i < ranked.size(); ++i) ranked[i]["rank"] = static_cast<int>(i) + 1;
    return ok("ranked " + std::to_string(ranked.size()) + " variations; winner " +
                  ranked[0]["label"].get<std::string>(),
              {{"ranked", ranked}, {"winner", ranked[0]},
               {"scoring", "0.8*conformance + 0.2*(1-defect_score)"}});
}

NeuralDepthResult neural_variation_compare_op(const Scene& scene, const json& op) {
    (void)scene;
    std::vector<std::pair<std::string, std::string>> cands;
    std::string err;
    if (!candidate_list(op, cands, err)) return fail("neural_variation_compare: " + err);
    std::vector<Image> imgs;
    for (auto& c : cands) {
        Image img;
        if (!load_image(c.first, img, err)) return fail("neural_variation_compare: " + err);
        imgs.push_back(std::move(img));
    }
    json pairs = json::array();
    double min_d = 1e30, max_d = 0, sum = 0; int np = 0;
    for (size_t i = 0; i < imgs.size(); ++i)
        for (size_t j = i + 1; j < imgs.size(); ++j) {
            Stats a = image_stats(imgs[i]), s = image_stats(imgs[j]);
            double d = colour_dist(a.mean, s.mean) +
                       0.5 * std::fabs(a.lum_std - s.lum_std) +
                       0.5 * (1.0 - std::max(-1.0, edge_correlation(imgs[i], imgs[j])));
            pairs.push_back({{"a", cands[i].second}, {"b", cands[j].second},
                             {"distance", d}});
            min_d = std::min(min_d, d); max_d = std::max(max_d, d);
            sum += d; ++np;
        }
    return ok("compared " + std::to_string(imgs.size()) + " variations",
              {{"pairs", pairs},
               {"diversity_mean_distance", np ? sum / np : 0.0},
               {"diversity_min_distance", np ? min_d : 0.0},
               {"diversity_max_distance", max_d},
               {"near_duplicates", np && min_d < 0.05},
               {"method", "mean-colour + contrast + edge-correlation distance"}});
}

namespace {
const json* find_provenance(const Scene& scene, const json& op, std::string& key) {
    const json& store = scene.genpipe.provenance;
    if (!store.is_object() || store.empty()) return nullptr;
    key = req_str(op, "artifact");
    if (key.empty()) key = req_str(op, "path");
    if (!key.empty()) {
        if (store.contains(key)) return &store[key];
        // Fall back to basename match.
        for (auto it = store.begin(); it != store.end(); ++it) {
            const std::string& k = it.key();
            size_t slash = k.find_last_of('/');
            std::string base = slash == std::string::npos ? k : k.substr(slash + 1);
            if (base == key) { key = k; return &it.value(); }
        }
        return nullptr;
    }
    // Latest by tick.
    const json* best = nullptr;
    long long best_tick = -1;
    for (auto it = store.begin(); it != store.end(); ++it) {
        long long t = it.value().value("tick", 0LL);
        if (t >= best_tick) { best_tick = t; best = &it.value(); key = it.key(); }
    }
    return best;
}
}  // namespace

NeuralDepthResult generation_provenance_op(const Scene& scene, const json& op) {
    std::string key;
    const json* rec = find_provenance(scene, op, key);
    if (!rec)
        return fail("generation_provenance: no provenance record" +
                    (key.empty() ? std::string(" in scene")
                                 : " for \"" + key + "\""));
    json data = {{"artifact", key}, {"record", *rec}};
    bool present = false;
    std::string hash = sha256_of_file(key, present);
    data["file_present"] = present;
    if (present) {
        data["file_sha256"] = hash;
        std::string recorded = rec->value("output_sha256", std::string());
        data["hash_matches_record"] = !recorded.empty() && recorded == hash;
    }
    return ok("provenance for " + key, data);
}

NeuralDepthResult neural_repro_check_op(const Scene& scene, const json& op) {
    std::string key;
    const json* rec = find_provenance(scene, op, key);
    if (!rec) return fail("neural_repro_check: no provenance record found");
    json missing = json::array();
    for (const char* field : {"checkpoint", "revision", "prompt", "seed",
                              "width", "height", "steps", "guidance",
                              "output_sha256"})
        if (!rec->contains(field)) missing.push_back(field);
    bool present = false;
    std::string hash = sha256_of_file(key, present);
    std::string recorded = rec->value("output_sha256", std::string());
    bool hash_ok = present && !recorded.empty() && recorded == hash;
    bool reproducible = missing.empty();
    json data = {{"artifact", key}, {"record_complete", missing.empty()},
                 {"missing_fields", missing}, {"file_present", present},
                 {"hash_matches_record", hash_ok},
                 {"reproducible", reproducible},
                 {"note", "same seed/prompt/size/steps/guidance/threads/weights "
                          "reproduce byte-identical PNG on the same host "
                          "(v4.5 backend property); this op verifies the "
                          "record carries everything needed and the file "
                          "still hashes to the record"}};
    return ok(reproducible ? "reproducible record for " + key
                           : "record for " + key + " is incomplete",
              data);
}

namespace {
json evaluate_gate(const Scene& scene, const json& op, std::string& err) {
    Image img; std::string path;
    if (!load_op_image(op, "image", img, path, err)) return json();
    double min_conf = req_num(op, "min_conformance", 0.5);
    double max_defect = req_num(op, "max_defect", 0.5);
    bool require_prov = op.value("require_provenance", false);
    json checks = json::array();
    bool pass = true;
    Brief b;
    bool have_brief = op.contains("brief") || op.contains("brief_def") ||
                      op.contains("palette") || op.contains("pattern");
    if (have_brief) {
        if (!resolve_brief(scene, op, b, err)) return json();
        Conformance cf = measure_conformance(img, b);
        bool okc = cf.score >= min_conf;
        pass = pass && okc;
        checks.push_back({{"check", "conformance"}, {"value", cf.score},
                          {"threshold", min_conf}, {"pass", okc},
                          {"failures", conformance_json(cf, b)["failures"]}});
    }
    Defects d = measure_defects(img);
    bool okd = d.score <= max_defect;
    pass = pass && okd;
    checks.push_back({{"check", "defect_score"}, {"value", d.score},
                      {"threshold", max_defect}, {"pass", okd}});
    if (require_prov) {
        json lookup = op;
        lookup["artifact"] = path;
        std::string key;
        const json* rec = find_provenance(scene, lookup, key);
        bool okp = rec != nullptr;
        pass = pass && okp;
        checks.push_back({{"check", "provenance"}, {"pass", okp},
                          {"artifact", path}});
    }
    return {{"image", path}, {"pass", pass}, {"checks", checks}};
}
}  // namespace

NeuralDepthResult neural_gate_op(const Scene& scene, const json& op) {
    std::string err;
    json data = evaluate_gate(scene, op, err);
    if (data.is_null()) return fail("neural_gate: " + err);
    bool pass = data["pass"].get<bool>();
    return ok(pass ? "gate PASS for " + data["image"].get<std::string>()
                   : "gate FAIL for " + data["image"].get<std::string>() +
                         " (see checks; asset refused by name, not shipped)",
              data);
}

NeuralDepthResult neural_audit_op(const Scene& scene, const json& op) {
    (void)op;
    const GenPipeState& g = scene.genpipe;
    int prov_total = 0, prov_complete = 0, prov_hash_ok = 0, prov_files = 0;
    json artifacts = json::array();
    if (g.provenance.is_object())
        for (auto it = g.provenance.begin(); it != g.provenance.end(); ++it) {
            ++prov_total;
            const json& rec = it.value();
            bool complete = rec.contains("checkpoint") && rec.contains("seed") &&
                            rec.contains("prompt") && rec.contains("output_sha256");
            if (complete) ++prov_complete;
            bool present = false;
            std::string hash = sha256_of_file(it.key(), present);
            bool hash_ok = present &&
                rec.value("output_sha256", std::string()) == hash;
            if (present) ++prov_files;
            if (hash_ok) ++prov_hash_ok;
            artifacts.push_back({{"artifact", it.key()}, {"complete", complete},
                                 {"file_present", present},
                                 {"hash_matches", hash_ok},
                                 {"brief", rec.value("brief", std::string())},
                                 {"conformance", rec.value("conformance", -1.0)}});
        }
    int gate_total = 0, gate_pass = 0;
    if (g.neural_gates.is_object())
        for (auto it = g.neural_gates.begin(); it != g.neural_gates.end(); ++it) {
            ++gate_total;
            if (it.value().value("pass", false)) ++gate_pass;
        }
    json data = {
        {"provenance_records", prov_total},
        {"provenance_complete", prov_complete},
        {"provenance_files_present", prov_files},
        {"provenance_hash_matches", prov_hash_ok},
        {"briefs", g.neural_briefs.is_object() ? g.neural_briefs.size() : 0},
        {"variation_sets", g.neural_sets.is_object() ? g.neural_sets.size() : 0},
        {"gate_verdicts", gate_total},
        {"gate_passes", gate_pass},
        {"quarantined", g.quarantine.is_array() ? g.quarantine.size() : 0},
        {"artifacts", artifacts}};
    return ok("neural audit: " + std::to_string(prov_total) + " provenance records, " +
                  std::to_string(gate_pass) + "/" + std::to_string(gate_total) +
                  " gates passed",
              data);
}

// --- mutating ops --------------------------------------------------------

NeuralDepthResult neural_brief_create_op(Scene& scene, const json& op) {
    Brief b; std::string err;
    json def = op.contains("brief_def") ? op["brief_def"] : op;
    if (!brief_from_json(def, b, err)) return fail("neural_brief_create: " + err);
    if (b.name.empty()) b.name = req_str(op, "name");
    if (b.name.empty()) return fail("neural_brief_create: needs a brief \"name\"");
    GenPipeState& g = scene.genpipe;
    if (!g.neural_briefs.is_object()) g.neural_briefs = json::object();
    bool existed = g.neural_briefs.contains(b.name);
    if (existed && !op.value("overwrite", false))
        return fail("neural_brief_create: brief \"" + b.name +
                    "\" exists (overwrite:true to replace)");
    json stored = brief_to_json(b);
    stored["tick"] = ++g.seq;
    g.neural_briefs[b.name] = stored;
    return ok(std::string(existed ? "replaced" : "created") + " brief \"" + b.name + "\"",
              {{"brief", stored}, {"compiled", compile_prompt(b)}});
}

NeuralDepthResult neural_brief_remove_op(Scene& scene, const json& op) {
    std::string name = req_str(op, "brief");
    if (name.empty()) name = req_str(op, "name");
    GenPipeState& g = scene.genpipe;
    if (name.empty() || !g.neural_briefs.is_object() ||
        !g.neural_briefs.contains(name))
        return fail("neural_brief_remove: no stored brief \"" + name + "\"");
    g.neural_briefs.erase(name);
    ++g.seq;
    return ok("removed brief \"" + name + "\"", {{"removed", name}});
}

namespace {
// Generate one image through the real backend; refusal propagates.
bool generate_into(Scene& scene, const json& gen_op, json& gen_data,
                   std::string& err) {
    GenPipeResult r = gen_neural_generate_op(scene, gen_op);
    if (!r.ok) { err = r.message; return false; }
    gen_data = r.data;
    return true;
}

json gen_op_from_brief(const Brief& b, const std::string& out, long long seed) {
    json compiled = compile_prompt(b);
    return {{"op", "gen_neural_generate"},
            {"prompt", compiled["prompt"]},
            {"negative_prompt", compiled["negative_prompt"]},
            {"out", out}, {"seed", seed},
            {"width", b.size}, {"height", b.size},
            {"steps", 4}, {"guidance", 8.0}};
}

void annotate_provenance(Scene& scene, const std::string& path, const Brief& b,
                         double conformance) {
    GenPipeState& g = scene.genpipe;
    if (g.provenance.is_object() && g.provenance.contains(path)) {
        g.provenance[path]["brief"] = b.name;
        g.provenance[path]["brief_def"] = brief_to_json(b);
        g.provenance[path]["conformance"] = conformance;
    }
}
}  // namespace

NeuralDepthResult neural_texture_direct_op(Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err)) return fail("neural_texture_direct: " + err);
    std::string out = req_str(op, "out");
    if (out.empty()) return fail("neural_texture_direct: needs \"out\" PNG path");
    long long seed = op.contains("seed")
        ? static_cast<long long>(req_num(op, "seed", b.seed)) : b.seed;
    json gen_data;
    if (!generate_into(scene, gen_op_from_brief(b, out, seed), gen_data, err))
        return fail("neural_texture_direct: " + err);
    Image img;
    if (!load_image(out, img, err))
        return fail("neural_texture_direct: generated but unreadable: " + err);
    Conformance cf = measure_conformance(img, b);
    annotate_provenance(scene, out, b, cf.score);
    json data = {{"out", out}, {"generated", true},
                 {"conformance", conformance_json(cf, b)},
                 {"generation", gen_data}};
    double min_conf = req_num(op, "min_conformance", -1);
    if (min_conf >= 0) {
        bool pass = cf.score >= min_conf;
        data["gate"] = {{"min_conformance", min_conf}, {"pass", pass}};
        if (!pass && op.value("quarantine_on_fail", false)) {
            GenPipeState& g = scene.genpipe;
            if (!g.quarantine.is_array()) g.quarantine = json::array();
            g.quarantine.push_back(
                {{"id", out}, {"class", "neural_conformance"},
                 {"reason", "conformance " + std::to_string(cf.score) +
                                " below " + std::to_string(min_conf)},
                 {"artifact", out}, {"tick", ++g.seq}});
            data["quarantined"] = true;
        }
        if (!pass && op.value("require_pass", false)) {
            NeuralDepthResult r = fail(
                "neural_texture_direct: generated " + out +
                " but conformance " + std::to_string(cf.score) + " < " +
                std::to_string(min_conf) + " — refused by gate, file left "
                "on disk with provenance for inspection");
            r.data = data;
            return r;
        }
    }
    return ok("directed generation -> " + out + ", conformance " +
                  std::to_string(cf.score),
              data);
}

NeuralDepthResult neural_style_transfer_measured_op(Scene& scene, const json& op) {
    std::string mode = req_str(op, "mode");
    if (mode.empty()) mode = "statistical";
    std::string out = req_str(op, "out");
    if (out.empty())
        return fail("neural_style_transfer_measured: needs \"out\" PNG path");
    Image img; std::string path, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_style_transfer_measured: " + err);
    if (mode == "neural") {
        // Backend is text-to-image; regeneration is real but is not
        // img2img transfer. Named as such in the result.
        Brief b;
        if (!resolve_brief(scene, op, b, err))
            return fail("neural_style_transfer_measured: neural mode needs a "
                        "brief: " + err);
        json gen_data;
        if (!generate_into(scene, gen_op_from_brief(b, out, b.seed), gen_data, err))
            return fail("neural_style_transfer_measured: " + err);
        Image gen;
        if (!load_image(out, gen, err))
            return fail("neural_style_transfer_measured: " + err);
        double content = edge_correlation(img, gen);
        Conformance cf = measure_conformance(gen, b);
        annotate_provenance(scene, out, b, cf.score);
        return ok("neural regeneration in brief style -> " + out,
                  {{"out", out}, {"mode", "neural_regeneration"},
                   {"honesty", "backend is text-to-image; this is regeneration "
                               "from the style brief, not img2img transfer"},
                   {"content_preservation", content},
                   {"conformance", conformance_json(cf, b)},
                   {"generation", gen_data}});
    }
    if (mode != "statistical")
        return fail("neural_style_transfer_measured: unknown mode \"" + mode +
                    "\" (statistical|neural)");
    Image style; std::string spath;
    if (!load_op_image(op, "style", style, spath, err))
        return fail("neural_style_transfer_measured: style " + err);
    double strength = clamp01(req_num(op, "strength", 1.0));
    Stats a = image_stats(img), s = image_stats(style);
    Image result = img;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const uint8_t* p = img.px(x, y);
            uint8_t* q = result.px(x, y);
            for (int c = 0; c < 3; ++c) {
                double v = p[c] / 255.0;
                double transferred = s.stddev[c] > 1e-9 && a.stddev[c] > 1e-9
                    ? (v - a.mean[c]) * (s.stddev[c] / a.stddev[c]) + s.mean[c]
                    : v + (s.mean[c] - a.mean[c]);
                q[c] = static_cast<uint8_t>(
                    clamp255((v + (transferred - v) * strength) * 255.0));
            }
        }
    if (!save_image(result, out, err))
        return fail("neural_style_transfer_measured: " + err);
    double content = edge_correlation(img, result);
    Stats after = image_stats(result);
    double style_before = colour_dist(a.mean, s.mean);
    double style_after = colour_dist(after.mean, s.mean);
    return ok("statistical style transfer -> " + out,
              {{"out", out}, {"mode", "statistical"},
               {"honesty", "Reinhard mean/std colour transfer, NOT neural "
                           "inference; neural mode regenerates through the "
                           "backend"},
               {"strength", strength},
               {"content_preservation", content},
               {"mean_colour_distance_before", style_before},
               {"mean_colour_distance_after", style_after}});
}

NeuralDepthResult neural_variation_set_op(Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err)) return fail("neural_variation_set: " + err);
    std::string dir = req_str(op, "out_dir");
    if (dir.empty()) return fail("neural_variation_set: needs \"out_dir\"");
    int count = static_cast<int>(req_num(op, "count", 4));
    if (count < 2 || count > 16)
        return fail("neural_variation_set: count must be 2..16 (CPU inference "
                    "is slow; each variation is a full generation)");
    std::string set_name = req_str(op, "name");
    if (set_name.empty()) set_name = b.name.empty() ? "variations" : b.name;
    uint64_t state = static_cast<uint64_t>(b.seed) ^ 0x6b696c6e7aull;
    json ranked = json::array();
    for (int i = 0; i < count; ++i) {
        long long seed = static_cast<long long>(splitmix64(state) % 1000000000ull);
        std::string out = dir + "/" + set_name + "_" + std::to_string(i) + ".png";
        json gen_data;
        if (!generate_into(scene, gen_op_from_brief(b, out, seed), gen_data, err))
            return fail("neural_variation_set: variation " + std::to_string(i) +
                        " refused: " + err +
                        (i ? " (" + std::to_string(i) +
                                 " earlier variations generated and recorded)"
                           : ""));
        Image img;
        if (!load_image(out, img, err))
            return fail("neural_variation_set: " + err);
        Conformance cf = measure_conformance(img, b);
        annotate_provenance(scene, out, b, cf.score);
        json s = score_candidate(out, set_name + "_" + std::to_string(i), b, err);
        s["seed"] = seed;
        ranked.push_back(s);
    }
    std::sort(ranked.begin(), ranked.end(), [](const json& a, const json& c) {
        return a["score"].get<double>() > c["score"].get<double>();
    });
    for (size_t i = 0; i < ranked.size(); ++i) ranked[i]["rank"] = static_cast<int>(i) + 1;
    GenPipeState& g = scene.genpipe;
    if (!g.neural_sets.is_object()) g.neural_sets = json::object();
    json record = {{"name", set_name}, {"brief", brief_to_json(b)},
                   {"ranked", ranked}, {"winner", ranked[0]["path"]},
                   {"tick", ++g.seq}};
    g.neural_sets[set_name] = record;
    return ok("variation set \"" + set_name + "\": winner " +
                  ranked[0]["path"].get<std::string>() + " score " +
                  std::to_string(ranked[0]["score"].get<double>()),
              record);
}

NeuralDepthResult neural_variation_select_op(Scene& scene, const json& op) {
    GenPipeState& g = scene.genpipe;
    std::string set_name = req_str(op, "set");
    std::string pick = req_str(op, "path");
    json ranked;
    if (!set_name.empty()) {
        if (!g.neural_sets.is_object() || !g.neural_sets.contains(set_name))
            return fail("neural_variation_select: no variation set \"" + set_name + "\"");
        ranked = g.neural_sets[set_name]["ranked"];
    } else {
        // Rank ad-hoc candidates, then select.
        Brief b; std::string err;
        if (!resolve_brief(scene, op, b, err))
            return fail("neural_variation_select: " + err);
        std::vector<std::pair<std::string, std::string>> cands;
        if (!candidate_list(op, cands, err))
            return fail("neural_variation_select: " + err);
        ranked = json::array();
        for (auto& c : cands) {
            json s = score_candidate(c.first, c.second, b, err);
            if (s.is_null()) return fail("neural_variation_select: " + err);
            ranked.push_back(s);
        }
        std::sort(ranked.begin(), ranked.end(), [](const json& a, const json& c) {
            return a["score"].get<double>() > c["score"].get<double>();
        });
    }
    json chosen;
    for (const auto& r : ranked)
        if (pick.empty() || r["path"].get<std::string>() == pick) { chosen = r; break; }
    if (chosen.is_null())
        return fail("neural_variation_select: \"" + pick + "\" is not in the set");
    std::string chosen_path = chosen["path"].get<std::string>();
    if (g.provenance.is_object() && g.provenance.contains(chosen_path)) {
        g.provenance[chosen_path]["selected"] = true;
        g.provenance[chosen_path]["selection_score"] = chosen["score"];
        g.provenance[chosen_path]["selection_tick"] = ++g.seq;
    }
    if (!set_name.empty()) g.neural_sets[set_name]["selected"] = chosen_path;
    return ok("selected " + chosen_path,
              {{"selected", chosen}, {"set", set_name}, {"ranked", ranked}});
}

NeuralDepthResult neural_inpaint_repair_op(Scene& scene, const json& op) {
    (void)scene;
    std::string mode = req_str(op, "mode");
    if (mode == "neural")
        return fail("neural_inpaint_repair: the CPU backend is text-to-image "
                    "only and has no inpainting model; refusing to dress "
                    "classical fill as neural inference. Use mode "
                    "\"classical\" (harmonic diffusion, labelled) or "
                    "regenerate with neural_texture_direct");
    if (!mode.empty() && mode != "classical")
        return fail("neural_inpaint_repair: unknown mode \"" + mode +
                    "\" (classical|neural)");
    Image img; std::string path, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_inpaint_repair: " + err);
    std::string out = req_str(op, "out");
    if (out.empty()) return fail("neural_inpaint_repair: needs \"out\" PNG path");
    std::vector<uint8_t> mask(static_cast<size_t>(img.w) * img.h, 0);
    std::string mask_path = req_str(op, "mask");
    if (!mask_path.empty()) {
        Image m;
        if (!load_image(mask_path, m, err))
            return fail("neural_inpaint_repair: mask " + err);
        if (m.w != img.w || m.h != img.h)
            return fail("neural_inpaint_repair: mask size " +
                        std::to_string(m.w) + "x" + std::to_string(m.h) +
                        " != image " + std::to_string(img.w) + "x" +
                        std::to_string(img.h));
        for (int y = 0; y < img.h; ++y)
            for (int x = 0; x < img.w; ++x)
                mask[static_cast<size_t>(y) * img.w + x] =
                    luminance(m.px(x, y)) > 0.5 ? 1 : 0;
    } else if (op.contains("rect") && op["rect"].is_array() &&
               op["rect"].size() == 4) {
        int x0 = op["rect"][0].get<int>(), y0 = op["rect"][1].get<int>();
        int x1 = op["rect"][2].get<int>(), y1 = op["rect"][3].get<int>();
        x0 = std::max(0, x0); y0 = std::max(0, y0);
        x1 = std::min(img.w - 1, x1); y1 = std::min(img.h - 1, y1);
        if (x1 < x0 || y1 < y0) return fail("neural_inpaint_repair: empty rect");
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                mask[static_cast<size_t>(y) * img.w + x] = 1;
    } else {
        return fail("neural_inpaint_repair: needs \"mask\" PNG or \"rect\" [x0,y0,x1,y1]");
    }
    long masked = 0;
    for (uint8_t v : mask) masked += v;
    if (masked == 0) return fail("neural_inpaint_repair: mask is empty");
    if (masked == static_cast<long>(img.w) * img.h)
        return fail("neural_inpaint_repair: mask covers whole image; nothing "
                    "to diffuse from");
    Defects before = measure_defects(img);
    // Harmonic diffusion: masked pixels relax to neighbour mean.
    std::vector<std::array<double, 3>> work(static_cast<size_t>(img.w) * img.h);
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const uint8_t* p = img.px(x, y);
            work[static_cast<size_t>(y) * img.w + x] = {
                p[0] / 255.0, p[1] / 255.0, p[2] / 255.0};
        }
    const int iterations = static_cast<int>(req_num(op, "iterations", 400));
    double residual = 0;
    for (int it = 0; it < iterations; ++it) {
        residual = 0;
        for (int y = 0; y < img.h; ++y)
            for (int x = 0; x < img.w; ++x) {
                size_t i = static_cast<size_t>(y) * img.w + x;
                if (!mask[i]) continue;
                std::array<double, 3> sum{0, 0, 0};
                int cnt = 0;
                const int dx[4] = {1, -1, 0, 0}, dy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    int nx = x + dx[d], ny = y + dy[d];
                    if (nx < 0 || ny < 0 || nx >= img.w || ny >= img.h) continue;
                    auto& nb = work[static_cast<size_t>(ny) * img.w + nx];
                    for (int c = 0; c < 3; ++c) sum[c] += nb[c];
                    ++cnt;
                }
                for (int c = 0; c < 3; ++c) {
                    double target = sum[c] / cnt;
                    residual = std::max(residual, std::fabs(target - work[i][c]));
                    work[i][c] = target;
                }
            }
        if (residual < 1e-6) break;
    }
    Image result = img;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            size_t i = static_cast<size_t>(y) * img.w + x;
            if (!mask[i]) continue;
            uint8_t* q = result.px(x, y);
            for (int c = 0; c < 3; ++c)
                q[c] = static_cast<uint8_t>(clamp255(work[i][c] * 255.0));
        }
    if (!save_image(result, out, err)) return fail("neural_inpaint_repair: " + err);
    Defects after = measure_defects(result);
    return ok("classical inpaint repair -> " + out,
              {{"out", out}, {"mode", "classical"},
               {"honesty", "harmonic diffusion fill, NOT neural inference"},
               {"masked_pixels", masked},
               {"iterations_run", iterations}, {"residual", residual},
               {"defects_before", defects_json(before)},
               {"defects_after", defects_json(after)}});
}

NeuralDepthResult neural_texture_grade_op(Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err)) return fail("neural_texture_grade: " + err);
    Image img; std::string path;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_texture_grade: " + err);
    std::string out = req_str(op, "out");
    if (out.empty()) return fail("neural_texture_grade: needs \"out\" PNG path");
    double strength = clamp01(req_num(op, "strength", 0.7));
    Conformance before = measure_conformance(img, b);
    Stats st = image_stats(img);
    std::array<double, 3> target_mean = st.mean;
    if (!b.palette.empty()) {
        target_mean = {0, 0, 0};
        for (auto& c : b.palette)
            for (int ch = 0; ch < 3; ++ch) target_mean[ch] += c[ch] / b.palette.size();
    }
    double target_std = b.contrast >= 0 ? b.contrast : st.lum_std;
    double scale = st.lum_std > 1e-9 ? target_std / st.lum_std : 1.0;
    scale = 1.0 + (scale - 1.0) * strength;
    Image result = img;
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const uint8_t* p = img.px(x, y);
            uint8_t* q = result.px(x, y);
            for (int c = 0; c < 3; ++c) {
                double v = p[c] / 255.0;
                double shifted = v + (target_mean[c] - st.mean[c]) * strength;
                double graded = st.mean[c] + (shifted - st.mean[c]) * scale;
                q[c] = static_cast<uint8_t>(clamp255(graded * 255.0));
            }
        }
    if (!save_image(result, out, err)) return fail("neural_texture_grade: " + err);
    Conformance after = measure_conformance(result, b);
    return ok("graded toward brief -> " + out + ", conformance " +
                  std::to_string(before.score) + " -> " +
                  std::to_string(after.score),
              {{"out", out}, {"strength", strength},
               {"conformance_before", conformance_json(before, b)},
               {"conformance_after", conformance_json(after, b)}});
}

NeuralDepthResult neural_seam_repair_op(Scene& scene, const json& op) {
    (void)scene;
    Image img; std::string path, err;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_seam_repair: " + err);
    std::string out = req_str(op, "out");
    if (out.empty()) return fail("neural_seam_repair: needs \"out\" PNG path");
    int blend = static_cast<int>(req_num(op, "blend_px", 16));
    blend = std::max(1, std::min(blend, std::min(img.w, img.h) / 2));
    double seam_before = seam_error(img, nullptr, nullptr);
    Image result = img;
    // Crossfade wrap: blend each edge band with the opposite edge so
    // the wrap boundary becomes continuous by construction.
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < blend; ++x) {
            double t = 0.5 * (1.0 - static_cast<double>(x) / blend);
            const uint8_t* a = img.px(x, y);
            const uint8_t* b = img.px(img.w - 1 - x, y);
            uint8_t* qa = result.px(x, y);
            uint8_t* qb = result.px(img.w - 1 - x, y);
            for (int c = 0; c < 3; ++c) {
                qa[c] = static_cast<uint8_t>(clamp255(a[c] * (1 - t) + b[c] * t));
                qb[c] = static_cast<uint8_t>(clamp255(b[c] * (1 - t) + a[c] * t));
            }
        }
    Image stage = result;
    for (int x = 0; x < img.w; ++x)
        for (int y = 0; y < blend; ++y) {
            double t = 0.5 * (1.0 - static_cast<double>(y) / blend);
            const uint8_t* a = stage.px(x, y);
            const uint8_t* b = stage.px(x, img.h - 1 - y);
            uint8_t* qa = result.px(x, y);
            uint8_t* qb = result.px(x, img.h - 1 - y);
            for (int c = 0; c < 3; ++c) {
                qa[c] = static_cast<uint8_t>(clamp255(a[c] * (1 - t) + b[c] * t));
                qb[c] = static_cast<uint8_t>(clamp255(b[c] * (1 - t) + a[c] * t));
            }
        }
    if (!save_image(result, out, err)) return fail("neural_seam_repair: " + err);
    double seam_after = seam_error(result, nullptr, nullptr);
    return ok("seam repair -> " + out + ", seam error " +
                  std::to_string(seam_before) + " -> " + std::to_string(seam_after),
              {{"out", out}, {"blend_px", blend},
               {"seam_error_before", seam_before},
               {"seam_error_after", seam_after},
               {"tileable_after", seam_after <= 0.08}});
}

NeuralDepthResult neural_provenance_record_op(Scene& scene, const json& op) {
    std::string path = req_str(op, "artifact");
    if (path.empty()) path = req_str(op, "path");
    if (path.empty()) return fail("neural_provenance_record: needs \"artifact\" path");
    bool present = false;
    std::string hash = sha256_of_file(path, present);
    if (!present)
        return fail("neural_provenance_record: artifact not found: " + path +
                    " (refusing to record provenance for a missing file)");
    GenPipeState& g = scene.genpipe;
    if (!g.provenance.is_object()) g.provenance = json::object();
    json rec = {{"checkpoint", req_str(op, "checkpoint")},
                {"revision", req_str(op, "revision")},
                {"licence", req_str(op, "licence")},
                {"runtime", req_str(op, "runtime")},
                {"prompt", req_str(op, "prompt")},
                {"seed", static_cast<long long>(req_num(op, "seed", 0))},
                {"width", static_cast<int>(req_num(op, "width", 0))},
                {"height", static_cast<int>(req_num(op, "height", 0))},
                {"steps", static_cast<int>(req_num(op, "steps", 0))},
                {"guidance", req_num(op, "guidance", 0)},
                {"brief", req_str(op, "brief")},
                {"output_sha256", hash},
                {"source", "caller-supplied record; hash computed from file"},
                {"tick", ++g.seq}};
    if (rec["checkpoint"].get<std::string>().empty())
        return fail("neural_provenance_record: needs \"checkpoint\" (model identity)");
    g.provenance[path] = rec;
    if (!g.lineage.is_array()) g.lineage = json::array();
    g.lineage.push_back({{"artifact", path}, {"stage", "neural_provenance_record"},
                         {"parent", rec["checkpoint"]}, {"tick", g.seq}});
    return ok("provenance recorded for " + path,
              {{"artifact", path}, {"record", rec}});
}

NeuralDepthResult neural_gate_record_op(Scene& scene, const json& op) {
    std::string err;
    json verdict = evaluate_gate(scene, op, err);
    if (verdict.is_null()) return fail("neural_gate_record: " + err);
    GenPipeState& g = scene.genpipe;
    if (!g.neural_gates.is_object()) g.neural_gates = json::object();
    std::string image = verdict["image"].get<std::string>();
    verdict["tick"] = ++g.seq;
    g.neural_gates[image] = verdict;
    bool pass = verdict["pass"].get<bool>();
    if (!pass && op.value("quarantine_on_fail", true)) {
        if (!g.quarantine.is_array()) g.quarantine = json::array();
        g.quarantine.push_back(
            {{"id", image}, {"class", "neural_gate"},
             {"reason", "neural gate failed (see neural_gates verdict)"},
             {"artifact", image}, {"tick", g.seq}});
        verdict["quarantined"] = true;
    }
    return ok(pass ? "gate PASS recorded for " + image
                   : "gate FAIL recorded for " + image + " (quarantined)",
              verdict);
}

NeuralDepthResult neural_repair_pass_op(Scene& scene, const json& op) {
    Brief b; std::string err;
    if (!resolve_brief(scene, op, b, err)) return fail("neural_repair_pass: " + err);
    Image img; std::string path;
    if (!load_op_image(op, "image", img, path, err))
        return fail("neural_repair_pass: " + err);
    std::string out = req_str(op, "out");
    if (out.empty()) return fail("neural_repair_pass: needs \"out\" PNG path");
    Conformance conf_before = measure_conformance(img, b);
    Defects def_before = measure_defects(img);
    // Step 1: seam repair in memory (same crossfade as the op).
    std::string tmp = out + ".seam.tmp.png";
    json seam_op = {{"op", "neural_seam_repair"}, {"image", path}, {"out", tmp},
                    {"blend_px", req_num(op, "blend_px", 16)}};
    NeuralDepthResult seam_r = neural_seam_repair_op(scene, seam_op);
    if (!seam_r.ok) return fail("neural_repair_pass: " + seam_r.message);
    // Step 2: grade toward brief.
    json grade_op = op;
    grade_op["op"] = "neural_texture_grade";
    grade_op["image"] = tmp;
    grade_op["out"] = out;
    NeuralDepthResult grade_r = neural_texture_grade_op(scene, grade_op);
    std::remove(tmp.c_str());
    if (!grade_r.ok) return fail("neural_repair_pass: " + grade_r.message);
    Image result;
    if (!load_image(out, result, err)) return fail("neural_repair_pass: " + err);
    Conformance conf_after = measure_conformance(result, b);
    Defects def_after = measure_defects(result);
    json gate_op = op;
    gate_op["image"] = out;
    json verdict = evaluate_gate(scene, gate_op, err);
    return ok("repair pass -> " + out + ", conformance " +
                  std::to_string(conf_before.score) + " -> " +
                  std::to_string(conf_after.score) + ", defect " +
                  std::to_string(def_before.score) + " -> " +
                  std::to_string(def_after.score),
              {{"out", out},
               {"conformance_before", conf_before.score},
               {"conformance_after", conf_after.score},
               {"defect_before", def_before.score},
               {"defect_after", def_after.score},
               {"seam", seam_r.data},
               {"gate", verdict}});
}

}  // namespace kiln
