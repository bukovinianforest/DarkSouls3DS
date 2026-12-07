#!/usr/bin/env bash
# Create the converter's Python environment (Python 3.13 is required by Soulstruct 2.6).
# Uses uv (https://docs.astral.sh/uv/) when available, otherwise python3.13 -m venv + pip.
set -euo pipefail
source "$(dirname "$0")/env.sh"

VENV="$ROOT/tools/.venv"
REQ="$ROOT/tools/requirements.txt"
if command -v uv >/dev/null 2>&1 || [ -x "$HOME/.local/bin/uv" ]; then
    UV="$(command -v uv || echo "$HOME/.local/bin/uv")"
    "$UV" venv "$VENV" --python 3.13
    "$UV" pip install --python "$VENV/bin/python" -r "$REQ"
elif command -v python3.13 >/dev/null 2>&1; then
    python3.13 -m venv "$VENV"
    "$VENV/bin/pip" install -r "$REQ"
else
    echo "error: need uv or python3.13 (Soulstruct 2.6 requires Python >= 3.13)." >&2
    echo "       Install uv: python3 -m pip install --user uv" >&2
    exit 1
fi
"$VENV/bin/python" -c "import soulstruct, soulstruct.havok, meshoptimizer, texture2ddecoder, soundfile; print('converter environment ready')"
