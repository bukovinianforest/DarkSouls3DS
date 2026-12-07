#!/usr/bin/env bash
# Convert the local DSR Oscar TalkParam/Event_text references into one runtime ODLG companion.
# Usage: scripts/convert_oscar_dialogue.sh /path/to/DarkSoulsRemastered /path/to/oscar.odlg
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd -P)"
source "$ROOT/scripts/env.sh"
if [ "$#" -ne 2 ]; then
    echo "usage: $0 /path/to/DarkSoulsRemastered /path/to/new/oscar.odlg" >&2
    exit 2
fi
GAME_DIR="$(cd "$1" && pwd -P)"
OUT_DIR="$(dirname "$2")"
mkdir -p "$OUT_DIR"
OUT_DIR="$(cd "$OUT_DIR" && pwd -P)"
OUT="$OUT_DIR/$(basename "$2")"
if [ -e "$OUT" ]; then
    echo "error: refusing to overwrite existing dialogue asset: $OUT" >&2
    exit 1
fi
(
    cd "$ROOT/tools/asset_converter"
    "$PYTHON" -m dsconv.gameplay.oscar_dialogue \
        --game-dir "$GAME_DIR" \
        --dataset "$ROOT/data/gameplay/asylum/oscar.json" \
        --out "$OUT"
)
