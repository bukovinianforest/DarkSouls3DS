#!/usr/bin/env bash
# Existing converter, with the Hollow locomotion/evade clips required by gameplay, object collision
# (doors, gates, props), the doors as animated objects (objs/<model>/, opened in game with A) and the
# player model: c0000 in the Knight armor (chars/c0000/), and the sounds their animations play (sounds.dsb).
# The Asylum Demon is included with its source clips and combat bindings so this set is self-consistent.
# Separate output keeps the renderer benchmark asset set available unchanged.
set -euo pipefail
source "$(dirname "$0")/env.sh"
if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $0 /path/to/DarkSoulsRemastered [low]" >&2
    exit 2
fi
OUTPUT_ROOT="${ASSET_OUTPUT_ROOT:-$ROOT/assets/generated/gameplay}"
CACHE_ROOT="${ASSET_CACHE_ROOT:-$ROOT/build/convert-cache-gameplay}"
"$PYTHON" "$ROOT/tools/asset_converter/convert.py" --game-dir "$1" --quality "${2:-low}" \
    --object-collision --player knight --sound --characters c2232,c2500,c2550 --char-combat c2232 \
    --char-combat-variation c2550=25500 --char-combat-variation c2500=25000 \
    --char-anims-for c2550=0,200,201,202,203,500,701,702,703,2000,2004,2200,3009,3200,3210,3220,9910,13000,13001,13002,13003,13004,13005 \
    --char-anims-for c2232=0,200,201,202,203,500,602,603,604,605,701,2200,2250,3000,3001,3002,3003,3004,3005,3006,3007,3008,3010,3011,3012,3013,3014,3020,3021,3022,3023,9000,9060 \
    --char-anims 0,200,201,202,203,500,701,702,703,2000,2004,2200,3000,3001,3002,3003,3004,3005,3006,3007,3008,7000,7001,7110,9000,9005,9006,9008,9010,13000,13001,13002,13003,13004,13005,13006,23000,23001,10000,10200,10201,10202,10203,10500,10701,10702,10703,12000,12004,12200 \
    --out "$OUTPUT_ROOT" --cache "$CACHE_ROOT" --jobs 4
GAME_DIR="$(cd "$1" && pwd -P)"
(
    cd "$ROOT/tools/asset_converter"
    "$PYTHON" -m dsconv.lighting_converter --game-dir "$GAME_DIR" --map m18_01_00_00 \
        --out "$OUTPUT_ROOT/${2:-low}/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00"
    "$PYTHON" -m dsconv.water --game-dir "$GAME_DIR" --map m18_01_00_00 \
        --out "$OUTPUT_ROOT/${2:-low}/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00" \
        --tex3ds "$DEVKITPRO/tools/bin/tex3ds" --cache "$CACHE_ROOT/water"
    "$PYTHON" -m dsconv.cutscene_actor --game-dir "$GAME_DIR" --complete \
        --out "$OUTPUT_ROOT/${2:-low}/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00"
    "$PYTHON" -m dsconv.ai_scripts --game "$GAME_DIR" --out "$CACHE_ROOT/original-ai"
    "$PYTHON" -m dsconv.ai_profiles --game "$GAME_DIR" --out "$CACHE_ROOT/original-ai"
    mkdir -p "$OUTPUT_ROOT/${2:-low}/sdmc/3ds/DarkSouls3DS/ai"
    cp "$CACHE_ROOT/original-ai/original.dai" "$OUTPUT_ROOT/${2:-low}/sdmc/3ds/DarkSouls3DS/ai/original.dai"
    cp "$CACHE_ROOT/original-ai/original.aip" "$OUTPUT_ROOT/${2:-low}/sdmc/3ds/DarkSouls3DS/ai/original.aip"
)
