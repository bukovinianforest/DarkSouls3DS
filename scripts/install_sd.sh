#!/usr/bin/env bash
# Copy converted map data (and optionally the .3dsx) to an SD card root or an emulator sdmc folder.
#   ./scripts/install_sd.sh /media/$USER/SDCARD [quality]
#   ./scripts/install_sd.sh ~/.local/share/azahar-emu/sdmc low
set -euo pipefail
source "$(dirname "$0")/env.sh"
DEST="${1:?usage: $0 <sd-root> [quality]}"
QUALITY="${2:-low}"
SRC="$ROOT/assets/generated/$QUALITY/sdmc/3ds/DarkSouls3DS"
if [ ! -f "$SRC/maps/m18_01_00_00/scene.dsm" ] && [ -z "$(ls "$SRC/maps" 2>/dev/null)" ]; then
    echo "error: no converted maps in $SRC (run scripts/convert_assets.sh first)" >&2
    exit 1
fi
mkdir -p "$DEST/3ds/DarkSouls3DS"
rm -rf "$DEST/3ds/DarkSouls3DS/maps"
cp -r "$SRC/maps" "$DEST/3ds/DarkSouls3DS/"
if [ -f "$ROOT/dist/DarkSouls3DS.3dsx" ]; then
    cp "$ROOT/dist/DarkSouls3DS.3dsx" "$DEST/3ds/DarkSouls3DS/"
fi
echo "installed $QUALITY data to $DEST/3ds/DarkSouls3DS"
