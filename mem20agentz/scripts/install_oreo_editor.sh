#!/usr/bin/env bash
# Install the OREO editor as a systemd service from a bare checkout.
# Usage: sudo mem20agentz/scripts/install_oreo_editor.sh [checkout_root]
# Creates /opt/oreo-editor (venv + built React bundle) and installs
# oreo-editor.service. Idempotent: safe to re-run to upgrade.
set -euo pipefail

ROOT="${1:-$(cd "$(dirname "$0")/../.." && pwd)}"
PREFIX="${OREO_EDITOR_PREFIX:-/opt/oreo-editor}"

echo "checkout: $ROOT"
echo "prefix:   $PREFIX"
test -d "$ROOT/mem20oreo" -a -d "$ROOT/mem20agentz" || {
  echo "error: $ROOT is not a mem20 checkout (mem20oreo/ + mem20agentz/ missing)" >&2
  exit 1
}

# Build the React editor first so the wheel carries the bundle.
cd "$ROOT/mem20agentz/web"
if npm ci --no-audit --no-fund; then
  echo "installed from lockfile (npm ci)"
else
  echo "warning: package-lock.json out of sync; falling back to npm install" >&2
  npm install --no-audit --no-fund
fi
npm run build
test -f "$ROOT/mem20agentz/mem20agentz/react_editor/index.html"

mkdir -p "$PREFIX"
python3 -m venv "$PREFIX/venv"
"$PREFIX/venv/bin/pip" install --upgrade pip
# Vendored OREO from this checkout, not the pinned external extra:
# the editor must run the code that was just built and tested.
"$PREFIX/venv/bin/pip" install "$ROOT/mem20oreo" "$ROOT/mem20agentz"

install -m 0644 "$ROOT/mem20agentz/deploy/oreo-editor.service" \
  /etc/systemd/system/oreo-editor.service
systemctl daemon-reload
systemctl enable --now oreo-editor.service
systemctl --no-pager --full status oreo-editor.service
curl -fsS "http://127.0.0.1:${OREO_EDITOR_PORT:-8765}/healthz"
echo
echo "OREO editor installed and healthy."
