// Family L neural backend — real CPU inference (v4.5 slice 6).
// See neural.hpp for the decision, model identity, licence and
// limits. This file is the whole backend: weight manifest with
// pinned SHA-256 hashes, CLIP byte-level BPE tokenizer, LCM
// scheduler, seeded noise, ONNX Runtime sessions (only when built
// with KILNZ_NEURAL), and the two ops. Without KILNZ_NEURAL the ops
// still exist and refuse by name, so the op surface is identical
// in both builds and check_op_sync cannot drift between them.

#include "neural.hpp"

#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <stb_image_write.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef KILNZ_NEURAL
#include <onnxruntime_cxx_api.h>
#endif

namespace kiln {
namespace {

// ---------------------------------------------------------------------------
// Model manifest. Every hash below was measured from the artifact
// itself: the four ONNX files carry HuggingFace LFS object ids
// (which are SHA-256 of file content) read from the repo tree API
// at the pinned revision, and the small files were hashed after
// download from that revision. tools/fetch_neural.py pins the same
// table; gen_neural_generate re-verifies before running.
// ---------------------------------------------------------------------------

constexpr const char* kModelId = "SimianLuo/LCM_Dreamshaper_v7";
constexpr const char* kModelRevision = "a85df6a8bd976cdd08b4fd8f3b73f229c9e54df5";
constexpr const char* kModelLicence = "mit";
constexpr const char* kRuntimeName = "onnxruntime";
constexpr const char* kRuntimeVersion = "1.20.1";

struct WeightFile {
    const char* rel_path;
    uint64_t bytes;
    const char* sha256;
};

constexpr WeightFile kWeights[] = {
    {"tokenizer/vocab.json", 1059962,
     "e089ad92ba36837a0d31433e555c8f45fe601ab5c221d4f607ded32d9f7a4349"},
    {"tokenizer/merges.txt", 524619,
     "9fd691f7c8039210e0fced15865466c65820d09b63988b0174bfe25de299051a"},
    {"scheduler/scheduler_config.json", 539,
     "53b92058338ac5bee0713c90078f5ae113fe4372ee4d0b728dc5ca6b02f10482"},
    {"text_encoder/config.json", 610,
     "52ecba4b372628a36c2f81ebb44168c4684c916e8379ecf7165d61746c326794"},
    {"text_encoder/model.onnx", 492588002,
     "767d3fad6f9d5c0067f420f7227cb2b9816b6237216d35dcad006bcad9a1f65c"},
    {"unet/config.json", 1734,
     "49af23f70a2c86813bf1840421207a5269f27b0cd00f26585957e18595cfb816"},
    {"unet/model.onnx", 1951153,
     "01c5869bc7cbf3fef1ec4a40415b1798860bb4bff4798bbef3c53e2f681471dd"},
    {"unet/model.onnx_data", 3438411520ull,
     "ef99ccc336de0e79f247fcb3d1398b3f3d1a02796916b88a351d7a83f570a31a"},
    {"vae_decoder/config.json", 651,
     "227351a7b39cccf60b28d965af26cc0204a80a84a59f367df57b9ad5bdd27c59"},
    {"vae_decoder/model.onnx", 198093688,
     "0ea3df9f76ff9de5cea29106f246bf9b71297d418b013404f91dae5a0ddba98e"},
};

std::string cache_dir() {
    if (const char* env = std::getenv("KILNZ_NEURAL_CACHE"); env && *env) return env;
    const char* home = std::getenv("HOME");
    std::string base = home && *home ? home : ".";
    return base + "/.cache/kilnz/neural";
}

std::string model_dir() { return cache_dir() + "/lcm-dreamshaper-v7"; }

bool file_size(const std::string& path, uint64_t& bytes_out) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) return false;
    bytes_out = static_cast<uint64_t>(st.st_size);
    return true;
}

// SHA-256 (FIPS 180-4). genpipe.cpp has its own copy in an
// anonymous namespace; weight verification here must be
// content-addressed with the same real hash, so the algorithm is
// implemented again rather than reaching into another module.
class Sha256 {
  public:
    Sha256() { reset(); }
    void reset() {
        h_ = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
              0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
        len_ = 0;
        buf_len_ = 0;
    }
    void update(const uint8_t* data, size_t n) {
        len_ += n;
        while (n > 0) {
            const size_t take = std::min(n, sizeof(buf_) - buf_len_);
            std::memcpy(buf_ + buf_len_, data, take);
            buf_len_ += take;
            data += take;
            n -= take;
            if (buf_len_ == sizeof(buf_)) {
                compress(buf_);
                buf_len_ = 0;
            }
        }
    }
    std::string finish_hex() {
        const uint64_t bits = len_ * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        pad = 0;
        while (buf_len_ != 56) update(&pad, 1);
        uint8_t lenbuf[8];
        for (int i = 0; i < 8; ++i) lenbuf[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
        // Feed the length without counting it in len_ again: update()
        // would corrupt bits, so compress the final block directly.
        std::memcpy(buf_ + 56, lenbuf, 8);
        compress(buf_);
        static const char* hex = "0123456789abcdef";
        std::string out;
        for (uint32_t v : h_)
            for (int i = 28; i >= 0; i -= 4) out += hex[(v >> i) & 0xf];
        return out;
    }

  private:
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void compress(const uint8_t* block) {
        static const uint32_t k[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
            0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
            0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
            0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
            0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
            0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
            0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
            0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
            0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = (uint32_t(block[4 * i]) << 24) | (uint32_t(block[4 * i + 1]) << 16) |
                   (uint32_t(block[4 * i + 2]) << 8) | uint32_t(block[4 * i + 3]);
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6],
                 hh = h_[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            const uint32_t ch = (e & f) ^ (~e & g);
            const uint32_t t1 = hh + s1 + ch + k[i] + w[i];
            const uint32_t s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const uint32_t t2 = s0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
        h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += hh;
    }
    std::array<uint32_t, 8> h_{};
    uint64_t len_ = 0;
    uint8_t buf_[64] = {};
    size_t buf_len_ = 0;
};

std::string sha256_file(const std::string& path, std::string& err) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        err = "cannot open " + path;
        return "";
    }
    Sha256 h;
    std::vector<char> buf(1 << 20);
    while (in) {
        in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const std::streamsize got = in.gcount();
        if (got > 0) h.update(reinterpret_cast<const uint8_t*>(buf.data()),
                               static_cast<size_t>(got));
    }
    if (in.bad()) {
        err = "read failed on " + path;
        return "";
    }
    return h.finish_hex();
}

