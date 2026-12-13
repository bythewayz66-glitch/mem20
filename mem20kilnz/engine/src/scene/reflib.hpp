#pragma once

// v5 slice 2 — reference library + OCR ingestion (Jesse, Dec 12
// 2026: "a built in system for getting your reference images and
// measurements and somewhere to easily access them live ... for you
// to access, you being the agent. Take it out of the active context
// but keep it readily available, so more important info can hold
// the active content.").
//
// The library stores reference sets — seven-view turnaround, texture
// reference, observations/measurements — indexed by subject, view
// and stage, persisted in scene JSON with provenance per reference
// (source, licence, measurer, date). Query ops return small bounded
// answers on demand: one view, one measurement, one palette. The
// agent's active context holds the sculpt; the library holds the
// evidence.
//
// Images are referenced by path with a SHA-256 content hash and real
// dimensions measured at ingest; ref_verify re-hashes the files and
// names missing/changed ones. Image bytes are not embedded in scene
// JSON — that would bloat every undo snapshot and save. The hash is
// the accountability: a view that changed on disk is detected, never
// silently trusted.
//
// Measurements are structured data (ratios, angles, lengths,
// colours) that beauty_critique consumes as brief observations and
// the lens cross-section consumes as profile targets (lens ops land
// in v5 slice 1; ref_brief emits the shared shape by name).
//
// OCR ingestion (Upgrade 5): dimension labels from blueprint/spec/
// signage images extracted into the measurement library by a real
// OCR engine — tesseract, CPU-only, invoked as a subprocess. When
// no OCR backend is installed the op refuses by name and points at
// ref_measure_add, the structured manual path that works regardless.
// OCR output is never faked: measurements carry
// source="ocr:tesseract <version>" and the raw recognised text is
// returned so the agent can audit every extracted number.

#include <nlohmann/json.hpp>
#include <string>

namespace kiln {

struct Scene;

/// Reference-library state, serialized in scene JSON like the other
/// family states so save/load, undo and the journal round-trip it.
/// subjects: [{name, kind, note, views[], measurements[], palette}]
/// view: {view, stage, path, sha256, bytes, width, height, mime,
///        source, licence, measurer, date}
/// measurement: {name, kind, value, unit, stage, source, measurer,
///        date, note}
/// palette: {colours: [[r,g,b],...], source, measurer, date} | null
struct RefLibState {
    nlohmann::json subjects = nlohmann::json::array();
};

nlohmann::json reflib_to_json(const RefLibState& st);
void reflib_from_json(const nlohmann::json& j, RefLibState& st);

/// Result of one reflib op; ops.cpp converts it into an OpResult.
struct RefLibResult {
    bool ok = true;
    std::string message;
    nlohmann::json data = nlohmann::json::object();
};

RefLibResult ref_subject_add_op(Scene& scene, const nlohmann::json& op);
RefLibResult ref_view_add_op(Scene& scene, const nlohmann::json& op);
RefLibResult ref_measure_add_op(Scene& scene, const nlohmann::json& op);
RefLibResult ref_palette_set_op(Scene& scene, const nlohmann::json& op);
RefLibResult ref_query_op(const Scene& scene, const nlohmann::json& op);
RefLibResult ref_list_op(const Scene& scene, const nlohmann::json& op);
RefLibResult ref_brief_op(const Scene& scene, const nlohmann::json& op);
RefLibResult ref_verify_op(const Scene& scene, const nlohmann::json& op);
RefLibResult ref_remove_op(Scene& scene, const nlohmann::json& op);
RefLibResult ref_ocr_status_op(const Scene& scene, const nlohmann::json& op);
RefLibResult ref_ocr_ingest_op(Scene& scene, const nlohmann::json& op);

}  // namespace kiln
