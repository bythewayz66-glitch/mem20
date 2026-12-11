#pragma once

// Beyond v3.0 (v4.0 slice 11) — Public asset marketplace,
// provenance as product. ROADMAP-4.0.md, from VISION.md §4.
//
// What already existed before this slice, and is NOT rebuilt here:
// Family C provenance (per-mesh manifest, recipe hash, lineage,
// tamper detection), Family J mem20 substrate (asset catalogue,
// lifecycle draft/review/published, release bundles), the P17
// factory brief-to-catalogue loop with ground records, Family F
// verification-as-a-service gates, and Family D receipts. An asset
// could be catalogued, gated, and provenanced — but it could not
// be LISTED for another agent to discover, inspect the provenance
// of, and acquire with the delivered bytes verified against what
// was listed. That is the gap this module builds.
//
// The marketplace layer:
// - market_list snapshots the named node's subtree as a GLB (the
//   exact bytes a buyer receives), hashes them with SHA-256, and
//   records a listing: seller, title, tags, licence terms, price,
//   the content hash, the Family C provenance manifest of the
//   asset (per-mesh geometry hashes + recipe hash of the journal
//   that built it), and the Family F gate verdict measured at
//   listing time. Provenance is not decoration on the listing;
//   it is what the listing sells alongside the geometry, and
//   acquisition re-verifies it before granting anything.
// - market_search / market_listing are discovery: filter by text,
//   tag, seller, price ceiling, status; the detail view carries
//   the full manifest and gate record, never the payload bytes.
// - market_acquire verifies before it grants: the stored payload
//   must hash to the listed content hash and the stored manifest
//   must hash to the listed manifest hash, or the acquisition
//   refuses naming the mismatch and writes nothing. On success it
//   optionally writes the GLB to a path and appends a ledger
//   entry recording seller, buyer, price, licence, and hash.
// - market_verify checks delivered bytes (a file path, or the
//   stored payload) against a listing, so a buyer can prove what
//   they received is what was listed — and a tampered file fails
//   by name, with both hashes reported.
// - market_delist withdraws a listing (seller only). The ledger
//   is append-only; delisting never rewrites history.
// - market_ledger reports transactions and per-actor totals.
//
// MONEY BOUNDARY, stated exactly: price is recorded data and
// nothing more. No payment provider is connected, no money moves,
// and every ledger entry and acquisition result says so in its
// settlement field: "not settled — no payment rail connected".
// Whether this becomes a real-money mem20 shop product is Jesse's
// master decision; this slice builds the machinery that decision
// would switch on, and fakes no payment success in the meantime.
//
// Snapshot semantics: the payload is frozen at listing time. Later
// edits to the scene do not change what a buyer receives — that
// is the point of listing bytes with a hash. The price of that
// honesty is storage: the payload rides in scene JSON (base64),
// so undo snapshots and session saves carry it. Listings over
// 64 MiB of GLB are refused by name rather than bloating every
// save. Skinned assets (meshes with joints) are refused at
// listing: pruning a subtree would orphan joint references, and a
// corrupt GLB with a valid hash is worse than a named refusal.
// Animation clips are not carried in the snapshot; the listing
// records that. Materials and textures are carried whole.
//
// Read-only split: market_search, market_listing, market_verify
// and market_ledger read. market_list, market_acquire and
// market_delist mutate (a refused acquire/delist writes nothing,
// so the dispatch block pops its undo entry).

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;
struct Document;

/// Marketplace state, stored on the Scene like CollabState:
/// serialized in scene JSON so save/load, undo and the journal
/// round-trip it. Everything here is a pure function of the
/// journaled market ops, so a journal replay reproduces it.
/// - listings: [{id, seller, title, target, tags, licence, price,
///   currency, status, content_hash, bytes, payload_b64, manifest,
///   manifest_hash, gate, triangles, animation_carried,
///   created_tick}] in listing order.
/// - ledger: [{txn, listing, seller, buyer, price, currency,
///   licence, content_hash, settlement, tick}] in transaction
///   order. Append-only.
/// - next_listing / next_txn: id counters, start at 1.
struct MarketState {
    nlohmann::json listings = nlohmann::json::array();
    nlohmann::json ledger = nlohmann::json::array();
    int next_listing = 1;
    int next_txn = 1;
};

nlohmann::json market_to_json(const MarketState& st);
void market_from_json(const nlohmann::json& j, MarketState& st);

/// Result of one market op: ok/message plus structured data.
/// ops.cpp converts it to OpResult, like CollabResult.
struct MarketResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

MarketResult market_list_op(Document& doc, const nlohmann::json& op);
MarketResult market_search_op(const Document& doc, const nlohmann::json& op);
MarketResult market_listing_op(const Document& doc, const nlohmann::json& op);
MarketResult market_acquire_op(Document& doc, const nlohmann::json& op);
MarketResult market_delist_op(Document& doc, const nlohmann::json& op);
MarketResult market_verify_op(const Document& doc, const nlohmann::json& op);
MarketResult market_ledger_op(const Document& doc, const nlohmann::json& op);

}  // namespace kiln