uint64_t mem_available_bytes() {
    std::ifstream in("/proc/meminfo");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("MemAvailable:", 0) == 0) {
            return std::strtoull(line.c_str() + 13, nullptr, 10) * 1024ull;
        }
    }
    return 0;
}

GenPipeResult fail(const std::string& message) {
    GenPipeResult r;
    r.ok = false;
    r.message = message;
    return r;
}

GenPipeResult ok(const std::string& message, nlohmann::json data) {
    GenPipeResult r;
    r.ok = true;
    r.message = message;
    r.data = std::move(data);
    return r;
}

std::string req_str(const nlohmann::json& op, const char* key, const std::string& dflt = "") {
    if (!op.contains(key) || !op[key].is_string()) return dflt;
    return op[key].get<std::string>();
}

double req_num(const nlohmann::json& op, const char* key, double dflt) {
    if (!op.contains(key) || !op[key].is_number()) return dflt;
    return op[key].get<double>();
}

// ---------------------------------------------------------------------------
// Seeded noise: splitmix64 + Box-Muller. Deterministic per seed on
// every host (integer stream; the gaussian transform is the only
// floating-point step and is recorded as part of the backend).
// ---------------------------------------------------------------------------

struct Rng {
    uint64_t state;
    bool has_spare = false;
    double spare = 0.0;
    explicit Rng(uint64_t seed) : state(seed) {}
    uint64_t next_u64() {
        uint64_t z = (state += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return z ^ (z >> 31);
    }
    double next_uniform() {  // (0, 1]
        return 1.0 - static_cast<double>(next_u64() >> 11) * (1.0 / 9007199254740992.0);
    }
    double next_gaussian() {
        if (has_spare) {
            has_spare = false;
            return spare;
        }
        const double u1 = next_uniform();
        const double u2 = next_uniform();
        const double r = std::sqrt(-2.0 * std::log(u1));
        const double theta = 6.2831853071795864769 * u2;
        spare = r * std::sin(theta);
        has_spare = true;
        return r * std::cos(theta);
    }
    void fill_gaussian(std::vector<float>& out) {
        for (float& v : out) v = static_cast<float>(next_gaussian());
    }
};

// ---------------------------------------------------------------------------
// CLIP byte-level BPE tokenizer, implemented from the model's own
// vocab.json + merges.txt. Pre-tokenization follows the CLIP
// pattern (contractions, letters, numbers, punctuation, whitespace)
// over UTF-8 code points with a simplified unicode-letter test
// (ASCII letters plus any code point >= 0xC0 that is not a known
// punctuation block); prompts outside that set still tokenize via
// the byte fallback, so no prompt is refused for its characters.
// ---------------------------------------------------------------------------

struct ClipTokenizer {
    std::map<std::string, int64_t> vocab;
    std::map<std::pair<std::string, std::string>, int> merge_ranks;
    std::map<int, std::string> byte_encoder;  // byte -> unicode char (utf8)
    int64_t bos = 49406;
    int64_t eos = 49407;
    bool loaded = false;
    std::string error;

