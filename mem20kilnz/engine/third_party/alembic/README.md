# Alembic SDK (vendored)

The real Alembic C++ SDK, vendored so the kiln build is hermetic: any
host that checks out this repo can build H17 Alembic without installing
an SDK of its own. (apt on the build host knows neither `libalembic-dev`
nor `libimath-dev`; conda-forge's package named "alembic" is the wrong
thing — a Python database migration tool.)

## Provenance

Built Dec 10, 2026 with vcpkg (Microsoft's C++ package manager) from
`github.com/microsoft/vcpkg`:

```
./vcpkg install 'alembic[hdf5]'
```

- **Alembic 1.8.12** — BSD-3-Clause, `github.com/alembic/alembic`
- **HDF5 2.3.0** — BSD-style, `github.com/HDFGroup/hdf5` (enables
  reading HDF5-backed `.abc` files as well as Ogawa)
- **Imath 3.2.3** — BSD-3-Clause, `github.com/AcademySoftwareFoundation/Imath`
- **libaec 1.1.4 / libsz (szip)** — HDF5's SZIP codec dependencies

The vcpkg install lives at `~/workspace/tools/vcpkg/installed/x64-linux`;
this directory is a copy of its `include/` tree (Alembic, Imath, HDF5
public headers) and the five static libraries it links against:

- `lib/libAlembic.a`, `lib/libImath-3_2.a`, `lib/libhdf5.a`,
  `lib/libaec.a`, `lib/libsz.a`

kiln links them **statically** (see `engine/Makefile`), so the deployed
binary needs no Alembic SDK at runtime — on jnet1 or anywhere else.

## Refreshing

To refresh, rebuild with vcpkg and copy the same two trees again:

```
cd ~/workspace/tools/vcpkg
./vcpkg install 'alembic[hdf5]'
cp -r installed/x64-linux/include/. <repo>/mem20kilnz/engine/third_party/alembic/include/
cp installed/x64-linux/lib/{libAlembic,libImath-3_2,libhdf5,libaec,libsz}.a \
   <repo>/mem20kilnz/engine/third_party/alembic/lib/
```

Big native builds must run with `TMPDIR=/home/hatch/workspace/.tmp-build`
— the 512 MB `/tmp` tmpfs fills and kills the HDF5 build.

## What kiln uses

- `Alembic/AbcGeom/OPolyMesh.h` — `OPolyMeshSchema::Sample`
  (positions, face indices/counts, vertex normals, vertex UVs)
- `Alembic/AbcGeom/OXform.h` — per-mesh world transform
- `Alembic/AbcCoreOgawa/All.h` — Ogawa writer (the `.abc` default)
- `Alembic/AbcCoreFactory/All.h` — `IFactory::getArchive`, which
  auto-detects Ogawa and HDF5-backed archives on read
- `Alembic/AbcGeom/IPolyMesh.h` / `IXform.h` — the reader side

The writer emits Ogawa `.abc` (what Blender writes by default). The
reader accepts Ogawa and HDF5-backed archives. A `.abc` written by
Blender imports through the same path and is verified by test.
