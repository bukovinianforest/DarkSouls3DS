#!/usr/bin/env bash
# Host checks of the source lighting (src/lighting, the renderer's fog curve) under ASan/UBSan, plus the
# converter's lighting tests. No SDK or emulator needed; the real-map checks use the converted map when
# it has a lighting.dsl (or LIGHTING_DSL / LIGHTING_COLLISION point at one).
#   ./scripts/test_lighting.sh [--bench]    --bench also prints the module's CPU cost on this PC
set -euo pipefail
source "$(dirname "$0")/env.sh"
BENCH=0
for arg in "$@"; do
    case "$arg" in
        --bench) BENCH=1 ;;
        *) echo "usage: $0 [--bench]" >&2; exit 2 ;;
    esac
done
MAP="$ROOT/assets/generated/gameplay/${QUALITY:-low}/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00"
DSL="${LIGHTING_DSL:-$MAP/lighting.dsl}"
COLL="${LIGHTING_COLLISION:-$MAP/collision.dsc}"
REAL=()
if [ -f "$DSL" ] && [ -f "$COLL" ]; then REAL=("$DSL" "$COLL"); fi

if [ -x "$PYTHON" ]; then
    echo "== lighting converter tests"
    "$PYTHON" -m pytest "$ROOT/tests/converter/test_lighting_converter.py" -q
fi
echo "== lighting tests (host, ASan/UBSan)"
BUILD_DIR="${LIGHTING_TEST_BUILD_DIR:-$ROOT/build/lighting-tests}"
cmake -S "$ROOT/tests/lighting" -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$BUILD_DIR" -j"$(nproc)"
(cd "$BUILD_DIR" && ./lighting_tests "${REAL[@]}")
if [ "$BENCH" = 1 ]; then
    echo "== lighting bench (this PC, not the 3DS)"
    "$BUILD_DIR/lighting_bench" "${REAL[@]}"
fi
exit 0