    static std::string utf8_encode(uint32_t cp) {
        std::string s;
        if (cp < 0x80) {
            s += static_cast<char>(cp);
        } else if (cp < 0x800) {
            s += static_cast<char>(0xC0 | (cp >> 6));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            s += static_cast<char>(0xE0 | (cp >> 12));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | (cp >> 18));
            s += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (cp & 0x3F));
        }
        return s;
    }

    bool load(const std::string& dir) {
        // GPT-2 byte encoder: printable bytes map to themselves,
        // the rest to code points 256+.
        std::vector<int> bs;
        for (int b = '!'; b <= '~'; ++b) bs.push_back(b);
        for (int b = 0xA1; b <= 0xAC; ++b) bs.push_back(b);
        for (int b = 0xAE; b <= 0xFF; ++b) bs.push_back(b);
        std::set<int> in_bs(bs.begin(), bs.end());
        std::vector<int> cs = bs;
        int n = 0;
        for (int b = 0; b < 256; ++b) {
            if (!in_bs.count(b)) {
                bs.push_back(b);
                cs.push_back(256 + n);
                ++n;
            }
        }
        for (size_t i = 0; i < bs.size(); ++i) byte_encoder[bs[i]] = utf8_encode(cs[i]);

        std::ifstream vin(dir + "/tokenizer/vocab.json");
        if (!vin) {
            error = "cannot open tokenizer/vocab.json";
            return false;
        }
        nlohmann::json vj;
        try {
            vin >> vj;
        } catch (const std::exception& e) {
            error = std::string("vocab.json parse failed: ") + e.what();
            return false;
        }
        for (auto it = vj.begin(); it != vj.end(); ++it)
            vocab[it.key()] = it.value().get<int64_t>();
        auto bos_it = vocab.find("<|startoftext|>");
        auto eos_it = vocab.find("<|endoftext|>");
        if (bos_it != vocab.end()) bos = bos_it->second;
        if (eos_it != vocab.end()) eos = eos_it->second;

        std::ifstream min(dir + "/tokenizer/merges.txt");
        if (!min) {
            error = "cannot open tokenizer/merges.txt";
            return false;
        }
        std::string line;
        int rank = 0;
        while (std::getline(min, line)) {
            if (line.empty() || line[0] == '#') continue;
            const size_t sp = line.find(' ');
            if (sp == std::string::npos) continue;
            merge_ranks[{line.substr(0, sp), line.substr(sp + 1)}] = rank++;
        }
        loaded = !vocab.empty() && !merge_ranks.empty();
        if (!loaded) error = "tokenizer vocab/merges empty";
        return loaded;
    }

    static std::vector<uint32_t> utf8_decode(const std::string& s) {
        std::vector<uint32_t> out;
        size_t i = 0;
        while (i < s.size()) {
            const uint8_t c = static_cast<uint8_t>(s[i]);
            if (c < 0x80) {
                out.push_back(c);
                ++i;
            } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
                out.push_back(((c & 0x1F) << 6) |
                              (static_cast<uint8_t>(s[i + 1]) & 0x3F));
                i += 2;
            } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
                out.push_back(((c & 0x0F) << 12) |
                              ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 6) |
                              (static_cast<uint8_t>(s[i + 2]) & 0x3F));
                i += 3;
            } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
                out.push_back(((c & 0x07) << 18) |
                              ((static_cast<uint8_t>(s[i + 1]) & 0x3F) << 12) |
                              ((static_cast<uint8_t>(s[i + 2]) & 0x3F) << 6) |
                              (static_cast<uint8_t>(s[i + 3]) & 0x3F));
                i += 4;
            } else {
                out.push_back(c);  // invalid byte: byte fallback covers it
                ++i;
            }
        }
        return out;
    }

    static bool is_letter(uint32_t cp) {
        if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z')) return true;
        if (cp < 0xC0) return false;
        // Exclude common punctuation/symbol blocks; everything else
        // in the letter ranges counts as a letter for splitting.
        if (cp >= 0x2000 && cp <= 0x2BFF) return false;
        if (cp >= 0x3000 && cp <= 0x303F) return false;
        if (cp >= 0xFF00 && cp <= 0xFF65) return false;
        return true;
    }
    static bool is_digit(uint32_t cp) { return cp >= '0' && cp <= '9'; }
    static bool is_space(uint32_t cp) {
        return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == 0x0B ||
               cp == 0x0C;
    }

    // CLIP pre-tokenization pattern, case-insensitive contractions:
    // 's 't 're 've 'm 'll 'd | ?\p{L}+ | ?\p{N}+ | ?[^\s\p{L}\p{N}]+
    // | \s+(?!\S) | \s+
    static std::vector<std::string> pre_tokenize(const std::string& text_in) {
        std::string text;
        for (char ch : text_in)
            text += static_cast<char>(std::tolower(static_cast<uint8_t>(ch)));
        const std::vector<uint32_t> cps = utf8_decode(text);
        std::vector<std::string> tokens;
        auto slice = [&](size_t a, size_t b) {
            std::string s;
            for (size_t i = a; i < b; ++i) s += utf8_encode(cps[i]);
            return s;
        };
        static const char* contractions[] = {"'s", "'t", "'re", "'ve", "'m", "'ll", "'d"};
        size_t i = 0;
        while (i < cps.size()) {
            bool matched = false;
            if (cps[i] == '\'') {
                for (const char* c : contractions) {
                    const size_t len = std::strlen(c);
                    if (i + len <= cps.size() && slice(i, i + len) == c) {
                        tokens.push_back(slice(i, i + len));
                        i += len;
                        matched = true;
                        break;
                    }
                }
                if (matched) continue;
            }
            size_t j = i;
            if (cps[j] == ' ' && j + 1 < cps.size() && !is_space(cps[j + 1])) ++j;
            if (j < cps.size() && is_letter(cps[j])) {
                size_t k = j;
                while (k < cps.size() && is_letter(cps[k])) ++k;
                tokens.push_back(slice(i, k));
                i = k;
            } else if (j < cps.size() && is_digit(cps[j])) {
                size_t k = j;
                while (k < cps.size() && is_digit(cps[k])) ++k;
                tokens.push_back(slice(i, k));
                i = k;
            } else if (j < cps.size() && !is_space(cps[j])) {
                size_t k = j;
                while (k < cps.size() && !is_space(cps[k]) && !is_letter(cps[k]) &&
                       !is_digit(cps[k]))
                    ++k;
                tokens.push_back(slice(i, k));
                i = k;
            } else {
                size_t k = i;
                while (k < cps.size() && is_space(cps[k])) ++k;
                // \s+(?!\S) keeps trailing whitespace separate from a
                // following word's leading space: if more text follows,
                // leave the last space for the next token.
                if (k < cps.size() && k - i > 1) --k;
                tokens.push_back(slice(i, k));
                i = k;
            }
        }
        return tokens;
    }

    std::vector<std::string> bpe(const std::string& token) const {
        // Byte-encode, then merge by rank; the final symbol carries
        // the </w> end-of-word marker.
        std::vector<std::string> word;
        for (uint8_t b : token) word.push_back(byte_encoder.at(b));
        if (word.empty()) return word;
        word.back() += "</w>";
        while (word.size() > 1) {
            int best_rank = INT32_MAX;
            for (size_t i = 0; i + 1 < word.size(); ++i) {
                auto it = merge_ranks.find({word[i], word[i + 1]});
                if (it != merge_ranks.end() && it->second < best_rank) {
                    best_rank = it->second;
                }
            }
            if (best_rank == INT32_MAX) break;
            std::vector<std::string> next;
            for (size_t i = 0; i < word.size();) {
                if (i + 1 < word.size() &&
                    merge_ranks.count({word[i], word[i + 1]}) &&
                    merge_ranks.at({word[i], word[i + 1]}) == best_rank) {
                    next.push_back(word[i] + word[i + 1]);
                    i += 2;
                } else {
                    next.push_back(word[i]);
                    ++i;
                }
            }
            word = std::move(next);
        }
        return word;
    }

    // Encode to exactly 77 ids: BOS, tokens, EOS, pad with EOS
    // (CLIPTextModel padding convention in diffusers pipelines).
    std::vector<int64_t> encode(const std::string& prompt) const {
        std::vector<int64_t> ids;
        ids.push_back(bos);
        for (const std::string& tok : pre_tokenize(prompt)) {
            for (const std::string& piece : bpe(tok)) {
                auto it = vocab.find(piece);
                if (it != vocab.end()) ids.push_back(it->second);
            }
        }
        ids.push_back(eos);
        if (ids.size() > 77) {
            ids.resize(77);
            ids[76] = eos;
        }
        while (ids.size() < 77) ids.push_back(eos);
        return ids;
    }
};

