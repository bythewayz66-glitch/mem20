#include "market.hpp"

#include "../io/gltf.hpp"
#include "../ops/ops.hpp"
#include "gate.hpp"
#include "prov.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <unistd.h>
#include <vector>

namespace kiln {
namespace {

// Scratch files honour TMPDIR (the host /tmp can be a small tmpfs;
// a full one truncates exports and reads as a format failure).
std::string scratch_dir() {
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = tmp && *tmp ? tmp : "/tmp";
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    return dir;
}

const char* kSettlement = "not settled — no payment rail connected";
constexpr size_t kMaxPayloadBytes = 64u * 1024u * 1024u;

MarketResult fail(const std::string& msg) {
    MarketResult r;
    r.ok = false;
    r.message = msg;
    return r;
}

MarketResult ok(const std::string& msg, nlohmann::json data) {
    MarketResult r;
    r.ok = true;
    r.message = msg;
    r.data = std::move(data);
    return r;
}

std::string str_field(const nlohmann::json& j, const char* key) {
    if (j.is_object() && j.contains(key) && j[key].is_string())
        return j[key].get<std::string>();
    return "";
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---------------------------------------------------------------------------
// SHA-256 (FIPS 180-4). The marketplace content hash is a real
// cryptographic hash, unlike the kiln-local FNV-1a used for spec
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
// Base64 for the stored payload.
// ---------------------------------------------------------------------------

std::string b64_encode(const std::vector<uint8_t>& in) {
    static const char* t =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((in.size() + 2) / 3) * 4);
    for (size_t i = 0; i < in.size(); i += 3) {
        uint32_t v = uint32_t(in[i]) << 16;
        if (i + 1 < in.size()) v |= uint32_t(in[i + 1]) << 8;
        if (i + 2 < in.size()) v |= uint32_t(in[i + 2]);
        out += t[(v >> 18) & 63];
        out += t[(v >> 12) & 63];
        out += (i + 1 < in.size()) ? t[(v >> 6) & 63] : '=';
        out += (i + 2 < in.size()) ? t[v & 63] : '=';
    }
    return out;
}

bool b64_decode(const std::string& in, std::vector<uint8_t>& out) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    if (in.size() % 4 != 0) return false;
    out.clear();
    for (size_t i = 0; i < in.size(); i += 4) {
        int v[4];
        int pad = 0;
        for (int j = 0; j < 4; ++j) {
            if (in[i + j] == '=') {
                v[j] = 0;
                ++pad;
            } else {
                v[j] = val(in[i + j]);
                if (v[j] < 0) return false;
            }
        }
        uint32_t n = (uint32_t(v[0]) << 18) | (uint32_t(v[1]) << 12) |
                     (uint32_t(v[2]) << 6) | uint32_t(v[3]);
        out.push_back(static_cast<uint8_t>(n >> 16));
        if (pad < 2) out.push_back(static_cast<uint8_t>(n >> 8));
        if (pad < 1) out.push_back(static_cast<uint8_t>(n));
    }
    return true;
}

// ---------------------------------------------------------------------------
// Listing helpers.
// ---------------------------------------------------------------------------

const nlohmann::json* find_listing(const MarketState& st, int id) {
    for (const auto& l : st.listings)
        if (l.is_object() && l.value("id", 0) == id) return &l;
    return nullptr;
}

nlohmann::json* find_listing_mut(MarketState& st, int id) {
    for (auto& l : st.listings)
        if (l.is_object() && l.value("id", 0) == id) return &l;
    return nullptr;
}

int listing_id_field(const nlohmann::json& op) {
    if (op.contains("listing") && op["listing"].is_number_integer())
        return op["listing"].get<int>();
    if (op.contains("id") && op["id"].is_number_integer())
        return op["id"].get<int>();
    return 0;
}

/// Public view of a listing: everything except the payload bytes.
nlohmann::json listing_view(const nlohmann::json& l, bool detail) {
    nlohmann::json v = l;
    v.erase("payload_b64");
    if (!detail) v.erase("manifest");
    return v;
}

/// Copy of the scene pruned to the subtree rooted at `root`:
/// nodes outside the subtree and meshes they referenced are
/// dropped, parent/mesh indices remapped, clips cleared (animation
/// is not carried in a listing snapshot), materials and textures
/// carried whole. Returns false naming the reason when the subtree
/// cannot be snapshotted honestly (skinned mesh, no geometry).
bool prune_subtree(const Scene& scene, int root, Scene& out,
                   std::string& err, int& triangles) {
    std::set<int> keep;
    std::vector<int> stack = {root};
    while (!stack.empty()) {
        int ni = stack.back();
        stack.pop_back();
        if (!keep.insert(ni).second) continue;
        for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i)
            if (scene.nodes[static_cast<size_t>(i)].parent == ni)
                stack.push_back(i);
    }
    triangles = 0;
    bool any_mesh = false;
    for (int ni : keep) {
        const Node& n = scene.nodes[static_cast<size_t>(ni)];
        if (n.mesh < 0) continue;
        const Mesh& m = scene.meshes[static_cast<size_t>(n.mesh)];
        if (!m.joints.empty() || !m.skin.empty()) {
            err = "mesh '" + m.name +
                  "' is skinned; skinned assets cannot be listed "
                  "(pruning would orphan joint references)";
            return false;
        }
        any_mesh = true;
        for (const Face& f : m.faces)
            if (f.v.size() >= 3)
                triangles += static_cast<int>(f.v.size()) - 2;
    }
    if (!any_mesh || triangles == 0) {
        err = "subtree has no mesh geometry to list";
        return false;
    }
    out = scene;
    std::map<int, int> node_remap, mesh_remap;
    std::vector<Node> nodes;
    std::vector<Mesh> meshes;
    for (int i = 0; i < static_cast<int>(scene.nodes.size()); ++i) {
        if (!keep.count(i)) continue;
        node_remap[i] = static_cast<int>(nodes.size());
        nodes.push_back(scene.nodes[static_cast<size_t>(i)]);
    }
    for (Node& n : nodes) {
        n.parent = (n.parent >= 0 && node_remap.count(n.parent))
                       ? node_remap[n.parent]
                       : -1;
        if (n.mesh >= 0) {
            auto it = mesh_remap.find(n.mesh);
            if (it == mesh_remap.end()) {
                int nm = static_cast<int>(meshes.size());
                mesh_remap[n.mesh] = nm;
                meshes.push_back(scene.meshes[static_cast<size_t>(n.mesh)]);
                n.mesh = nm;
            } else {
                n.mesh = it->second;
            }
        }
    }
    out.nodes = std::move(nodes);
    out.meshes = std::move(meshes);
    out.clips.clear();
    out.active_clip = -1;
    out.selection = -1;
    out.active_camera = -1;
    out.face_sel.clear();
    out.edge_sel.clear();
    out.vert_sel.clear();
    return true;
}

