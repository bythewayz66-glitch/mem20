# Boolean shell accuracy (2026-12-09)

Branch: kilnz/s1-kernel/boolean-shell-accuracy
Tip: f0764e61726ea3b0d2952d69d98f9ab747c38c4b
Archive tag: archive/converged/kilnz-s1-kernel-boolean-shell-accuracy-2026-12-10

## Finding

The one-cell surface shell was left out of the solid, a fixed bias that made the
union volume error plateau at 3.25% from res 64 to 128.

## Fix

Shell cells are now classified by which side of the recorded surface their centre
is on, kept as kSurface with a separate side flag so extraction still sees the
straddle.

## Measured

- Union error: 2.74% at res 48, 1.20% at res 96 (converging, no longer plateauing)
- Difference: 0.25% / 0.34%
- check_op_sync exit 0
- pytest 288 passed, 7 skipped (was 284, +4 convergence tests)
- Union res 48: watertight, 0 boundary, 0 non-manifold, 0 non-finite
- Determinism: 3x sha256 identical, unique 1
- Build: 0 warnings, 0 errors, 1695952 bytes

## Open

Watertightness is resolution-dependent (closed at 48/96, open at 64/128) because
surface_nets skips a quad whose fourth cell is missing.

## Convergence note

This branch also changes mem20kilnz/engine/src/scene/voxel.cpp,
mem20kilnz/failures.md and mem20kilnz/tests/test_boolean_remesh_displace_skin.py.
Its mem20kilnz/TODO.md and roadmaps/kilnz.json edits were superseded by main's
newer versions at merge time; the substantive finding is recorded here instead.