// ---------------------------------------------------------------------------
// LCM scheduler, ported from the model repo's lcm_scheduler.py
// (MIT): scaled-linear betas 0.00085 -> 0.012 over 1000 train
// timesteps, LCM inference timesteps from 50 origin steps,
// boundary-condition scalings with sigma_data 0.5, epsilon
// prediction. The author's pipeline (lcm_pipeline.py) decodes the
// scheduler's `denoised` return from the final step, not the
// re-noised prev_sample; the final step here likewise returns
// denoised directly, which is the same latent the pipeline
// decodes. Guidance is the LCM w-embedding (timestep_cond, dim
// 256), not classifier-free guidance: the pipeline states "Don't
// need to get uncond prompt embedding because of LCM Guided
// Distillation", so there is no negative-prompt branch.
// ---------------------------------------------------------------------------

struct LcmScheduler {
    std::vector<double> alphas_cumprod;  // 1000
    std::vector<int> timesteps;

    LcmScheduler() {
        const double beta_start = 0.00085, beta_end = 0.012;
        double prod = 1.0;
        for (int i = 0; i < 1000; ++i) {
            const double t = static_cast<double>(i) / 999.0;
            const double beta = std::pow(std::sqrt(beta_start) +
                                             t * (std::sqrt(beta_end) - std::sqrt(beta_start)),
                                         2.0);
            prod *= (1.0 - beta);
            alphas_cumprod.push_back(prod);
        }
    }

    void set_timesteps(int num_inference_steps, int lcm_origin_steps = 50) {
        const int c = 1000 / lcm_origin_steps;
        std::vector<int> origin;
        for (int i = 1; i <= lcm_origin_steps; ++i) origin.push_back(i * c - 1);
        const int skipping = static_cast<int>(origin.size()) / num_inference_steps;
        timesteps.clear();
        for (int i = static_cast<int>(origin.size()) - 1;
             i >= 0 && static_cast<int>(timesteps.size()) < num_inference_steps; i -= skipping)
            timesteps.push_back(origin[static_cast<size_t>(i)]);
    }

    // One LCM step in place on `sample` (latent). model_output is
    // the (guidance-combined) epsilon prediction. rng supplies the
    // re-noising gaussian for non-final steps.
    void step(const std::vector<float>& model_output, int timeindex,
              std::vector<float>& sample, Rng& rng) const {
        const int timestep = timesteps[static_cast<size_t>(timeindex)];
        const double alpha_t = alphas_cumprod[static_cast<size_t>(timestep)];
        const double beta_t = 1.0 - alpha_t;
        const double sigma_data = 0.5;
        const double ts = timestep / 0.1;
        const double c_skip = (sigma_data * sigma_data) / (ts * ts + sigma_data * sigma_data);
        const double c_out = ts / std::sqrt(ts * ts + sigma_data * sigma_data);
        std::vector<float> denoised(sample.size());
        for (size_t i = 0; i < sample.size(); ++i) {
            const double pred_x0 =
                (sample[i] - std::sqrt(beta_t) * model_output[i]) / std::sqrt(alpha_t);
            denoised[i] = static_cast<float>(c_out * pred_x0 + c_skip * sample[i]);
        }
        const bool last = timeindex + 1 >= static_cast<int>(timesteps.size());
        if (last || timesteps.size() == 1) {
            sample = std::move(denoised);
            return;
        }
        const int prev_timestep = timesteps[static_cast<size_t>(timeindex + 1)];
        const double alpha_prev = alphas_cumprod[static_cast<size_t>(prev_timestep)];
        std::vector<float> noise(sample.size());
        rng.fill_gaussian(noise);
        for (size_t i = 0; i < sample.size(); ++i)
            sample[i] = static_cast<float>(std::sqrt(alpha_prev) * denoised[i] +
                                           std::sqrt(1.0 - alpha_prev) * noise[i]);
    }
};

// Weight presence/hash report shared by both ops. verify=true
// hashes every file (the UNet data file is 3.4 GB; hashing is
// seconds, and generation always verifies).
struct NeuralWeightReport {
    bool all_present = true;
    bool all_match = true;
    nlohmann::json files = nlohmann::json::array();
    std::vector<std::string> missing;
    std::vector<std::string> mismatched;
};

NeuralWeightReport check_weights(bool verify) {
    NeuralWeightReport rep;
    const std::string dir = model_dir();
    // Hash files in parallel: 4.1 GB of weights verified before
    // every generation must not dominate latency on a 4-core host.
    std::map<std::string, std::string> hashes;
    std::map<std::string, std::string> hash_errors;
    if (verify) {
        std::vector<std::thread> workers;
        std::vector<std::pair<std::string, std::string>> results(
            sizeof(kWeights) / sizeof(kWeights[0]));
        size_t idx = 0;
        for (const WeightFile& w : kWeights) {
            const std::string path = dir + "/" + w.rel_path;
            uint64_t bytes = 0;
            if (file_size(path, bytes) && bytes == w.bytes) {
                workers.emplace_back([path, &results, idx]() {
                    std::string err;
                    results[idx] = {sha256_file(path, err), err};
                });
            }
            ++idx;
        }
        for (auto& t : workers) t.join();
        idx = 0;
        for (const WeightFile& w : kWeights) {
            hashes[w.rel_path] = results[idx].first;
            hash_errors[w.rel_path] = results[idx].second;
            ++idx;
        }
    }
    for (const WeightFile& w : kWeights) {
        const std::string path = dir + "/" + w.rel_path;
        uint64_t bytes = 0;
        const bool present = file_size(path, bytes);
        nlohmann::json f = {{"path", w.rel_path},
                            {"expected_bytes", w.bytes},
                            {"expected_sha256", w.sha256},
                            {"present", present}};
        if (!present) {
            rep.all_present = false;
            rep.all_match = false;
            rep.missing.push_back(w.rel_path);
            f["status"] = "missing";
        } else {
            f["bytes"] = bytes;
            if (bytes != w.bytes) {
                rep.all_match = false;
                rep.mismatched.push_back(w.rel_path);
                f["status"] = "size_mismatch";
            } else if (verify) {
                const std::string err = hash_errors[w.rel_path];
                const std::string hash = hashes[w.rel_path];
                f["sha256"] = hash;
                if (hash != w.sha256) {
                    rep.all_match = false;
                    rep.mismatched.push_back(w.rel_path);
                    f["status"] = err.empty() ? "hash_mismatch" : "unreadable";
                    if (!err.empty()) f["error"] = err;
                } else {
                    f["status"] = "verified";
                }
            } else {
                f["status"] = "present_unverified";
            }
        }
        rep.files.push_back(std::move(f));
    }
    return rep;
}