/// Export a scene to GLB bytes via a temp file (the exporter is
/// path-based). The temp file is removed on every path out.
bool export_glb_bytes(const Scene& scene, std::vector<uint8_t>& bytes,
                      std::string& err) {
    std::string path = scratch_dir() + "/kiln-market-" +
                       std::to_string(static_cast<long long>(getpid())) +
                       ".glb";
    bool good = export_gltf(scene, path, err);
    if (good) {
        std::ifstream f(path, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(f),
                     std::istreambuf_iterator<char>());
        if (bytes.empty()) {
            err = "GLB snapshot export produced no bytes";
            good = false;
        }
    }
    std::remove(path.c_str());
    return good;
}

bool read_file(const std::string& path, std::vector<uint8_t>& bytes,
               std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot read '" + path + "'";
        return false;
    }
    bytes.assign(std::istreambuf_iterator<char>(f),
                 std::istreambuf_iterator<char>());
    return true;
}

}  // namespace

nlohmann::json market_to_json(const MarketState& st) {
    return {{"listings", st.listings},
            {"ledger", st.ledger},
            {"next_listing", st.next_listing},
            {"next_txn", st.next_txn}};
}

void market_from_json(const nlohmann::json& j, MarketState& st) {
    st = MarketState{};
    if (!j.is_object()) return;
    if (j.contains("listings") && j["listings"].is_array()) {
        for (const auto& l : j["listings"]) {
            // A listing that fails validation on load is dropped,
            // never silently repaired — a listing whose payload or
            // hash is missing cannot be verified, so it cannot be
            // sold.
            if (!l.is_object()) continue;
            if (!l.contains("id") || !l["id"].is_number_integer()) continue;
            if (str_field(l, "seller").empty()) continue;
            if (str_field(l, "content_hash").size() != 64) continue;
            if (str_field(l, "payload_b64").empty()) continue;
            if (str_field(l, "status") != "listed" &&
                str_field(l, "status") != "delisted")
                continue;
            st.listings.push_back(l);
        }
    }
    if (j.contains("ledger") && j["ledger"].is_array()) {
        for (const auto& t : j["ledger"]) {
            if (!t.is_object()) continue;
            if (!t.contains("txn") || !t["txn"].is_number_integer()) continue;
            st.ledger.push_back(t);
        }
    }
    if (j.contains("next_listing") && j["next_listing"].is_number_integer())
        st.next_listing = std::max(1, j["next_listing"].get<int>());
    if (j.contains("next_txn") && j["next_txn"].is_number_integer())
        st.next_txn = std::max(1, j["next_txn"].get<int>());
    // Counters never reuse an id that survived the load.
    for (const auto& l : st.listings)
        st.next_listing = std::max(st.next_listing, l.value("id", 0) + 1);
    for (const auto& t : st.ledger)
        st.next_txn = std::max(st.next_txn, t.value("txn", 0) + 1);
}

