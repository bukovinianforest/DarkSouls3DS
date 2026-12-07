#!/usr/bin/env bash
# Build the Old 3DS executable (.3dsx + .elf + .smdh) into build/3ds and copy it to dist/.
#   ./scripts/build.sh [--debug] [--clean]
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

BUILD_DIR="$ROOT/build/3ds"
[ "$CLEAN" = 1 ] && rm -rf "$BUILD_DIR"
cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake" \
      -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -G "Unix Makefiles" >/dev/null
cmake --build "$BUILD_DIR" -j"$(nproc)"

mkdir -p "$ROOT/dist"
cp "$BUILD_DIR/DarkSouls3DS.3dsx" "$BUILD_DIR/DarkSouls3DS.elf" "$BUILD_DIR/DarkSouls3DS.smdh" "$ROOT/dist/"
echo "built: $ROOT/dist/DarkSouls3DS.3dsx ($(stat -c %s "$ROOT/dist/DarkSouls3DS.3dsx") bytes, $BUILD_TYPE)"