std::string join(const std::vector<std::string>& v, const char* sep) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) s += sep;
        s += v[i];
    }
    return s;
}

bool backend_built() {
#ifdef KILNZ_NEURAL
    return true;
#else
    return false;
#endif
}

const char* fetch_hint() {
    return "run: python3 mem20kilnz/tools/fetch_neural.py "
           "(downloads ONNX Runtime + model weights, verifies pinned SHA-256)";
}

// ---------------------------------------------------------------------------
// Inference core. Compiled only with KILNZ_NEURAL (Makefile links
// ONNX Runtime when third_party/onnxruntime is present). Sessions
// run sequentially — text encoder, then UNet, then VAE decoder —
// and each session is destroyed before the next loads, so peak
// memory is the UNet session plus activations, not the sum.
// ---------------------------------------------------------------------------

struct GenerateRequest {
    std::string prompt;
    std::string negative_prompt;
    uint64_t seed = 0;
    int width = 256;
    int height = 256;
    int steps = 4;
    double guidance = 8.0;
    int threads = 4;
    double timeout_s = 600.0;
};

struct GenerateOutcome {
    bool ok = false;
    std::string error;
    std::vector<uint8_t> rgba;
    std::vector<int> timesteps;
    double latency_s = 0.0;
    double encode_s = 0.0;
    double unet_s = 0.0;
    double decode_s = 0.0;
    uint64_t peak_rss_bytes = 0;
};

#ifdef KILNZ_NEURAL
uint64_t peak_rss_bytes() {
    std::ifstream in("/proc/self/status");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("VmHWM:", 0) == 0)
            return std::strtoull(line.c_str() + 6, nullptr, 10) * 1024ull;
    }
    return 0;
}
#endif

#ifdef KILNZ_NEURAL

struct OrtSession {
    Ort::Session session{nullptr};
    std::vector<std::string> input_names;
    std::vector<std::string> output_names;
    std::vector<ONNXTensorElementDataType> input_types;

    bool load(Ort::Env& env, const std::string& path, int threads, std::string& err) {
        try {
            Ort::SessionOptions opts;
            opts.SetIntraOpNumThreads(threads);
            opts.SetInterOpNumThreads(1);
            // Memory discipline over speed: full graph optimization
            // and weight prepacking copy the 3.4 GB fp32 UNet and
            // OOM-killed the process on this host (measured, slice
            // 6). Basic optimization + no prepacking + no arena
            // keeps peak RSS near the weights themselves.
            opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_BASIC);
            opts.AddConfigEntry("session.disable_prepacking", "1");
            opts.DisableMemPattern();
            opts.DisableCpuMemArena();
            session = Ort::Session(env, path.c_str(), opts);
            Ort::AllocatorWithDefaultOptions alloc;
            for (size_t i = 0; i < session.GetInputCount(); ++i) {
                input_names.push_back(session.GetInputNameAllocated(i, alloc).get());
                input_types.push_back(
                    session.GetInputTypeInfo(i).GetTensorTypeAndShapeInfo().GetElementType());
            }
            for (size_t i = 0; i < session.GetOutputCount(); ++i)
                output_names.push_back(session.GetOutputNameAllocated(i, alloc).get());
            return true;
        } catch (const Ort::Exception& e) {
            err = std::string("ONNX Runtime session load failed for ") + path + ": " + e.what();
            return false;
        }
    }

    int input_index(const std::string& name) const {
        for (size_t i = 0; i < input_names.size(); ++i)
            if (input_names[i] == name) return static_cast<int>(i);
        return -1;
    }
};