MarketResult market_list_op(Document& doc, const nlohmann::json& op) {
    Scene& scene = doc.scene;
    const std::string seller = str_field(op, "seller");
    const std::string title = str_field(op, "title");
    const std::string target = str_field(op, "target");
    if (seller.empty()) return fail("market_list: 'seller' is required");
    if (title.empty()) return fail("market_list: 'title' is required");
    if (target.empty()) return fail("market_list: 'target' node name is required");
    if (!op.contains("price") || !op["price"].is_number())
        return fail("market_list: numeric 'price' is required (recorded data; "
                    "no payment rail is connected)");
    double price = op["price"].get<double>();
    if (price < 0) return fail("market_list: price cannot be negative");
    int root = scene.find_node(target);
    if (root < 0)
        return fail("market_list: no node named '" + target + "'");

    Scene asset;
    std::string err;
    int triangles = 0;
    if (!prune_subtree(scene, root, asset, err, triangles))
        return fail("market_list: " + err);

    std::vector<uint8_t> bytes;
    if (!export_glb_bytes(asset, bytes, err))
        return fail("market_list: " + err);
    if (bytes.size() > kMaxPayloadBytes)
        return fail("market_list: GLB snapshot is " +
                    std::to_string(bytes.size()) +
                    " bytes, over the 64 MiB listing cap");

    nlohmann::json tags = nlohmann::json::array();
    if (op.contains("tags") && op["tags"].is_array())
        for (const auto& t : op["tags"])
            if (t.is_string()) tags.push_back(t);
    std::string licence = str_field(op, "licence");
    if (licence.empty()) licence = str_field(op, "license");
    if (licence.empty()) licence = "proprietary";
    std::string currency = str_field(op, "currency");
    if (currency.empty()) currency = "USD";

    // Provenance as product: the Family C manifest of the asset
    // subtree plus the recipe hash of the journal that built the
    // scene, and the Family F gate verdict measured now.
    nlohmann::json manifest = provenance_manifest(asset, doc.journal);
    GateResult gate = gate_validate_op(asset, nlohmann::json::object());
    nlohmann::json gate_record = {
        {"verdict", gate.data.value("verdict", std::string("unknown"))},
        {"passed", gate.data.value("passed", false)},
        {"counts", gate.data.value("counts", nlohmann::json::object())}};

    MarketState& st = scene.market;
    nlohmann::json listing = {
        {"id", st.next_listing},
        {"seller", seller},
        {"title", title},
        {"target", target},
        {"tags", tags},
        {"licence", licence},
        {"price", price},
        {"currency", currency},
        {"status", "listed"},
        {"content_hash", sha256_hex(bytes)},
        {"bytes", static_cast<int64_t>(bytes.size())},
        {"payload_b64", b64_encode(bytes)},
        {"manifest", manifest},
        {"manifest_hash", prov_content_hash(manifest)},
        {"gate", gate_record},
        {"triangles", triangles},
        {"animation_carried", false},
        {"created_tick", static_cast<int64_t>(scene.protocol.tick)},
        {"settlement", kSettlement}};
    st.listings.push_back(listing);
    ++st.next_listing;
    return ok("listed '" + title + "' as listing " +
                  std::to_string(listing.value("id", 0)),
              {{"listing", listing_view(listing, true)},
               {"settlement", kSettlement}});
}

