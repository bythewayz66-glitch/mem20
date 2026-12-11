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

## 17. DSL passthrough as a first-match branch (2026-12-11)

Rejected in favour of a last-resort call after the intent layer. The generic
passthrough that gives every dispatched op a DSL verb was first wired into
`dsl_command` as a branch that matched before `nl_intent`. That shadowed the
intent layer, which owns phrases like `select_faces region top`: the passthrough
turned it into `{"op":"select_faces","target":"region"}` and dropped `top`, so
the selection was empty and `extrude` then failed with `extrude: no faces
selected`. Measured: `test_mesh_edit_changes_face_count` went from passing to
failing, and the pytest FAILED set grew by exactly that one test. The passthrough
is now consulted only after `nl_intent` returns false, through an explicit verb
registry so the op-sync gate can still see each verb is supported. After the
move the FAILED set is byte-identical to the pre-change baseline.

## 18. Linking the vendored HDF5 on glibc < 2.38 (2026-12-11)

Not a code defect — a portability constraint, recorded so it is not rediscovered
as a mystery link error. `third_party/alembic/lib/libhdf5.a` references the
glibc >= 2.38 `__isoc23_strtol` / `__isoc23_strtoul` / `__isoc23_strtoll` /
`__isoc23_strtoull` / `__isoc23_sscanf` symbols. On Debian 12 (glibc 2.36) the
link fails with undefined references to all five; the engine cannot be built as
shipped on that host. Measured on this host: `make` reaches the link step and
fails with `undefined reference to __isoc23_strtol` and four siblings. The CI
job pins `ubuntu-24.04` (glibc 2.39), where it links clean. A local build on an
older glibc needs either the vendored HDF5 rebuilt against the target glibc, or
the Alembic slice dropped from the default link. A shim providing the five
symbols as thin wrappers over the C99 functions was used to run the gates here;
it is a workaround for the gate run, not a fix, and is not committed.

## 19. A CI job limited by a path filter (2026-12-11)

Rejected. Restricting `kilnz-build.yml` to `paths: mem20kilnz/**` would save
runner minutes on unrelated changes. Kept unfiltered instead. The engine links
against vendored artefacts under `third_party/` and reads `roadmaps/kilnz.json`;
a change to any of them can break the build, and the failure this gate exists to
prevent — a red `main` that merged because nothing built on the PR — came from a
file that no path filter would have singled out. A gate with a hole in it is the
bug, not the saving.
