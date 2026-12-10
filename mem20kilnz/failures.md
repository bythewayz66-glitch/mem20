# KilNZ failures and rejected approaches

This is the record of approaches that were tried and failed, with the
measurement that killed them. Writing them down is not administration: a
rejected approach that is not recorded gets retried in six months by someone
who does not know it was already measured.

---

## 1. Quadric edge collapse decimation (2026-09-27)

Rejected in favour of vertex clustering. Measured on a sphere: 20-79%
volume loss depending on ratio, and it could not hit the requested target
face count at all. Clustering hits the ratio exactly and drifts 6-20x less.

## 2. Point-in-triangle rasterization (2026-09-27)

Rejected in favour of SAT (13 axes). Testing one corner per cell left
diagonal gaps in the surface barrier, the exterior flood leaked through them,
and boolean volumes overshoot by 59% to 377%.

## 3. Marching cubes for surface extraction (2026-09-27)

Rejected in favor of surface nets. MC needs 256-entry tables per case,
produces far more sliver faces on thin features, and spreads triangles less
evenly. Surface nets is table-free and gives one vertex per straddling cell.

## 4. Hand-reasoned quad winding per edge axis (2026-09-27)

Rejected in favor of measuring the normal and flipping when it opposes the
inside-to-outside direction. The hand-reasoned order got one of the three
passes backwards, which left the surface watertight and correctly sized but
with inconsistent winding, so the divergence-theorem volume cancelled: a
unit sphere read 1.22 instead of 4.19.

## 5. One-cell shell treated as not solid (2026-09-27)

This is the original design, and it is the reason remesh and boolean both
lose volume. The conservative rasterizer marks a full cell of shell around
every surface, so excluding it erodes the solid by one cell all round. On a
unit sphere that is 7%; on the thin lens where two spheres overlap it destroys
half the volume. Replaced by classifying each shell cell by which side of the
surface its centre is on.

## 6. Decimation by face count alone (2026-09-27)

Rejected. Face count is not a proxy for quality: a mesh can hit the count
and be non-manifold or self-intersecting. Decimation now refuses a mesh that
is not a closed surface and reports real counts.

## 7. Remesh to a target face count by guessing the resolution (2026-09-27)

Rejected. The resolution to face count relationship is not linear and
depends on the shape. The implementation bisects on resolution and measures
the result, which is slower but correct.

## 8. Skin weights in memory only (2026-09-27)

Rejected. `skin` filled the mesh and `describe` reported skinned=True,
but the exporter wrote no JOINTS_0, no WEIGHTS_0 and no skins array, so
the weights vanished on save. The exporter now writes the full skin chain.

## 9. Bones only from import (2026-09-27)

Rejected. Bones could only arrive via glTF/FBX import, which left parent,
pose, IK and skin unusable on a built scene. `bone` is now a create
primitive.

## 10. Boolean in local space (2026-09-27)

Rejected. Two overlapping cubes union to 12 in world space, but the
operands were used in local space, so a translated operand landed on top
of the other and the union read 8. The operands are now world-space.

## 11. Sphere intersection by binary field (2026-09-27)

Known limitation, pinned as a failing test. Two unit spheres overlapping by
1 give a lens whose tips are thin; the conservative rasterizer consumes a
whole cell of shell there. Measured 51% low. A signed distance field is
the proper fix, not a resolution bump.

## 12. Sphere difference by binary field (2026-09-27)

Known limitation, pinned as a failing test. Measured ~42% high and 25-28
non-manifold edges, so the result is not even a valid closed surface. Same
fix: a signed distance field.

## 13. Fixing the four inverted primitives one by one (2026-12-04)

Rejected. Nothing in the build enforces a winding convention, and the
gate set is orientation-blind: surface area, edge counts, watertight and
nonmanifold all pass regardless of winding. Only the sign of signed_volume
shows it. A fifth primitive added later would repeat the mistake silently.
Fixed instead at `finish()`, the one function every primitive returns through.

