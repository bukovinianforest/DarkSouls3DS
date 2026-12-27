#!/usr/bin/env bash
# Package the built ELF as an installable CIA. By default no game data goes inside: maps stay on the SD card.
#   ./scripts/build_cia.sh [--config FILE] [--output dist/DarkSouls3DS.cia] [--work-dir DIR]
#                          [--unique-id 0xD53D2 --product-code CTR-P-53D2]
#                          [--banner FILE.bnr] [--expect-icon ICON.png] [--romfs-data DIR]
# --romfs-data puts the contents of DIR, a converted data folder, into romfs:/DarkSouls3ds; the bundled config
# needs data_root=romfs:/DarkSouls3ds to read it. That title ignores the shared SD config.ini. Such a CIA holds the game's data: never share it.
# --config bundles FILE as romfs:/config.ini. Full D500 accepts only its title-specific SD override;
# other titles retain the shared SD config precedence (see ui/title_startup.h).
# --unique-id and --product-code build a separate test title; they are set
# separately and must be given together. The console test agent only installs titles whose product
# code is CTR-P-<low 16 bits of the UniqueId>; a pair that breaks that rule is built with a warning.
# Without them: packaging/app.rsf as is (the production title, UniqueId 0xD53D1, CTR-P-53D1).
# --banner adds a HOME Menu banner (scripts/make_home_banner.py); without it the CIA has none.
# --expect-icon refuses a CIA whose SMDH icon is not the one smdhtool makes from that PNG (the build
# falls back to libctru's default icon when DS_APP_ICON is not set). After makerom, the CIA's ExeFS
# icon and banner are always checked against the files given (scripts/check_cia_artwork.py).
set -euo pipefail
source "$(dirname "$0")/env.sh"

CONFIG=""
OUTPUT="$ROOT/dist/DarkSouls3DS.cia"
UNIQUE_ID=""
PRODUCT_CODE=""
WORK_DIR=""
BUILD_DIR="$ROOT/build/3ds"
CUSTOM_BUILD_DIR=0
BANNER=""
EXPECT_ICON=""
ROMFS_DATA=""
while [ $# -gt 0 ]; do
    case "$1" in
        --config) CONFIG="$2"; shift 2 ;;
        --output) OUTPUT="$2"; shift 2 ;;
        --unique-id) UNIQUE_ID="$2"; shift 2 ;;
        --product-code) PRODUCT_CODE="$2"; shift 2 ;;
        --work-dir) WORK_DIR="$2"; shift 2 ;;
        --build-dir) BUILD_DIR="$2"; CUSTOM_BUILD_DIR=1; shift 2 ;;
        --banner) BANNER="$2"; shift 2 ;;
        --expect-icon) EXPECT_ICON="$2"; shift 2 ;;
        --romfs-data) ROMFS_DATA="$2"; shift 2 ;;
        *) echo "usage: $0 [--config FILE] [--output PATH] [--work-dir DIR] [--build-dir DIR] [--unique-id ID --product-code CTR-P-XXXX] [--banner FILE] [--expect-icon PNG] [--romfs-data DIR]" >&2; exit 2 ;;
    esac
done

check_devkitpro
MAKEROM="${MAKEROM:-$(command -v makerom || true)}"
if [ -z "$MAKEROM" ]; then
    for c in "$DEVKITPRO/tools/bin/makerom" "$DEVKITPRO/../../usr/local/bin/makerom"; do
        [ -x "$c" ] && MAKEROM="$c" && break
    done
fi
if [ -z "$MAKEROM" ]; then
    echo "error: makerom not found (https://github.com/3DSGuy/Project_CTR); set MAKEROM=/path/to/makerom" >&2
    exit 1
fi

ELF="$BUILD_DIR/DarkSouls3DS.elf"
SMDH="$BUILD_DIR/DarkSouls3DS.smdh"
if [ ! -f "$ELF" ] || [ ! -f "$SMDH" ]; then
    if [ "$CUSTOM_BUILD_DIR" = 1 ]; then
        echo "error: isolated build directory must contain DarkSouls3DS.elf and DarkSouls3DS.smdh: $BUILD_DIR" >&2
        exit 1
    fi
    "$ROOT/scripts/build.sh"
fi

if [ -n "$WORK_DIR" ]; then
    mkdir -p "$WORK_DIR"
    ROMFS="$WORK_DIR/cia-romfs"
    if [ -e "$ROMFS" ]; then
        echo "error: isolated CIA work directory already contains cia-romfs: $ROMFS" >&2
        exit 1
    fi
else
    ROMFS="$ROOT/build/cia-romfs"
    rm -rf "$ROMFS"
fi
mkdir -p "$ROMFS"
if [ -n "$CONFIG" ]; then
    cp "$CONFIG" "$ROMFS/config.ini"
