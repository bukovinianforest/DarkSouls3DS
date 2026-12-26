#!/usr/bin/env bash
# Converter tests (pytest) + host engine tests (ASan/UBSan). Uses the converted Undead
# Asylum data for the extra real-map engine test when it exists.
set -euo pipefail
source "$(dirname "$0")/env.sh"
need cmake "Install CMake."
need g++ "Install a host C++ compiler."
[ -x "$PYTHON" ] || { echo "error: $PYTHON missing; run scripts/setup_tools.sh" >&2; exit 1; }

echo "== converter tests"
"$PYTHON" -m pytest "$ROOT/tests/converter" -q

echo "== gameplay data tests (validator; dataset checks need the game files)"
"$PYTHON" -m pytest "$ROOT/tests/gameplay_data" -q

echo "== engine tests (host, ASan/UBSan)"
FIX="$ROOT/build/fixture"
"$PYTHON" "$ROOT/tests/fixtures/make_fixture.py" "$FIX" >/dev/null
cmake -S "$ROOT/tests/engine" -B "$ROOT/build/host-tests" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$ROOT/build/host-tests" -j"$(nproc)" >/dev/null
REAL="$ROOT/assets/generated/${QUALITY:-low}/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00"
GAMEPLAY="$ROOT/assets/generated/gameplay/${QUALITY:-low}/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00"
# Isolated immutable bundles may live outside assets/generated.
REAL="${DS_TEST_ASYLUM_MAP:-$REAL}"
GAMEPLAY="${DS_TEST_ASYLUM_MAP:-$GAMEPLAY}"
if [ -f "$REAL/scene.dsm" ] && [ -f "$GAMEPLAY/collision.dsc" ]; then
    "$ROOT/build/host-tests/engine_tests" "$FIX" "$REAL" "$GAMEPLAY"
elif [ -f "$REAL/scene.dsm" ]; then
    "$ROOT/build/host-tests/engine_tests" "$FIX" "$REAL"
else
    "$ROOT/build/host-tests/engine_tests" "$FIX"
fi
"$ROOT/build/host-tests/collision_grid_drop_tests" "$FIX"


echo "== audio and I/O lifecycle (host DSP recorder, ASan/UBSan; not hardware audio)"
"$ROOT/build/host-tests/music_streamer_tests"
"$ROOT/build/host-tests/dialogue_voice_tests"
"$ROOT/build/host-tests/io_lifecycle_tests"
for mode in baseline reduced audio-only save; do
    "$ROOT/build/host-tests/io_lifecycle_tests" "$mode"
done
# the reader's queue pass with the main thread between its two loads (reads real blobs)
if [ -f "$REAL/scene.dsm" ]; then
    "$ROOT/build/host-tests/blob_queue_step_tests" "$REAL"
fi

echo "== runtime lifecycle and ownership (host, ASan/UBSan)"
cmake -S "$ROOT/tests/runtime" -B "$ROOT/build/runtime-tests" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$ROOT/build/runtime-tests" -j"$(nproc)" >/dev/null
"$ROOT/build/runtime-tests/runtime_lifecycle_tests"
"$ROOT/build/runtime-tests/map_manager_tests"
"$ROOT/build/runtime-tests/player_session_tests"
"$ROOT/build/runtime-tests/firelink_lift_machine_tests"
if [ -n "${DS_TEST_FIRELINK_MAP:-}" ]; then
    "$ROOT/build/runtime-tests/firelink_tests" "$DS_TEST_FIRELINK_MAP"
    "$ROOT/build/runtime-tests/firelink_spatial_tests" "$DS_TEST_FIRELINK_MAP"
    "$ROOT/build/runtime-tests/firelink_fall_tests" "$DS_TEST_FIRELINK_MAP"
    "$ROOT/build/runtime-tests/firelink_locomotion_tests" "$DS_TEST_FIRELINK_MAP"
    "$ROOT/build/runtime-tests/firelink_camera_tests" "$DS_TEST_FIRELINK_MAP"
else
    "$ROOT/build/runtime-tests/firelink_tests"
fi
"$PYTHON" -m pytest "$ROOT/tests/runtime" -q

echo "== treasure shine presentation (host, ASan/UBSan; every enemy drop lot needs a source rarity)"
cmake -S "$ROOT/tests/effects" -B "$ROOT/build/effects-tests" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$ROOT/build/effects-tests" -j"$(nproc)" --target treasure_state_tests >/dev/null
"$ROOT/build/effects-tests/treasure_state_tests" "$ROOT/build/effects-tests/treasure_state.sav"

echo "== PicaScale and the screen resolve (host, ASan/UBSan; mock citro3d, TEV reference model)"
cmake -S "$ROOT/tests/render_style" -B "$ROOT/build/render-style-tests" -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$ROOT/build/render-style-tests" -j"$(nproc)" --target picascale_tests screen_dither_call_tests >/dev/null
"$ROOT/build/render-style-tests/picascale_tests"
"$ROOT/build/render-style-tests/screen_dither_call_tests"