## 14. Overwriting the shell state with interior/exterior (2026-12-09)

Rejected in favor of a separate side flag. The first attempt at classifying
the one-cell shell set `estate[ci] = kInterior` or `setExterior`. That made
the cell stop straddling, and surface nets only places a vertex in a cell that
straddles, so the boundary lost its vertices and the surface opened up.
Measured on the cube union at res 64: **346 boundary edges**, watertight False,
while the volume was correct. The cell now stays `kSurface` with a
separate `side` flag, so extraction still sees the straddle and the volume
counts the cell as solid.

## 15. Majority vote alone to close the surface (2026-12-09)

Rejected as sufficient. Two majority-vote passes over the shell side flags
smooth the ragged boundary, but they cannot close a hole where surface nets
skips a quad because one of the four cells around an edge is missing. Measured
on the cube union: closed at res 48 and 96, open at res 64 (346 boundary
edges) and 128 (1300). The volume is right in every case, so this is a
closure problem, not an accuracy one. The proper fix is in `surface_nets`, which
must handle a missing neighbour rather than skipping the quad.

## 16. Speck removal to close the surface (2026-12-09)

Rejected. A filter that deletes a solid or empty cell with no same-state
neighbour was added and measured. It did not close the surface at res 64
or 128, because the holes come from a missing fourth cell around an edge,
not from an isolated cell. The filter was removed rather than shipped as
dead code.

## 17. One subject key for every op family (2026-12-10)

Rejected. The first passthrough used `name` as the positional subject for
`clip_*` and `graph_*` and `target` for everything else. Measured:
`graph_node g1 type=primitive name=cube` failed with
`graph_node: no graph named ''` — `graph_node` requires `graph`, and `name`
is a *different* argument of the same op (the node's own name). A single
rule across families therefore could not work: `graph_set` takes `graph`,
`clip_set` takes `name`, `key` takes `target`. Fixed by choosing the subject
key by family, and the test `test_graph_verbs_use_graph_as_subject` pins it.

## 18. Counting DSL coverage by `c == "<op>"` alone (2026-12-10)

Rejected as a metric. `check_op_sync.py` decides an op is unreachable if no
`c == "<op name>"` exists. Measured against the real dispatcher, that
over-counts in one direction and under-counts in the other:

- **Over-counts.** 13 of the 42 op names are aliases whose canonical verb
  emits a different op string — `flip` emits `flip_normals`, `loopcut`
  emits `loop_cut`, `weld` emits `weld_distance`, `select faces` emits
  `select_faces`. All were reachable; all were reported as gaps.
- **Under-counts.** A compound verb (`select faces`, `delete faces`) is
  reachable but its op name never appears as a `c ==` literal, so 9 ops
  stay in the advisory after the passthrough landed.

The advisory is a useful floor, not a coverage proof. Nothing in the build
enforces that an advertised op is authorable, which is how 452 ops shipped
with a third of them JSON-RPC-only. Correct metric: drive each op through
`command()` and assert `ok`, which is what `test_dsl_verb_parity.py` starts
and what a generated sweep would finish.

## 19. Merging a branch that does not compile (2026-12-10)

Recorded, not a code rejection. `main` at the start of this cycle failed to
build: `src/scene/voxel.cpp:630` had `+*i` where `++i` was meant, landed by
PR #528. `make` produced two errors and **no gate could run**. Nothing in
the merge path compiles the tree — the gates are scripts a person or agent
chooses to run. A `make` job on every PR is the fix; it is not in place.

## 20. Trusting a test count without a baseline (2026-12-10)

Recorded. After the DSL change the suite read `12 failed, 1142 passed`, which
looks like 12 regressions. It is not: the unmodified tree reads
`18 failed, 1136 passed`. Proven by reverting `agent.cpp`, rebuilding and
re-running, then diffing the two `FAILED` lists with `comm`. The 6-test delta
is exactly the new test file. Without that baseline the number would have
been read backwards — "12 new failures" instead of "6 tests now pass".
