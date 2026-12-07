#!/usr/bin/env bash
# Convert one map from an installed Dark Souls Remastered.
#   ./scripts/convert_assets.sh "/path/to/DarkSoulsRemastered" [quality] [map] [extra convert.py args]
# quality: ultra_low | low (default) | balanced | high; map: undead_asylum (default) or m18_01_00_00
set -euo pipefail
source "$(dirname "$0")/env.sh"

GAME_DIR="${1:?usage: $0 <game dir> [quality] [map]}"
QUALITY="${2:-low}"
MAP="${3:-undead_asylum}"
shift $(( $# < 3 ? $# : 3 ))

if [ ! -x "$PYTHON" ]; then
    echo "error: converter environment missing ($PYTHON). Run scripts/setup_tools.sh first." >&2
    exit 1
fi
if [ -z "${DEVKITPRO:-}" ] || [ ! -x "$DEVKITPRO/tools/bin/tex3ds" ]; then
    echo "error: tex3ds (devkitPro 3ds-tools) is required for texture conversion; see scripts/env.sh" >&2
    exit 1
fi
exec "$PYTHON" "$ROOT/tools/asset_converter/convert.py" --game-dir "$GAME_DIR" --map "$MAP" \
    --target old3ds --quality "$QUALITY" "$@"