MarketResult market_search_op(const Document& doc, const nlohmann::json& op) {
    const MarketState& st = doc.scene.market;
    std::string query = lower(str_field(op, "query"));
    std::string tag = lower(str_field(op, "tag"));
    std::string seller = str_field(op, "seller");
    std::string status = str_field(op, "status");
    if (status.empty()) status = "listed";
    bool has_max = op.contains("max_price") && op["max_price"].is_number();
    double max_price = has_max ? op["max_price"].get<double>() : 0;

    nlohmann::json results = nlohmann::json::array();
    for (const auto& l : st.listings) {
        if (status != "all" && str_field(l, "status") != status) continue;
        if (!seller.empty() && str_field(l, "seller") != seller) continue;
        if (has_max && l.value("price", 0.0) > max_price) continue;
        if (!tag.empty()) {
            bool hit = false;
            if (l.contains("tags") && l["tags"].is_array())
                for (const auto& t : l["tags"])
                    if (t.is_string() && lower(t.get<std::string>()) == tag)
                        hit = true;
            if (!hit) continue;
        }
        if (!query.empty()) {
            std::string hay = lower(str_field(l, "title") + " " +
                                    str_field(l, "target") + " " +
                                    str_field(l, "seller"));
            if (l.contains("tags") && l["tags"].is_array())
                for (const auto& t : l["tags"])
                    if (t.is_string()) hay += " " + lower(t.get<std::string>());
            if (hay.find(query) == std::string::npos) continue;
        }
        results.push_back(listing_view(l, false));
    }
    return ok(std::to_string(results.size()) + " listing(s) match",
              {{"listings", results},
               {"count", static_cast<int>(results.size())},
               {"settlement", kSettlement}});
}

MarketResult market_listing_op(const Document& doc, const nlohmann::json& op) {
    int id = listing_id_field(op);
    const nlohmann::json* l = find_listing(doc.scene.market, id);
    if (!l) return fail("market_listing: no listing " + std::to_string(id));
    return ok("listing " + std::to_string(id),
              {{"listing", listing_view(*l, true)},
               {"settlement", kSettlement}});
}

MarketResult market_acquire_op(Document& doc, const nlohmann::json& op) {
    Scene& scene = doc.scene;
    MarketState& st = scene.market;
    int id = listing_id_field(op);
    const std::string buyer = str_field(op, "buyer");
    if (buyer.empty()) return fail("market_acquire: 'buyer' is required");
    nlohmann::json* l = find_listing_mut(st, id);
    if (!l) return fail("market_acquire: no listing " + std::to_string(id));
    if (str_field(*l, "status") != "listed")
        return fail("market_acquire: listing " + std::to_string(id) +
                    " is delisted and cannot be acquired");
    if (buyer == str_field(*l, "seller"))
        return fail("market_acquire: seller '" + buyer +
                    "' cannot acquire their own listing " +
                    std::to_string(id));
    for (const auto& t : st.ledger)
        if (t.value("listing", 0) == id && str_field(t, "buyer") == buyer)
            return fail("market_acquire: '" + buyer +
                        "' already holds a licence for listing " +
                        std::to_string(id) + " (txn " +
                        std::to_string(t.value("txn", 0)) + ")");

    // Verify before granting: payload bytes and provenance
    // manifest must hash to exactly what was listed.
    std::vector<uint8_t> bytes;
    if (!b64_decode(str_field(*l, "payload_b64"), bytes))
        return fail("market_acquire: stored payload of listing " +
                    std::to_string(id) + " is not valid base64; refusing");
    std::string actual = sha256_hex(bytes);
    if (actual != str_field(*l, "content_hash"))
        return fail("market_acquire: content hash mismatch on listing " +
                    std::to_string(id) + " — listed " +
                    str_field(*l, "content_hash") + ", payload hashes to " +
                    actual + "; refusing, nothing granted");
    if (!l->contains("manifest") ||
        prov_content_hash((*l)["manifest"]) != str_field(*l, "manifest_hash"))
        return fail("market_acquire: provenance manifest hash mismatch on "
                    "listing " +
                    std::to_string(id) + "; refusing, nothing granted");

    std::string path = str_field(op, "path");
    if (!path.empty()) {
        std::ofstream f(path, std::ios::binary);
        if (!f)
            return fail("market_acquire: cannot write delivered GLB to '" +
                        path + "'");
        f.write(reinterpret_cast<const char*>(bytes.data()),
                static_cast<std::streamsize>(bytes.size()));
        if (!f)
            return fail("market_acquire: writing delivered GLB to '" + path +
                        "' failed");
    }

    nlohmann::json txn = {
        {"txn", st.next_txn},
        {"listing", id},
        {"seller", str_field(*l, "seller")},
        {"buyer", buyer},
        {"price", l->value("price", 0.0)},
        {"currency", str_field(*l, "currency")},
        {"licence", str_field(*l, "licence")},
        {"content_hash", str_field(*l, "content_hash")},
        {"settlement", kSettlement},
        {"tick", static_cast<int64_t>(scene.protocol.tick)}};
    st.ledger.push_back(txn);
    ++st.next_txn;
    nlohmann::json data = {{"transaction", txn},
                           {"delivered_bytes", static_cast<int64_t>(bytes.size())},
                           {"content_hash", actual},
                           {"manifest_hash", str_field(*l, "manifest_hash")},
                           {"settlement", kSettlement}};
    if (!path.empty()) data["delivered_path"] = path;
    return ok("acquired listing " + std::to_string(id) + " for '" + buyer +
                  "' — " + kSettlement,
              data);
}