GenerateOutcome run_inference(const GenerateRequest& req, const ClipTokenizer& tok) {
    GenerateOutcome out;
    const auto t_start = std::chrono::steady_clock::now();
    auto elapsed = [&]() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t_start)
            .count();
    };
    const std::string dir = model_dir();
    try {
        Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "kilnz-neural");
        Ort::MemoryInfo mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);

        // --- Text encoding (single prompt; LCM guided distillation
        // has no uncond branch, guidance enters as w-embedding) ---
        const int batch = 1;
        std::vector<float> embeddings;  // [1, 77, 768]
        {
            OrtSession text;
            std::string err;
            if (!text.load(env, dir + "/text_encoder/model.onnx", req.threads, err)) {
                out.error = err;
                return out;
            }
            const int ids_idx = text.input_index("input_ids");
            if (ids_idx < 0) {
                out.error = "text_encoder/model.onnx has no input_ids input (inputs: " +
                            join(text.input_names, ", ") + ")";
                return out;
            }
            std::vector<std::vector<int64_t>> prompts;
            prompts.push_back(tok.encode(req.prompt));
            embeddings.resize(static_cast<size_t>(batch) * 77 * 768);
            for (int b = 0; b < batch; ++b) {
                std::vector<int64_t> shape = {1, 77};
                // This export takes int32 input_ids; accept either.
                std::vector<int32_t> ids32(prompts[static_cast<size_t>(b)].begin(),
                                           prompts[static_cast<size_t>(b)].end());
                Ort::Value ids =
                    text.input_types[static_cast<size_t>(ids_idx)] ==
                            ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32
                        ? Ort::Value::CreateTensor<int32_t>(mem, ids32.data(), 77,
                                                            shape.data(), 2)
                        : Ort::Value::CreateTensor<int64_t>(
                              mem, prompts[static_cast<size_t>(b)].data(), 77, shape.data(), 2);
                const char* in_names[] = {text.input_names[static_cast<size_t>(ids_idx)].c_str()};
                const char* out_names[] = {text.output_names[0].c_str()};
                auto outputs = text.session.Run(Ort::RunOptions{nullptr}, in_names, &ids, 1,
                                                out_names, 1);
                const float* data = outputs[0].GetTensorData<float>();
                const size_t n = outputs[0].GetTensorTypeAndShapeInfo().GetElementCount();
                if (n != 77u * 768u) {
                    out.error = "text encoder output has " + std::to_string(n) +
                                " elements, expected 77*768";
                    return out;
                }
                std::memcpy(embeddings.data() + static_cast<size_t>(b) * 77 * 768, data,
                            n * sizeof(float));
            }
        }
        out.encode_s = elapsed();
        if (elapsed() > req.timeout_s) {
            out.error = "timeout after text encoding (" + std::to_string(elapsed()) +
                        "s > " + std::to_string(req.timeout_s) + "s)";
            return out;
        }

        // --- LCM denoising loop ---
        const int lh = req.height / 8, lw = req.width / 8;
        const size_t latent_n = static_cast<size_t>(4) * lh * lw;
        Rng rng(req.seed);
        std::vector<float> latents(latent_n);
        rng.fill_gaussian(latents);  // init_noise_sigma = 1.0
        LcmScheduler sched;
        sched.set_timesteps(req.steps);
        out.timesteps = sched.timesteps;
        {
            OrtSession unet;
            std::string err;
            if (!unet.load(env, dir + "/unet/model.onnx", req.threads, err)) {
                out.error = err;
                return out;
            }
            const int sample_idx = unet.input_index("sample");
            const int timestep_idx = unet.input_index("timestep");
            const int hidden_idx = unet.input_index("encoder_hidden_states");
            const int cond_idx = unet.input_index("timestep_cond");
            if (sample_idx < 0 || timestep_idx < 0 || hidden_idx < 0 || cond_idx < 0) {
                out.error = "unet/model.onnx inputs are (" + join(unet.input_names, ", ") +
                            "), expected sample/timestep/encoder_hidden_states/"
                            "timestep_cond";
                return out;
            }
            // Guidance w-embedding, ported from lcm_pipeline.py
            // get_w_embedding(w, embedding_dim=256).
            std::vector<float> w_embedding(256);
            {
                const double w = req.guidance * 1000.0;
                const int half = 128;
                const double emb_scale = std::log(10000.0) / (half - 1);
                for (int i = 0; i < half; ++i) {
                    const double e = w * std::exp(-emb_scale * i);
                    w_embedding[static_cast<size_t>(i)] = static_cast<float>(std::sin(e));
                    w_embedding[static_cast<size_t>(half + i)] =
                        static_cast<float>(std::cos(e));
                }
            }
            std::vector<int64_t> cond_shape = {1, 256};
            std::vector<const char*> in_names(unet.input_names.size());
            for (size_t i = 0; i < unet.input_names.size(); ++i)
                in_names[i] = unet.input_names[i].c_str();
            const char* out_names[] = {unet.output_names[0].c_str()};

            for (int step = 0; step < req.steps; ++step) {
                if (elapsed() > req.timeout_s) {
                    out.error = "timeout before UNet step " + std::to_string(step) + " (" +
                                std::to_string(elapsed()) + "s > " +
                                std::to_string(req.timeout_s) + "s)";
                    return out;
                }
                std::vector<float> sample_in(static_cast<size_t>(batch) * latent_n);
                for (int b = 0; b < batch; ++b)
                    std::memcpy(sample_in.data() + static_cast<size_t>(b) * latent_n,
                                latents.data(), latent_n * sizeof(float));
                std::vector<int64_t> sample_shape = {batch, 4, lh, lw};
                std::vector<int64_t> hidden_shape = {batch, 77, 768};
                std::vector<Ort::Value> inputs;
                inputs.reserve(unet.input_names.size());
                // Build inputs in the session's declared order.
                int64_t ts_i = sched.timesteps[static_cast<size_t>(step)];
                float ts_f = static_cast<float>(ts_i);
                std::vector<int64_t> ts_shape = {batch};
                std::vector<int64_t> ts_i_batch(static_cast<size_t>(batch), ts_i);
                std::vector<int32_t> ts_i32_batch(static_cast<size_t>(batch),
                                                  static_cast<int32_t>(ts_i));
                std::vector<float> ts_f_batch(static_cast<size_t>(batch), ts_f);
                for (size_t i = 0; i < unet.input_names.size(); ++i) {
                    if (static_cast<int>(i) == sample_idx) {
                        inputs.push_back(Ort::Value::CreateTensor<float>(
                            mem, sample_in.data(), sample_in.size(), sample_shape.data(), 4));
                    } else if (static_cast<int>(i) == cond_idx) {
                        inputs.push_back(Ort::Value::CreateTensor<float>(
                            mem, w_embedding.data(), w_embedding.size(), cond_shape.data(), 2));
                    } else if (static_cast<int>(i) == hidden_idx) {
                        inputs.push_back(Ort::Value::CreateTensor<float>(
                            mem, embeddings.data(), embeddings.size(), hidden_shape.data(), 3));
                    } else if (static_cast<int>(i) == timestep_idx) {
                        if (unet.input_types[i] == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
                            inputs.push_back(Ort::Value::CreateTensor<float>(
                                mem, ts_f_batch.data(), ts_f_batch.size(), ts_shape.data(), 1));
                        } else if (unet.input_types[i] ==
                                   ONNX_TENSOR_ELEMENT_DATA_TYPE_INT32) {
                            inputs.push_back(Ort::Value::CreateTensor<int32_t>(
                                mem, ts_i32_batch.data(), ts_i32_batch.size(),
                                ts_shape.data(), 1));
                        } else {
                            inputs.push_back(Ort::Value::CreateTensor<int64_t>(
                                mem, ts_i_batch.data(), ts_i_batch.size(), ts_shape.data(), 1));
                        }
                    } else {
                        out.error = "unet/model.onnx has unexpected input '" +
                                    unet.input_names[i] + "'";
                        return out;
                    }
                }
                auto outputs = unet.session.Run(Ort::RunOptions{nullptr}, in_names.data(),
                                                inputs.data(), inputs.size(), out_names, 1);
                const float* eps = outputs[0].GetTensorData<float>();
                const size_t n = outputs[0].GetTensorTypeAndShapeInfo().GetElementCount();
                if (n != static_cast<size_t>(batch) * latent_n) {
                    out.error = "UNet output has " + std::to_string(n) + " elements, expected " +
                                std::to_string(static_cast<size_t>(batch) * latent_n);
                    return out;
                }
                std::vector<float> model_output(latent_n);
                std::memcpy(model_output.data(), eps, latent_n * sizeof(float));
                sched.step(model_output, step, latents, rng);
            }
        }
        out.unet_s = elapsed() - out.encode_s;
        if (elapsed() > req.timeout_s) {
            out.error = "timeout after denoising (" + std::to_string(elapsed()) + "s > " +
                        std::to_string(req.timeout_s) + "s)";
            return out;
        }

        // --- VAE decode ---
        {
            OrtSession vae;
            std::string err;
            if (!vae.load(env, dir + "/vae_decoder/model.onnx", req.threads, err)) {
                out.error = err;
                return out;
            }
            const int latent_idx = vae.input_index("latent_sample");
            if (latent_idx < 0) {
                out.error = "vae_decoder/model.onnx has no latent_sample input (inputs: " +
                            join(vae.input_names, ", ") + ")";
                return out;
            }
            std::vector<float> scaled(latent_n);
            for (size_t i = 0; i < latent_n; ++i) scaled[i] = latents[i] / 0.18215f;
            std::vector<int64_t> shape = {1, 4, lh, lw};
            Ort::Value input = Ort::Value::CreateTensor<float>(mem, scaled.data(), scaled.size(),
                                                               shape.data(), 4);
            const char* in_names[] = {vae.input_names[static_cast<size_t>(latent_idx)].c_str()};
            const char* out_names[] = {vae.output_names[0].c_str()};
            auto outputs = vae.session.Run(Ort::RunOptions{nullptr}, in_names, &input, 1,
                                           out_names, 1);
            const float* img = outputs[0].GetTensorData<float>();
            const size_t expect = static_cast<size_t>(3) * req.width * req.height;
            const size_t n = outputs[0].GetTensorTypeAndShapeInfo().GetElementCount();
            if (n != expect) {
                out.error = "VAE decoder output has " + std::to_string(n) +
                            " elements, expected " + std::to_string(expect);
                return out;
            }
            out.rgba.resize(static_cast<size_t>(req.width) * req.height * 4);
            const size_t plane = static_cast<size_t>(req.width) * req.height;
            for (size_t i = 0; i < plane; ++i) {
                for (int c = 0; c < 3; ++c) {
                    double v = img[static_cast<size_t>(c) * plane + i] / 2.0 + 0.5;
                    v = std::max(0.0, std::min(1.0, v));
                    out.rgba[i * 4 + c] = static_cast<uint8_t>(std::lround(v * 255.0));
                }
                out.rgba[i * 4 + 3] = 255;
            }
        }
        out.decode_s = elapsed() - out.encode_s - out.unet_s;
        out.latency_s = elapsed();
        out.peak_rss_bytes = peak_rss_bytes();
        out.ok = true;
        return out;
    } catch (const Ort::Exception& e) {
        out.error = std::string("ONNX Runtime failure: ") + e.what();
        return out;
    } catch (const std::bad_alloc&) {
        out.error = "out of memory during inference";
        return out;
    }
}

