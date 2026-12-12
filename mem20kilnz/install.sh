#!/bin/sh
# Kilnz installer — one command, download and install, working Kilnz.
#
#   curl -fsSL https://kilnz.mem20.com/install.sh | sh
#
# NOTE (Dec 11, 2026): kilnz.mem20.com is proposed, not live, and the
# mem20kilnz package is not yet on PyPI. Both go live only on the
# maintainer's explicit go-ahead (docs/INSTALL.md, publish-day checklist).
# Until then this script is tested locally against a wheel file/URL; the
# code path is identical.
#
# What it does, in order, printing every step:
#   1. Detects OS/arch and a Python >= 3.11.
#   2. Installs the mem20kilnz wheel — the same prebuilt platform wheel
#      `pipx install mem20kilnz` installs — preferring pipx, then uv,
#      then a dedicated venv under ~/.local/share/kilnz.
#   3. Verifies the download's SHA-256 when a checksum is available
#      (KILNZ_SHA256, or SHA256SUMS beside a wheel URL).
#   4. Runs `kiln doctor` and reports its verdict.
#   5. Prints exact uninstall instructions.
#
# It never uses sudo. Re-running upgrades/repairs in place.
#
# Environment:
#   KILNZ_VERSION    pin a version (default: latest)
#   KILNZ_WHEEL_URL  install this wheel URL/file instead of PyPI
#                    (file:// works; used by the local installer test)
#   KILNZ_SHA256     expected SHA-256 of the wheel (hex); verified
#   KILNZ_PREFIX     venv fallback prefix (default ~/.local/share/kilnz)
set -eu

say() { printf '%s\n' "kilnz-install: $*"; }
die() { printf '%s\n' "kilnz-install: error: $*" >&2; exit 1; }

OS="$(uname -s)"
ARCH="$(uname -m)"
say "detected $OS $ARCH"
case "$OS" in
  Linux) ;;
  *) die "only Linux x86_64 wheels exist today (macOS/Windows are planned, in that order — docs/INSTALL.md). From source: clone the repo and run 'kiln build-engine'. Nothing was installed." ;;
esac
case "$ARCH" in
  x86_64|amd64) ;;
  *) die "only x86_64 wheels exist today (aarch64 is planned — docs/INSTALL.md). Nothing was installed." ;;
esac

PYTHON=""
for cand in python3.13 python3.12 python3.11 python3; do
  if command -v "$cand" >/dev/null 2>&1; then
    if "$cand" -c 'import sys; raise SystemExit(0 if sys.version_info >= (3, 11) else 1)'; then
      PYTHON="$cand"
      break
    fi
  fi
done
[ -n "$PYTHON" ] || die "Python >= 3.11 not found on PATH. Install Python 3.11+ first; nothing was installed."
say "using $PYTHON ($("$PYTHON" --version 2>&1))"

VERSION="${KILNZ_VERSION:-}"
WHEEL_URL="${KILNZ_WHEEL_URL:-}"
SHA256="${KILNZ_SHA256:-}"
PREFIX="${KILNZ_PREFIX:-$HOME/.local/share/kilnz}"

# Resolve what to install and verify its checksum before installing.
TARGET=""
TMPDIR_DL=""
cleanup() { [ -n "$TMPDIR_DL" ] && rm -rf "$TMPDIR_DL"; }
trap cleanup EXIT INT TERM

if [ -n "$WHEEL_URL" ]; then
  TMPDIR_DL="$(mktemp -d)"
  WHEEL_FILE="$TMPDIR_DL/$(basename "$WHEEL_URL")"
  say "downloading wheel: $WHEEL_URL"
  case "$WHEEL_URL" in
    file://*) cp "${WHEEL_URL#file://}" "$WHEEL_FILE" ;;
    *) curl -fsSL "$WHEEL_URL" -o "$WHEEL_FILE" || die "download failed: $WHEEL_URL" ;;
  esac
  if [ -z "$SHA256" ]; then
    # Try SHA256SUMS beside the wheel (same directory, http(s) or file).
    SUMS_URL="$(dirname "$WHEEL_URL")/SHA256SUMS"
    SUMS_FILE="$TMPDIR_DL/SHA256SUMS"
    case "$SUMS_URL" in
      file://*) cp "${SUMS_URL#file://}" "$SUMS_FILE" 2>/dev/null || true ;;
      *) curl -fsSL "$SUMS_URL" -o "$SUMS_FILE" 2>/dev/null || true ;;
    esac
    if [ -f "$SUMS_FILE" ]; then
      SHA256="$(awk -v f="$(basename "$WHEEL_URL")" '$2 == f {print $1}' "$SUMS_FILE")"
    fi
  fi
  if [ -n "$SHA256" ]; then
    ACTUAL="$(sha256sum "$WHEEL_FILE" | awk '{print $1}')"
    if [ "$ACTUAL" != "$SHA256" ]; then
      die "checksum mismatch for $(basename "$WHEEL_URL"): expected $SHA256, got $ACTUAL. Nothing was installed."
    fi
    say "checksum verified: $ACTUAL"
  else
    say "warning: no checksum available for this wheel; installing unverified"
  fi
  TARGET="$WHEEL_FILE"
else
  TARGET="mem20kilnz"
  [ -n "$VERSION" ] && TARGET="mem20kilnz==$VERSION"
  say "installing $TARGET from PyPI (pip verifies package hashes from the index)"
fi

KILN_BIN=""
if command -v pipx >/dev/null 2>&1; then
  say "installing with pipx"
  pipx install --force "$TARGET"
  KILN_BIN="$(command -v kiln || true)"
  UNINSTALL="pipx uninstall mem20kilnz"
elif command -v uv >/dev/null 2>&1; then
  say "installing with uv tool"
  uv tool install --force "$TARGET"
  KILN_BIN="$(command -v kiln || true)"
  UNINSTALL="uv tool uninstall mem20kilnz"
else
  say "no pipx or uv found; using a dedicated venv at $PREFIX"
  "$PYTHON" -m venv "$PREFIX/venv"
  "$PREFIX/venv/bin/pip" install --quiet --upgrade pip
  "$PREFIX/venv/bin/pip" install --force-reinstall "$TARGET"
  mkdir -p "$HOME/.local/bin"
  ln -sf "$PREFIX/venv/bin/kiln" "$HOME/.local/bin/kiln"
  ln -sf "$PREFIX/venv/bin/mem20kilnz" "$HOME/.local/bin/mem20kilnz"
  KILN_BIN="$HOME/.local/bin/kiln"
  UNINSTALL="rm -rf $PREFIX $HOME/.local/bin/kiln $HOME/.local/bin/mem20kilnz"
  case ":$PATH:" in
    *":$HOME/.local/bin:"*) ;;
    *) say "note: $HOME/.local/bin is not on your PATH — add it, or call $KILN_BIN directly" ;;
  esac
fi

[ -n "$KILN_BIN" ] && [ -x "$KILN_BIN" ] || die "install finished but no kiln executable was found"
say "installed: $KILN_BIN"
say "running kiln doctor:"
if "$KILN_BIN" doctor; then
  say "doctor green. Try: kiln build \"a red cube\""
else
  die "kiln doctor is not green (output above). Report it exactly; do not work around a broken engine."
fi
say "uninstall: $UNINSTALL"
