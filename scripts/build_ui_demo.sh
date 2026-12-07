#!/usr/bin/env bash
# Build the standalone dual-screen UI demo (DualScreenUIDemo: mock data, no map or boss assets) into
# build/3ds-ui-demo, separate from the game's build/3ds.
#   ./scripts/build_ui_demo.sh [--debug] [--clean] [--cia [--config FILE]]
# --cia also packages build/3ds-ui-demo/DualScreenUIDemo.cia as its own test title (UniqueId 0xD53DA,
# product code CTR-P-53DA, title DualScreenUIDemo) so it never replaces the game (0xD53D1) or a
# hardware-test title. --config bundles FILE as romfs:/config.ini (sdmc:/3ds/DualScreenUIDemo/config.ini
# wins); without it the CIA carries autoplay=0.
set -euo pipefail
source "$(dirname "$0")/env.sh"

BUILD_TYPE=Release
CLEAN=0
CIA=0
CONFIG=""
while [ $# -gt 0 ]; do
    case "$1" in
        --debug) BUILD_TYPE=Debug; shift ;;
        --clean) CLEAN=1; shift ;;
        --cia) CIA=1; shift ;;
        --config) CONFIG="$2"; shift 2 ;;
        *) echo "usage: $0 [--debug] [--clean] [--cia [--config FILE]]" >&2; exit 2 ;;
    esac
done

check_devkitpro
need cmake "Install CMake >= 3.13."
need make "Install GNU make."
[ -e "$DEVKITPRO/libctru/lib/libcitro2d.a" ] || { echo "error: missing devkitPro component: libcitro2d (package citro2d)" >&2; exit 1; }

BUILD_DIR="$ROOT/build/3ds-ui-demo"
[ "$CLEAN" = 1 ] && rm -rf "$BUILD_DIR"
cmake -S "$ROOT" -B "$BUILD_DIR" -DCMAKE_TOOLCHAIN_FILE="$DEVKITPRO/cmake/3DS.cmake" \
      -DCMAKE_BUILD_TYPE="$BUILD_TYPE" -DDS_UI_DEMO=ON -G "Unix Makefiles" >/dev/null
cmake --build "$BUILD_DIR" -j"$(nproc)" --target DualScreenUIDemo_3dsx
echo "built: $BUILD_DIR/DualScreenUIDemo.3dsx ($(stat -c %s "$BUILD_DIR/DualScreenUIDemo.3dsx") bytes, $BUILD_TYPE)"
[ "$CIA" = 1 ] || exit 0

MAKEROM="${MAKEROM:-$(command -v makerom || true)}"
if [ -z "$MAKEROM" ]; then
    for c in "$DEVKITPRO/tools/bin/makerom" "$DEVKITPRO/../../usr/local/bin/makerom"; do
        [ -x "$c" ] && MAKEROM="$c" && break
    done
fi
[ -n "$MAKEROM" ] || { echo "error: makerom not found; set MAKEROM=/path/to/makerom" >&2; exit 1; }

UNIQUE_ID=0xD53DA
PRODUCT_CODE=CTR-P-53DA
ROMFS="$BUILD_DIR/cia-romfs"
RSF="$BUILD_DIR/cia-app.rsf"
rm -rf "$ROMFS"
mkdir -p "$ROMFS"
if [ -n "$CONFIG" ]; then
    cp "$CONFIG" "$ROMFS/config.ini"
else
    printf '# DualScreenUIDemo defaults (sdmc:/3ds/DualScreenUIDemo/config.ini overrides them)\nautoplay=0\n' > "$ROMFS/config.ini"
fi
sed -e "s/^\(  Title *: *\)[A-Za-z0-9_]*/\1DualScreenUIDemo/" \
    -e "s/^\(  UniqueId *: *\)0x[0-9A-Fa-f]*/\1$UNIQUE_ID/" \
    -e "s/^\(  ProductCode *: *\)CTR-P-[0-9A-Za-z]*/\1$PRODUCT_CODE/" \
    "$ROOT/packaging/app.rsf" > "$RSF"
grep -q "^  UniqueId *: *$UNIQUE_ID" "$RSF" || { echo "error: UniqueId not set in $RSF" >&2; exit 1; }
grep -q "^  ProductCode *: *$PRODUCT_CODE" "$RSF" || { echo "error: ProductCode not set in $RSF" >&2; exit 1; }
grep -q "^  Title *: *DualScreenUIDemo" "$RSF" || { echo "error: Title not set in $RSF" >&2; exit 1; }
if grep -q "^  UniqueId *: *0xD53D1" "$RSF"; then
    echo "error: refusing to package the demo as the production title" >&2
    exit 1
fi

OUTPUT="$BUILD_DIR/DualScreenUIDemo.cia"
"$MAKEROM" -f cia -target t -exefslogo -o "$OUTPUT" -elf "$BUILD_DIR/DualScreenUIDemo.elf" -rsf "$RSF" \
    -icon "$BUILD_DIR/DualScreenUIDemo.smdh" -DAPP_ROMFS="$ROMFS"
echo "built: $OUTPUT ($(stat -c %s "$OUTPUT") bytes) title 00040000$(printf '%06X' $((UNIQUE_ID)))00 product code $PRODUCT_CODE"
