#!/usr/bin/env bash
# Host gameplay checks; no SDK, game files or emulator required for the synthetic scenarios.
set -euo pipefail
source "$(dirname "$0")/env.sh"
cmake -S "$ROOT/tests/gameplay" -B "$ROOT/build/gameplay-tests" -DCMAKE_BUILD_TYPE=Debug
cmake --build "$ROOT/build/gameplay-tests" -j"$(nproc)"
# the gameplay set (scripts/convert_gameplay_assets.sh: c0000, object collision) adds the real ladders
"$ROOT/build/gameplay-tests/gameplay_tests" "$ROOT/assets/generated/low/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00" \
    "$ROOT/assets/generated/gameplay/low/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00"
