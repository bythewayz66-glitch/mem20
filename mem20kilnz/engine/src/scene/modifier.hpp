#pragma once

// Modifier stack (v2.0 P9 slice 1).
//
// A modifier is a named, parameterised, non-destructive operation held on a
// mesh. The base mesh is never touched by the stack: evaluation copies the
// base and applies the enabled modifiers in order, so the stack can be
// reordered, toggled, removed, or baked (`modifier_apply`) without losing
// the original geometry. What the stack cannot do it refuses, with the
// reason named, at add/set time for bad parameters and at evaluation time
// for geometry that no longer fits (a bevel edge that a previous modifier
// removed, a bevel amount wider than the shortest selected edge).
//
// This header holds only the data. The Mesh field lives in scene.hpp and
// the evaluation lives in modifier.cpp, because a modifier operates on a
// Mesh and Mesh is defined there.

#include "../core/math.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kiln {

enum class ModifierType { Mirror, Array, Bevel };

const char* modifier_type_name(ModifierType t);
bool parse_modifier_type(const std::string& s, ModifierType& out);

/// One entry in a mesh's modifier stack.
///
/// Parameters are per type; the others are ignored, never read:
/// - Mirror reads `axis` (0 = x, 1 = y, 2 = z).
/// - Array reads `count` (copies, 2..16) and `offset` (per-copy step).
/// - Bevel reads `amount` (> 0) and either every edge (`all_edges`) or
///   the explicit `edges` list (vertex-index pairs into the mesh at
///   evaluation time).
struct Modifier {
    std::string name;  ///< unique within the stack; auto-named from the type
    ModifierType type = ModifierType::Mirror;
    bool enabled = true;
    int axis = 0;
    int count = 3;
    Vec3 offset{1.2f, 0, 0};
    float amount = 0.12f;
    bool all_edges = true;
    std::vector<std::pair<uint32_t, uint32_t>> edges;
};

}  // namespace kiln
