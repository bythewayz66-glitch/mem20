#!/bin/sh
# Kilnz installer — https://kilnz.mem20.com/install.sh
#
#   curl -fsSL https://kilnz.mem20.com/install.sh | sh
#
# Kilnz is an AI-only 3D modeler: 1,270 ops, 1,000 of them with no
# Blender equivalent. It is built for agents, not humans — no viewport,
# no pretend mouse clicks. Agents declare intent, measure what they
# made, and repair with numbers.
#
# What this script does, printing every step, never using sudo:
#   1. Checks prerequisites and fails loudly, naming what's missing:
#      Python >= 3.11, a C++17 compiler (g++), make, libassimp, zlib,
#      curl, tar. (The PyPI wheel, when published, needs none of the
#      build tools; until then this is an honest source build.)
#   2. Downloads the mem20 source tarball from GitHub into
#      ~/.local/share/kilnz/src (override: KILNZ_PREFIX, KILNZ_REF).
#   3. Builds the native engine (make -C mem20kilnz/engine).
#   4. Creates a venv and installs the mem20kilnz Python package.
#   5. Links `kiln` into ~/.local/bin and runs `kiln doctor`.
#
# Re-running upgrades/repairs in place. Uninstall instructions are
# printed at the end.
set -eu

say() { printf '%s\n' "kilnz-install: $*"; }
die() { printf '%s\n' "kilnz-install: error: $*" >&2; exit 1; }

PREFIX="${KILNZ_PREFIX:-$HOME/.local/share/kilnz}"
REF="${KILNZ_REF:-main}"
SRC="$PREFIX/src"
REPO_TARBALL="https://codeload.github.com/bythewayz66-glitch/mem20/tar.gz/refs/heads/$REF"

say "detected $(uname -s) $(uname -m)"
case "$(uname -s)" in
  Linux) ;;
  *) die "source install is tested on Linux only today. Clone https://github.com/bythewayz66-glitch/mem20 and see mem20kilnz/docs/INSTALL.md. Nothing was installed." ;;
esac

missing=""
for tool in curl tar make; do
  command -v "$tool" >/dev/null 2>&1 || missing="$missing $tool"
done
CXX="${CXX:-g++}"
command -v "$CXX" >/dev/null 2>&1 || missing="$missing $CXX(C++17-compiler)"
PYTHON=""
for cand in python3.13 python3.12 python3.11 python3; do
  if command -v "$cand" >/dev/null 2>&1 && \
     "$cand" -c 'import sys; raise SystemExit(0 if sys.version_info >= (3, 11) else 1)'; then
    PYTHON="$cand"; break
  fi
done
[ -n "$PYTHON" ] || missing="$missing python>=3.11"
# libassimp + zlib headers/libs: probe the way the linker will.
if command -v "$CXX" >/dev/null 2>&1; then
  probe="$(mktemp -d)"
  if ! printf 'int main(){return 0;}\n' | "$CXX" -x c++ - -lassimp -lz -o "$probe/probe" 2>/dev/null; then
    missing="$missing libassimp-dev+zlib1g-dev"
  fi
  rm -rf "$probe"
fi
if [ -n "$missing" ]; then
  die "missing prerequisites:$missing
On Debian/Ubuntu: sudo apt-get install -y g++ make libassimp-dev zlib1g-dev python3 python3-venv curl tar
Nothing was installed."
fi
say "prerequisites ok: $PYTHON ($($PYTHON --version 2>&1)), $CXX, make, libassimp, zlib"

mkdir -p "$PREFIX"
TMPDL="$(mktemp -d)"
trap 'rm -rf "$TMPDL"' EXIT INT TERM
rm -rf "$SRC.new"
mkdir -p "$SRC.new"
if command -v git >/dev/null 2>&1; then
  # Sparse shallow clone: only mem20kilnz, not the whole mem20 repo.
  say "cloning mem20kilnz (sparse, ref $REF)..."
  git clone --quiet --depth 1 --branch "$REF" --filter=blob:none --sparse \
    https://github.com/bythewayz66-glitch/mem20.git "$SRC.new" \
    || die "git clone failed"
  git -C "$SRC.new" sparse-checkout set mem20kilnz || die "sparse-checkout failed"
else
  say "downloading source (mem20kilnz only): $REPO_TARBALL"
  curl -fsSL "$REPO_TARBALL" -o "$TMPDL/mem20.tar.gz" || die "download failed: $REPO_TARBALL"
  tar xzf "$TMPDL/mem20.tar.gz" -C "$SRC.new" --strip-components=1 \
    --wildcards '*/mem20kilnz/*' || die "tarball extraction failed"
fi
[ -f "$SRC.new/mem20kilnz/engine/Makefile" ] || die "tarball did not contain mem20kilnz/engine — refusing to continue"
rm -rf "$SRC.old"
[ -d "$SRC" ] && mv "$SRC" "$SRC.old"
mv "$SRC.new" "$SRC"
rm -rf "$SRC.old"
say "source at $SRC (ref $REF)"

say "building engine (this takes a few minutes)..."
JOBS="$(nproc 2>/dev/null || echo 2)"
if ! make -C "$SRC/mem20kilnz/engine" -j"$JOBS" >"$PREFIX/build.log" 2>&1; then
  tail -20 "$PREFIX/build.log" >&2
  die "engine build failed; full log: $PREFIX/build.log"
fi
[ -x "$SRC/mem20kilnz/engine/kiln" ] || die "build reported success but no engine binary at $SRC/mem20kilnz/engine/kiln"
say "engine built: $SRC/mem20kilnz/engine/kiln"

say "creating venv and installing the Python package..."
"$PYTHON" -m venv "$PREFIX/venv"
"$PREFIX/venv/bin/pip" install --quiet --upgrade pip
"$PREFIX/venv/bin/pip" install --quiet --force-reinstall "$SRC/mem20kilnz"

mkdir -p "$HOME/.local/bin"
cat > "$HOME/.local/bin/kiln" <<EOF
#!/bin/sh
# Kilnz launcher (installed by https://kilnz.mem20.com/install.sh)
KILNZ_BINARY="$SRC/mem20kilnz/engine/kiln" exec "$PREFIX/venv/bin/kiln" "\$@"
EOF
chmod +x "$HOME/.local/bin/kiln"
say "installed: $HOME/.local/bin/kiln"
case ":$PATH:" in
  *":$HOME/.local/bin:"*) ;;
  *) say "note: $HOME/.local/bin is not on your PATH — add it, or call $HOME/.local/bin/kiln directly" ;;
esac

say "running kiln doctor:"
if "$HOME/.local/bin/kiln" doctor; then
  say "doctor green. Try: kiln build \"a red cube\" --out outdir && kiln gate outdir/asset.glb"
  say "machine-readable docs: https://kilnz.mem20.com/features.json"
else
  die "kiln doctor is not green (output above). Report it exactly; do not work around a broken engine."
fi
say "uninstall: rm -rf $PREFIX $HOME/.local/bin/kiln"
