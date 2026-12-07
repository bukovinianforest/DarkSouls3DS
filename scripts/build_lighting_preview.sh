#!/usr/bin/env bash
# Build the source-lighting preview (LightingPreview.3dsx, src/lighting/preview) into
# build/3ds-lighting-preview. A separate build directory: the game's build/3ds and dist/ are not touched.
#   ./scripts/build_lighting_preview.sh [--debug] [--clean]
# Data on the SD card (a copy of one conversion's map directory, never the game's own):
#   sdmc:/3ds/LightingPreview/m18_01_00_00/   scene.dsm, textures/, collision.dsc, lighting.dsl,
#                                             chars/c0000/, chars/c2500/, chars/c2232/
# lighting.dsl: python -m dsconv.lighting_converter --game-dir ... --out <that directory>
# Optional sdmc:/3ds/LightingPreview/config.ini: tour=1, settle=, measure=, hold=, draw_distance=, map_dir=, log_dir=.
set -euo pipefail
source "$(dirname "$0")/env.sh"

BUILD_TYPE=Release
CLEAN=0
for arg in "$@"; do
    case "$arg" in
        --debug) BUILD_TYPE=Debug ;;
        --clean) CLEAN=1 ;;
        *) echo "usage: $0 [--debug] [--clean]" >&2; exit 2 ;;
    esac
done

check_devkitpro
need cmake "Install CMake >= 3.13."
need make "Install GNU make."

BUILD_DIR="$ROOT/build/3ds-lighting-preview"
[ "$CLEAN" = 1 ] && rm -rf "$BUILD_DIR"
cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake" \
      -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DDS_LIGHTING_PREVIEW=ON -G "Unix Makefiles" >/dev/null
cmake --build "$BUILD_DIR" --target LightingPreview_3dsx -j"$(nproc)"
echo "built: $BUILD_DIR/LightingPreview.3dsx ($(stat -c %s "$BUILD_DIR/LightingPreview.3dsx") bytes, $BUILD_TYPE)"