MarketResult market_delist_op(Document& doc, const nlohmann::json& op) {
    MarketState& st = doc.scene.market;
    int id = listing_id_field(op);
    const std::string seller = str_field(op, "seller");
    nlohmann::json* l = find_listing_mut(st, id);
    if (!l) return fail("market_delist: no listing " + std::to_string(id));
    if (seller.empty() || seller != str_field(*l, "seller"))
        return fail("market_delist: only seller '" + str_field(*l, "seller") +
                    "' can delist listing " + std::to_string(id));
    if (str_field(*l, "status") == "delisted")
        return fail("market_delist: listing " + std::to_string(id) +
                    " is already delisted");
    (*l)["status"] = "delisted";
    return ok("delisted listing " + std::to_string(id),
              {{"listing", listing_view(*l, false)}});
}

MarketResult market_verify_op(const Document& doc, const nlohmann::json& op) {
    int id = listing_id_field(op);
    const nlohmann::json* l = find_listing(doc.scene.market, id);
    if (!l) return fail("market_verify: no listing " + std::to_string(id));
    std::vector<uint8_t> bytes;
    std::string source = "stored payload";
    std::string path = str_field(op, "path");
    if (!path.empty()) {
        std::string err;
        if (!read_file(path, bytes, err))
            return fail("market_verify: " + err);
        source = path;
    } else if (!b64_decode(str_field(*l, "payload_b64"), bytes)) {
        return fail("market_verify: stored payload of listing " +
                    std::to_string(id) + " is not valid base64");
    }
    std::string actual = sha256_hex(bytes);
    std::string expected = str_field(*l, "content_hash");
    bool content_ok = (actual == expected);
    bool manifest_ok = l->contains("manifest") &&
                       prov_content_hash((*l)["manifest"]) ==
                           str_field(*l, "manifest_hash");
    bool verified = content_ok && manifest_ok;
    return ok(verified ? "listing " + std::to_string(id) + " verified"
                       : "listing " + std::to_string(id) +
                             " FAILED verification",
              {{"listing", id},
               {"verified", verified},
               {"content_verified", content_ok},
               {"manifest_verified", manifest_ok},
               {"expected_hash", expected},
               {"actual_hash", actual},
               {"bytes", static_cast<int64_t>(bytes.size())},
               {"source", source}});
}

MarketResult market_ledger_op(const Document& doc, const nlohmann::json& op) {
    const MarketState& st = doc.scene.market;
    std::string actor = str_field(op, "actor");
    nlohmann::json txns = nlohmann::json::array();
    std::map<std::string, double> sold, bought;
    std::map<std::string, int> sold_n, bought_n;
    double total = 0;
    for (const auto& t : st.ledger) {
        std::string seller = str_field(t, "seller");
        std::string buyer = str_field(t, "buyer");
        double price = t.value("price", 0.0);
        sold[seller] += price;
        bought[buyer] += price;
        sold_n[seller] += 1;
        bought_n[buyer] += 1;
        total += price;
        if (actor.empty() || actor == seller || actor == buyer)
            txns.push_back(t);
    }
    nlohmann::json actors = nlohmann::json::object();
    std::set<std::string> names;
    for (const auto& kv : sold) names.insert(kv.first);
    for (const auto& kv : bought) names.insert(kv.first);
    for (const auto& name : names) {
        if (!actor.empty() && actor != name) continue;
        actors[name] = {{"sold_total", sold[name]},
                        {"sold_count", sold_n[name]},
                        {"bought_total", bought[name]},
                        {"bought_count", bought_n[name]},
                        {"net", sold[name] - bought[name]}};
    }
    return ok(std::to_string(txns.size()) + " transaction(s) — " +
                  kSettlement,
              {{"transactions", txns},
               {"count", static_cast<int>(txns.size())},
               {"actors", actors},
               {"total_recorded", total},
               {"settlement", kSettlement}});
}

}  // namespace kiln
