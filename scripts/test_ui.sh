#!/usr/bin/env bash
# Host checks of the dual-screen UI (src/ui) under ASan/UBSan; no SDK, game files or emulator needed
# (DS_UI_SKIN=<ui_original.dsu>, or assets/generated/ui/ui_original.dsu when present, adds the real skin).
#   ./scripts/test_ui.sh [--bench]    --bench also prints the UI's CPU cost on this PC (ui_bench)
set -euo pipefail
source "$(dirname "$0")/env.sh"
BENCH=0
for arg in "$@"; do
    case "$arg" in
        --bench) BENCH=1 ;;
        *) echo "usage: $0 [--bench]" >&2; exit 2 ;;
    esac
done
BUILD_DIR="${UI_TEST_BUILD_DIR:-$ROOT/build/ui-tests}"
cmake -S "$ROOT/tests/ui" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$BUILD_DIR" -j"$(nproc)"
"$BUILD_DIR/ui_tests"
# The original-UI skin: synthetic files always; the real one when it was built (never bundled).
SKIN="${DS_UI_SKIN:-$ROOT/assets/generated/ui/ui_original.dsu}"
[ -f "$SKIN" ] || SKIN=""
(cd "$BUILD_DIR" && DS_UI_SKIN="$SKIN" ./ui_skin_tests)
[ "$BENCH" = 1 ] && "$BUILD_DIR/ui_bench"
exit 0