#endif  // KILNZ_NEURAL

#ifdef KILNZ_NEURAL
bool ensure_parent_dirs(const std::string& path) {
    const size_t slash = path.rfind('/');
    if (slash == std::string::npos || slash == 0) return true;
    const std::string dir = path.substr(0, slash);
    std::string cur;
    size_t i = 0;
    if (!dir.empty() && dir[0] == '/') {
        cur = "/";
        i = 1;
    }
    while (i <= dir.size()) {
        const size_t next = dir.find('/', i);
        const std::string part = dir.substr(i, next == std::string::npos ? next : next - i);
        if (!part.empty() && part != ".") {
            if (!cur.empty() && cur.back() != '/') cur += "/";
            cur += part;
            if (::mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) return false;
        }
        if (next == std::string::npos) break;
        i = next + 1;
    }
    return true;
}
#endif

}  // namespace

GenPipeResult gen_neural_status_op(const Scene& scene, const nlohmann::json& op) {
    (void)scene;
    const bool verify = op.value("verify", false);
    const NeuralWeightReport rep = check_weights(verify);
    nlohmann::json data = {
        {"backend", "cpu"},
        {"backend_built", backend_built()},
        {"runtime", kRuntimeName},
        {"runtime_version_expected", kRuntimeVersion},
        {"model", kModelId},
        {"model_revision", kModelRevision},
        {"licence", kModelLicence},
        {"cache_dir", cache_dir()},
        {"model_dir", model_dir()},
        {"weights_present", rep.all_present},
        {"weights_verified", verify && rep.all_match},
        {"weights_ready", backend_built() && rep.all_present &&
                              (verify ? rep.all_match : true)},
        {"files", rep.files},
        {"mem_available_bytes", mem_available_bytes()},
        {"safety_checker", "not run by this backend"},
        {"fetch_hint", fetch_hint()},
    };
#ifdef KILNZ_NEURAL
    data["runtime_version"] = Ort::GetVersionString();
#else
    data["runtime_version"] = nullptr;
#endif
    std::string msg;
    if (!backend_built())
        msg = "neural backend not built into this kiln binary (ONNX Runtime absent at "
              "build time); generation refuses by name";
    else if (!rep.all_present)
        msg = "neural backend built; weights missing: " + join(rep.missing, ", ");
    else if (verify && !rep.all_match)
        msg = "neural backend built; weight hash mismatch: " + join(rep.mismatched, ", ");
    else
        msg = "neural backend ready: LCM_Dreamshaper_v7 on CPU via ONNX Runtime";
    return ok(msg, std::move(data));
}

