#!/usr/bin/env sh
# DarkSouls3DS build (Linux, WSL2, macOS untested). Thin launcher: the pipeline is tools/build_system.
#   ./build.sh "/path/to/DARK SOULS REMASTERED" [options]      ./build.sh --help
# Uses uv when available (it provides Python 3.13), otherwise python3 >= 3.10.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ORCHESTRATOR="$ROOT/tools/build_system"

if [ -n "${DS3DS_PYTHON:-}" ]; then
    exec "$DS3DS_PYTHON" "$ORCHESTRATOR" "$@"
fi
UV=$(command -v uv 2>/dev/null || true)
[ -z "$UV" ] && [ -x "$HOME/.local/bin/uv" ] && UV="$HOME/.local/bin/uv"
[ -z "$UV" ] && [ -x "$HOME/.cargo/bin/uv" ] && UV="$HOME/.cargo/bin/uv"
if [ -n "$UV" ]; then
    exec "$UV" run --no-project --python 3.13 -- python "$ORCHESTRATOR" "$@"
fi
for candidate in python3.13 python3 python; do
    if command -v "$candidate" >/dev/null 2>&1 &&
       "$candidate" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 10) else 1)' 2>/dev/null; then
        exec "$candidate" "$ORCHESTRATOR" "$@"
    fi
done
echo "error: neither uv nor Python 3.10+ was found." >&2
echo "       Install uv: curl -LsSf https://astral.sh/uv/install.sh | sh   (see docs/BUILD_LINUX.md)" >&2
exit 2
