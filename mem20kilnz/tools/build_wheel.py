#!/usr/bin/env python3
"""Build the mem20kilnz platform wheel (v4.5 slice 7).

Stages the prebuilt `kiln` engine binary and the native libraries it
actually needs into `mem20kilnz/bin/` (gitignored, removed afterwards),
then builds the wheel through pip/setuptools with an honest platform tag:

    python3 tools/build_wheel.py [--plat manylinux_2_35_x86_64] [--out dist]

The platform tag defaults to this machine's glibc floor
(manylinux_<glibc>_x86_64 on Linux). CI builds on ubuntu-22.04 and passes
manylinux_2_35_x86_64 explicitly, so the published wheel's floor is the
CI runner's glibc, stated in docs/INSTALL.md — never lower than measured.

Bundled libraries are resolved from `ldd` on the built binary, minus the
system runtime every Linux already has (libc, libstdc++, libm, libdl,
libpthread, librt, libgcc_s, the loader). Everything else the binary
links — assimp and its non-system dependencies — is copied beside it;
the binary's $ORIGIN rpath (engine/Makefile) resolves them at runtime.
If ONNX Runtime was fetched into engine/third_party/onnxruntime (slice 6,
tools/fetch_neural.py --runtime-only), its library is bundled at the
$ORIGIN-relative path the binary already searches, so neural generation
works from the wheel once the user fetches the weights. Without it the
wheel still builds and gen_neural_* refuse by name.

This script builds and checksums; it does not publish. PyPI upload is a
public action gated on Jesse's explicit go-ahead (docs/INSTALL.md,
publish-day checklist).
"""
from __future__ import annotations

import argparse
import hashlib
import os
import platform
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PKG = ROOT / "mem20kilnz"
BIN_DIR = PKG / "bin"
ENGINE_BIN = ROOT / "engine" / "kiln"
ORT_LIB_DIR = ROOT / "engine" / "third_party" / "onnxruntime" / "lib"

# System runtime libraries present on every glibc Linux; bundling them
# would be wrong (they must match the host loader/kernel ABI).
_SYSTEM_LIBS = {
    "libc.so.6", "libstdc++.so.6", "libm.so.6", "libdl.so.2",
    "libpthread.so.0", "librt.so.1", "libgcc_s.so.1", "libutil.so.1",
    "libresolv.so.2", "libnsl.so.2",
}


def _die(msg: str) -> int:
    print(f"build_wheel: {msg}", file=sys.stderr)
    return 1


def default_plat() -> str:
    if sys.platform.startswith("linux"):
        ver = platform.libc_ver()[1]  # e.g. "2.39"
        major, _, minor = ver.partition(".")
        return f"manylinux_{major}_{minor}_{platform.machine()}"
    return f"{sys.platform}_{platform.machine()}"


def bundled_libs(binary: Path) -> list[Path]:
    """Non-system shared libraries `binary` needs, resolved via ldd."""
    out = subprocess.run(["ldd", str(binary)], capture_output=True,
                         text=True, check=True).stdout
    libs: list[Path] = []
    for line in out.splitlines():
        m = re.match(r"\s*(\S+)\s+=>\s+(\S+)", line)
        if not m:
            continue
        soname, path = m.group(1), Path(m.group(2))
        if soname in _SYSTEM_LIBS:
            continue
        if not path.is_file():
            raise RuntimeError(f"ldd names {soname} at {path}, which does not exist")
        libs.append(path)
    return libs


def stage() -> list[str]:
    """Copy binary + libraries into mem20kilnz/bin/. Returns what was staged."""
    if not ENGINE_BIN.is_file():
        raise RuntimeError(
            f"engine binary missing at {ENGINE_BIN} — build it first "
            "(make -C engine, or kiln build-engine)")
    if BIN_DIR.exists():
        shutil.rmtree(BIN_DIR)
    BIN_DIR.mkdir(parents=True)
    staged: list[str] = []
    shutil.copy2(ENGINE_BIN, BIN_DIR / "kiln")
    (BIN_DIR / "kiln").chmod(0o755)
    staged.append("bin/kiln")
    ort_present = ORT_LIB_DIR.is_dir()
    for lib in bundled_libs(ENGINE_BIN):
        # Copy the real file under its SONAME so the loader finds it by
        # the name recorded in the binary's DT_NEEDED.
        soname = subprocess.run(
            ["objdump", "-p", str(lib)], capture_output=True, text=True,
            check=True).stdout
        m = re.search(r"SONAME\s+(\S+)", soname)
        name = m.group(1) if m else lib.name
        if ort_present and name == "libonnxruntime.so.1":
            continue  # staged once, below, at the $ORIGIN-relative path
        shutil.copy2(lib, BIN_DIR / name)
        staged.append(f"bin/{name}")
    if ort_present:
        dest = BIN_DIR / "third_party" / "onnxruntime" / "lib"
        dest.mkdir(parents=True)
        real = [p for p in sorted(ORT_LIB_DIR.glob("libonnxruntime.so*"))
                if not p.is_symlink()]
        if not real:
            raise RuntimeError(f"no libonnxruntime in {ORT_LIB_DIR}")
        # One copy, under the DT_NEEDED soname. The binary's RPATH
        # ($ORIGIN/third_party/onnxruntime/lib) resolves it there.
        shutil.copy2(real[0], dest / "libonnxruntime.so.1")
        staged.append("bin/third_party/onnxruntime/lib/libonnxruntime.so.1")
    return staged


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--plat", default="", help="wheel platform tag "
                    "(default: this machine's glibc floor)")
    ap.add_argument("--out", default=str(ROOT / "dist"), help="output directory")
    ap.add_argument("--keep-staged", action="store_true",
                    help="leave mem20kilnz/bin/ staged after building")
    args = ap.parse_args(argv)

    plat = args.plat or default_plat()
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    # setuptools caches package data under build/; a release wheel must
    # contain exactly what stage() staged this run, never a stale copy.
    for stale in (ROOT / "build", ROOT / "mem20kilnz.egg-info"):
        if stale.exists():
            shutil.rmtree(stale)
    try:
        staged = stage()
    except (RuntimeError, subprocess.CalledProcessError) as exc:
        return _die(str(exc))
    print(f"staged {len(staged)} file(s) into mem20kilnz/bin/:")
    for s in staged:
        print(f"  {s}")
    env = dict(os.environ, KILNZ_WHEEL_PLAT=plat)
    try:
        proc = subprocess.run(
            [sys.executable, "-m", "pip", "wheel", ".", "--no-build-isolation",
             "--no-deps", "--no-cache-dir", "-w", str(out)],
            cwd=ROOT, env=env, capture_output=True, text=True)
        sys.stdout.write(proc.stdout)
        sys.stderr.write(proc.stderr)
        if proc.returncode != 0:
            return _die(f"pip wheel failed rc={proc.returncode}")
    finally:
        if not args.keep_staged and BIN_DIR.exists():
            shutil.rmtree(BIN_DIR)
    wheels = sorted(out.glob("mem20kilnz-*.whl"))
    if not wheels:
        return _die(f"no wheel produced in {out}")
    lines = []
    for w in wheels:
        digest = hashlib.sha256(w.read_bytes()).hexdigest()
        lines.append(f"{digest}  {w.name}")
        print(f"wheel: {w} ({w.stat().st_size} bytes) sha256 {digest}")
    (out / "SHA256SUMS").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"checksums: {out / 'SHA256SUMS'}")
    print("not published: PyPI upload needs Jesse's explicit go-ahead "
          "(docs/INSTALL.md publish-day checklist)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