else
    echo "# no bundled configuration" > "$ROMFS/README.txt"
fi
if [ -n "$ROMFS_DATA" ]; then
    [ -d "$ROMFS_DATA/maps" ] || { echo "error: not a converted data folder: $ROMFS_DATA" >&2; exit 1; }
    grep -q '^data_root=romfs:/DarkSouls3ds *$' "$ROMFS/config.ini" 2>/dev/null \
        || { echo "error: --romfs-data needs a --config with data_root=romfs:/DarkSouls3ds" >&2; exit 1; }
    cp -rl "$ROMFS_DATA" "$ROMFS/DarkSouls3ds" 2>/dev/null \
        || { mkdir -p "$ROMFS/DarkSouls3ds"; cp -r "$ROMFS_DATA/." "$ROMFS/DarkSouls3ds/"; }
fi

RSF="$ROOT/packaging/app.rsf"
if [ -n "$UNIQUE_ID$PRODUCT_CODE" ]; then
    if [ -z "$UNIQUE_ID" ] || [ -z "$PRODUCT_CODE" ]; then
        echo "error: --unique-id and --product-code go together" >&2
        exit 2
    fi
    ID=$((UNIQUE_ID))
    if [ "$ID" -le 0 ] || [ "$ID" -gt $((0xFFFFF)) ]; then
        echo "error: --unique-id must be 0x1-0xFFFFF" >&2
        exit 2
    fi
    if ! [[ "$PRODUCT_CODE" =~ ^CTR-P-[0-9A-Z]{4}$ ]]; then
        echo "error: --product-code must look like CTR-P-XXXX" >&2
        exit 2
    fi
    if [ "$PRODUCT_CODE" != "CTR-P-$(printf '%04X' $((ID & 0xFFFF)))" ]; then
        echo "warning: $PRODUCT_CODE is not CTR-P-<low 16 bits of the UniqueId>; the console test agent will refuse it" >&2
    fi
    RSF="$ROOT/build/cia-app.rsf"
    [ -z "$WORK_DIR" ] || RSF="$WORK_DIR/cia-app.rsf"
    sed -e "s/^\(  UniqueId *: *\)0x[0-9A-Fa-f]*/\1$(printf '0x%05X' "$ID")/" \
        -e "s/^\(  ProductCode *: *\)CTR-P-[0-9A-Za-z]*/\1$PRODUCT_CODE/" \
        "$ROOT/packaging/app.rsf" > "$RSF"
    grep -q "^  UniqueId *: *$(printf '0x%05X' "$ID")" "$RSF" || { echo "error: UniqueId not set in $RSF" >&2; exit 1; }
    grep -q "^  ProductCode *: *$PRODUCT_CODE" "$RSF" || { echo "error: ProductCode not set in $RSF" >&2; exit 1; }
fi
UID_HEX=$(sed -n 's/^  UniqueId *: *0x\([0-9A-Fa-f]*\).*/\1/p' "$RSF")

CHECK_ARGS=(--smdh "$SMDH")
if [ -n "$EXPECT_ICON" ]; then
    REF_SMDH="$ROOT/build/cia-expected-icon.smdh"
    [ -z "$WORK_DIR" ] || REF_SMDH="$WORK_DIR/expected-icon.smdh"
    "$DEVKITPRO/tools/bin/smdhtool" --create "icon" "icon" "icon" "$EXPECT_ICON" "$REF_SMDH" >/dev/null
    CHECK_ARGS+=(--icon-smdh "$REF_SMDH")
fi
BANNER_ARGS=()
if [ -n "$BANNER" ]; then
    [ -f "$BANNER" ] || { echo "error: banner not found: $BANNER" >&2; exit 1; }
    BANNER_ARGS=(-banner "$BANNER")
    CHECK_ARGS+=(--banner "$BANNER")
fi

mkdir -p "$(dirname "$OUTPUT")"
"$MAKEROM" -f cia -target t -exefslogo -o "$OUTPUT" -elf "$ELF" -rsf "$RSF" \
    -icon "$SMDH" "${BANNER_ARGS[@]}" -DAPP_ROMFS="$ROMFS"
if ! python3 "$ROOT/scripts/check_cia_artwork.py" "$OUTPUT" "${CHECK_ARGS[@]}" > "$OUTPUT.artwork.json"; then
    cat "$OUTPUT.artwork.json" >&2
    echo "error: HOME Menu artwork check failed; $OUTPUT is not usable" >&2
    rm -f "$OUTPUT"
    exit 1
fi
echo "built: $OUTPUT ($(stat -c %s "$OUTPUT") bytes) title $(printf '00040000%06X00' $((0x$UID_HEX))) product code $(sed -n 's/^  ProductCode *: *\(CTR-P-[0-9A-Fa-f]*\).*/\1/p' "$RSF")"
