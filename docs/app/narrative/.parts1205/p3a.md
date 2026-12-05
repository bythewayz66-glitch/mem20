## 10. The fifth primitive, and the number that was read as something else

At 09:13 MDT on 4 December — 15:13Z — `ebf6ec52` fixed a geometry defect that had been visible in a printed number since the first phase of the kiln, and the failure entry written for it is the best piece of writing in the repository this week.

The defect: the sphere, cylinder, cone and torus were all wound inward, while the cube was wound outward. Four of five closed primitives reported a **negative signed volume**. Nothing caught it. Surface area, edge counts, the `watertight` test and `nonmanifold_edges` are all orientation-blind. Only the sign of `signed_volume` shows it — and that number was already being printed and read as *"a winding-orientation sign, not a geometry error"*, which is how it survived P1.

The fix is at `finish()` in `engine/src/scene/scene.cpp`, the one function every primitive returns through. It computes the signed volume and reverses all faces when it is negative. The commit states the cost: one extra pass over the faces at primitive-construction time, negligible against the tessellation that just happened.

The measurements, before and after, are in the commit and in `roadmaps/kilnz.json`:

| primitive | before | after |
|---|---|---|
| cube | 1.0 | 1.0 (unchanged) |
| sphere | −0.5088 | +0.5088 |
| cylinder | −0.7765 | +0.7765 |
| cone | −0.2588 | +0.2588 |
| torus | −0.2113 | +0.2113 |
| plane | 0.0 | 0.0 (unchanged) |

Cube and plane being unchanged is the evidence that the fix did not disturb what was already correct — which is the check that a choke-point fix most needs, because a choke point touches everything.

The gates: `check_op_sync` exit 0; pytest 284 passed, 7 skipped (was 279, plus 5 new); `mesh_metrics` 0 non-finite, 0 degenerate, 0 non-manifold; determinism 3× sha256 `6612019ae60c69e87d9e2701fa0be87141576d2e2c08ec44a74174f41cf6b151`; build 0 warnings, 0 errors, 1,687,512 bytes.

And then the consequence that the commit records because it would otherwise be a silent regression: reversing a face reorders its corners, so the `corner_attr` array — three per face, in face order — would attribute authored normals and UVs to the wrong vertices. The fix clears `corner_attr` when it reverses, and `mesh_sync_render` recomputes, which is the same path it already takes whenever the corner array does not line up with the faces.

`failures.md` entry 43 is the reasoning, and it is worth quoting because it is the exact register this series is trying to hold. The obvious fix is to reverse the face order in each of the four generators. That was rejected, and the measurement that rejected it is: *"the generators are independent hand-written loops, and nothing in the build enforces a winding convention, so a fifth primitive added later would repeat the mistake silently. The gate set cannot catch it either: surface area, edge counts, `watertight` and `nonmanifold_edges` are all orientation-blind."* So the fix went into the choke point, and the entry names the cost of that choice — the `corner_attr` drop — rather than presenting the choice as free.

`b0f7a05b` and `309b6738` and `33e98185` and `01ef17c0` are the evidence trail: `TODO.md` gained a P7 section with the before/after measurements and all four gates verbatim; the P1 note that read the negative volume as *"not a geometry error"* was marked closed and corrected, with the correction stating that it was four primitives, not one; `roadmaps/kilnz.json` moved P7 from `planned` to `in_progress` with the landed slice recorded and the remainder listed as open.

That remainder is substantial and the roadmap states it: B-Rep kernel (no Solid/Shell/Face/Edge, no NURBS, no exact fillets), exact booleans (voxel today, 4.9–16.1% volume error), solid fillet and chamfer, loft/sweep/revolve as solids, a sketch constraint solver, and a tessellation bridge. P7 is in progress, not done, and the roadmap says so in the same field where it records the win.

> **What broke.** Four of five closed primitives were wound inward and reported a negative signed volume. The cause was that each primitive is an independent hand-written loop and nothing in the build enforced a winding convention. The symptom was a negative number that had been printed on every run since P1 and read as a sign convention rather than a defect — which is the important part, because the number was not hidden. It was displayed, and it was interpreted away.

> **What we learned.** The lesson is in the failure entry and it is a rule about gates, not about geometry: *a gate that is orientation-blind cannot catch an orientation defect, and a number that is printed but not asserted is not a gate.* `signed_volume` was computed, printed and read for weeks. It became a gate only when someone asked what its sign meant. The rule to apply: for every metric the build prints, either assert a range on it or write down why the range is not asserted. A printed number with no assertion is a number that will eventually be explained away. The second lesson is the choke-point argument, and it generalises: when the same defect appears in N independent implementations, fix the invariant at the point they all pass through, because fixing N implementations leaves the N+1th free to repeat it — and then record what the choke-point fix costs, as this one did with `corner_attr`.

---