GenPipeResult gen_neural_generate_op(Scene& scene, const nlohmann::json& op) {
    (void)scene;  // records are stored only on the KILNZ_NEURAL path
    GenerateRequest req;
    req.prompt = req_str(op, "prompt");
    req.negative_prompt = req_str(op, "negative_prompt");
    const std::string out_path = req_str(op, "out");
    req.seed = static_cast<uint64_t>(req_num(op, "seed", 0));
    req.width = static_cast<int>(req_num(op, "width", 256));
    req.height = static_cast<int>(req_num(op, "height", 256));
    req.steps = static_cast<int>(req_num(op, "steps", 4));
    req.guidance = req_num(op, "guidance", 8.0);
    req.threads = static_cast<int>(req_num(op, "threads", 4));
    req.timeout_s = req_num(op, "timeout_s", 600.0);

    if (req.prompt.empty())
        return fail("gen_neural_generate needs a non-empty \"prompt\"");
    if (out_path.empty())
        return fail("gen_neural_generate needs an \"out\" PNG path");
    if (req.width < 64 || req.width > 512 || req.height < 64 || req.height > 512 ||
        req.width % 8 != 0 || req.height % 8 != 0)
        return fail("width/height must be multiples of 8 between 64 and 512 (got " +
                    std::to_string(req.width) + "x" + std::to_string(req.height) + ")");
    if (req.steps < 1 || req.steps > 16)
        return fail("steps must be between 1 and 16 (LCM is distilled for few steps; "
                    "author uses 4)");
    if (req.guidance < 0.0 || req.guidance > 20.0)
        return fail("guidance must be between 0 and 20 (author uses 8.0)");
    if (req.threads < 1 || req.threads > 16)
        return fail("threads must be between 1 and 16");
    if (req.timeout_s <= 0.0)
        return fail("timeout_s must be positive");

    if (!backend_built())
        return fail("neural backend not built into this kiln binary: ONNX Runtime was "
                    "absent at build time, so no generation ran and no procedural "
                    "fallback was substituted. " +
                    std::string(fetch_hint()) + ", then rebuild the engine");

    // Content-addressed gate: every weight file hash-verified
    // against the pinned manifest before any inference runs.
    const NeuralWeightReport rep = check_weights(true);
    if (!rep.all_present)
        return fail("neural weights missing from " + model_dir() + ": " +
                    join(rep.missing, ", ") + ". " + fetch_hint());
    if (!rep.all_match)
        return fail("neural weight hash mismatch (refusing to run unverified weights): " +
                    join(rep.mismatched, ", ") + ". " + fetch_hint());

    const uint64_t mem_avail = mem_available_bytes();
    // Floor from measured peak RSS (TODO.md slice 6 evidence);
    // KILNZ_NEURAL_MEM_FLOOR_MB overrides it on constrained hosts
    // where the operator accepts the OOM risk explicitly.
    uint64_t mem_floor = 3000000000ull;
    if (const char* env = std::getenv("KILNZ_NEURAL_MEM_FLOOR_MB"); env && *env)
        mem_floor = std::strtoull(env, nullptr, 10) * 1000000ull;
    if (mem_avail > 0 && mem_avail < mem_floor)
        return fail("insufficient available memory for CPU inference: " +
                    std::to_string(mem_avail / 1000000) + " MB available, floor is " +
                    std::to_string(mem_floor / 1000000) +
                    " MB (fp32 UNet session); refusing rather than risking an OOM kill");

    ClipTokenizer tok;
    if (!tok.load(model_dir()))
        return fail("tokenizer load failed: " + tok.error);

#ifndef KILNZ_NEURAL
    return fail("neural backend not built into this kiln binary");
#else
    const GenerateOutcome outcome = run_inference(req, tok);
    if (!outcome.ok)
        return fail("neural generation failed, nothing written: " + outcome.error);

    if (!ensure_parent_dirs(out_path))
        return fail("cannot create parent directories for " + out_path);
    const std::string tmp_path = out_path + ".tmp.png";
    if (!stbi_write_png(tmp_path.c_str(), req.width, req.height, 4, outcome.rgba.data(),
                        req.width * 4))
        return fail("cannot write PNG to " + tmp_path);
    if (std::rename(tmp_path.c_str(), out_path.c_str()) != 0) {
        std::remove(tmp_path.c_str());
        return fail("cannot move generated PNG into place at " + out_path);
    }
    std::string png_err;
    const std::string png_sha = sha256_file(out_path, png_err);

    nlohmann::json weights_sha = nlohmann::json::object();
    for (const WeightFile& w : kWeights) weights_sha[w.rel_path] = w.sha256;

    GenPipeState& g = scene.genpipe;
    const int tick = ++g.seq;
    const std::string job_id = "neural-" + std::to_string(tick);
    g.jobs[job_id] = {{"provider", "kilnz-cpu"},
                      {"model", kModelId},
                      {"prompt", req.prompt},
                      {"stage", "neural_generate"},
                      {"status", "done"},
                      {"reason", ""},
                      {"cost_usd", 0.0},
                      {"gpu_seconds", 0.0},
                      {"worker", "local-cpu"},
                      {"tick", tick}};
    nlohmann::json prov = {
        {"checkpoint", std::string(kModelId) + "@" + kModelRevision},
        {"revision", kModelRevision},
        {"licence", kModelLicence},
        {"runtime", std::string(kRuntimeName) + " " + Ort::GetVersionString() + " cpu"},
        {"backend", "cpu"},
        {"prompt", req.prompt},
        {"negative_prompt", req.negative_prompt},
        {"seed", req.seed},
        {"width", req.width},
        {"height", req.height},
        {"steps", req.steps},
        {"guidance", req.guidance},
        {"threads", req.threads},
        {"timesteps", outcome.timesteps},
        {"latency_s", outcome.latency_s},
        {"safety_checker", "not run by this backend"},
        {"weights_sha256", weights_sha},
        {"output_sha256", png_sha},
        {"tick", tick},
    };
    g.provenance[out_path] = prov;
    g.lineage.push_back({{"artifact", out_path},
                         {"stage", "neural_generate"},
                         {"parent", std::string(kModelId) + "@" + kModelRevision},
                         {"tick", tick}});

    nlohmann::json data = prov;
    data["out"] = out_path;
    data["job"] = job_id;
    data["encode_s"] = outcome.encode_s;
    data["unet_s"] = outcome.unet_s;
    data["decode_s"] = outcome.decode_s;
    data["peak_rss_bytes"] = outcome.peak_rss_bytes;
    data["generated"] = true;
    if (!req.negative_prompt.empty())
        data["negative_prompt_note"] =
            "ignored: LCM guided distillation has no uncond branch; "
            "guidance enters as the w-embedding";
    return ok("generated " + std::to_string(req.width) + "x" + std::to_string(req.height) +
                  " image with LCM_Dreamshaper_v7 on CPU in " +
                  std::to_string(outcome.latency_s) + "s -> " + out_path,
              std::move(data));
#endif
}

}  // namespace kiln
