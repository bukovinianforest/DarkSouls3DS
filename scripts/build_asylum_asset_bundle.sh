#!/usr/bin/env bash
# Build a source-derived, content-addressed Undead Asylum bundle without reusing old outputs.
# Usage: scripts/build_asylum_asset_bundle.sh /path/to/DarkSoulsRemastered [bundle-parent]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd -P)"
source "$ROOT/scripts/env.sh"
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "usage: $0 /path/to/DarkSoulsRemastered [bundle-parent]" >&2
    exit 2
fi
GAME_DIR="$(cd "$1" && pwd -P)"
OUT_PARENT="${2:-$ROOT/out/asset-bundles}"
mkdir -p "$OUT_PARENT"
OUT_PARENT="$(cd "$OUT_PARENT" && pwd -P)"
if [ ! -f "$GAME_DIR/DarkSoulsRemastered.exe" ]; then
    echo "error: not a Dark Souls Remastered installation: $GAME_DIR" >&2
    exit 2
fi

STAGE="$(mktemp -d "$OUT_PARENT/.asylum-build.XXXXXX")"
cleanup() { rm -rf "$STAGE"; }
trap cleanup EXIT
GEN="$STAGE/generated"
ASSET_ROOT="$STAGE/publish/assets/DarkSouls3DS"
mkdir -p "$ASSET_ROOT/maps" "$ASSET_ROOT/dialogue" "$ASSET_ROOT/ui" "$ASSET_ROOT/ai" "$STAGE/publish/build-info"

# Fresh output and converter cache: no prior generated asset can satisfy this build.
ASSET_OUTPUT_ROOT="$GEN" ASSET_CACHE_ROOT="$STAGE/cache" \
    "$ROOT/scripts/convert_gameplay_assets.sh" "$GAME_DIR" low
MAP_SOURCE="$GEN/low/sdmc/3ds/DarkSouls3DS/maps/m18_01_00_00"
test -s "$MAP_SOURCE/scene.dsm"
test -s "$MAP_SOURCE/water.dsw"
test -s "$MAP_SOURCE/water_normal.t3x"
cp -a "$MAP_SOURCE" "$ASSET_ROOT/maps/m18_01_00_00"
# convert_gameplay_assets writes VM/profile packs beside maps/, not inside the map directory.
for name in original.dai original.aip; do
    test -s "$GEN/low/sdmc/3ds/DarkSouls3DS/ai/$name"
    cp "$GEN/low/sdmc/3ds/DarkSouls3DS/ai/$name" "$ASSET_ROOT/ai/$name"
done

# Runtime companions are derived again from the same local game installation and tracked datasets.
"$ROOT/scripts/convert_oscar_dialogue.sh" "$GAME_DIR" "$ASSET_ROOT/dialogue/oscar.odlg"
(
    cd "$ROOT/tools/asset_converter"
    "$PYTHON" -m dsconv.ui.ui_convert --game-dir "$GAME_DIR" \
        --out "$ASSET_ROOT/ui" --no-compare
    "$PYTHON" -m dsconv.ui.title_convert --game-dir "$GAME_DIR" --out "$ASSET_ROOT/ui/title"
)
# Host previews are evidence, not runtime assets.
rm "$ASSET_ROOT/ui/title/alpha.png" "$ASSET_ROOT/ui/title/logo.png"

cp "$GEN/low/reports/m18_01_00_00.report.json" "$STAGE/publish/build-info/map-conversion.report.json"
cp "$GEN/low/reports/m18_01_00_00.report.md" "$STAGE/publish/build-info/map-conversion.report.md"
cp "$ASSET_ROOT/ui/ui_original_report.json" "$STAGE/publish/build-info/ui-conversion.report.json"
rm -rf "$ASSET_ROOT/ui/preview"
rm "$ASSET_ROOT/ui/ui_original_report.json"

# Refuse to publish an internally inconsistent boss bundle. The runtime boss requires these
# source clips, and every converted boss PlaySound cue must resolve against the same sound bank.
PYTHONPATH="$ROOT/tools/asset_converter" "$PYTHON" - "$ASSET_ROOT/maps/m18_01_00_00" <<'PY'
import struct
import sys
from pathlib import Path

from dsconv import formats as F

map_root = Path(sys.argv[1])
boss_path = map_root / "chars" / "c2232" / "c2232.dsa"
player_path = map_root / "chars" / "c0000" / "c0000.dsa"
sound_path = map_root / "sounds.dsb"
corpse_path = map_root / "objs/o0500/o0500.dsa"
if not corpse_path.is_file():
    raise SystemExit("refusing incomplete bundle: starting key corpse o0500 is absent")
corpse = F.read_container(corpse_path.read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
corpse_instances = corpse.section("INST", F.CHAR_INSTANCE)
if len(corpse_instances) != 1 or corpse_instances[0][0].split(b"\0",1)[0] != b"o0500_0000" or corpse_instances[0][9] != 1811600 or \
        [a[0] for a in corpse.section("ANIM", F.CHAR_ANIM)] != [10]:
    raise SystemExit("refusing incomplete bundle: starting key corpse MSB instance/pose binding differs")
from dsconv.validate import validate_ambience_bytes
music_bytes = (map_root / "boss_music.dsb").read_bytes()
if validate_ambience_bytes(music_bytes)["errors"]:
    raise SystemExit("refusing bundle: boss music stream is invalid")
music = F.read_container(music_bytes, F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
streams = music.section("ASTR", F.AMBIENT_STREAM)
emitters = music.section("AEMT", F.AMBIENT_EMITTER)
if len(emitters) != 1 or emitters[0][0] != 180100001 or len(streams) != 2 or \
        [s[2] for s in streams] != [133662, 2778594] or streams[0][8:40] != streams[1][8:40]:
    raise SystemExit("refusing bundle: source boss music intro/loop binding differs")
player = F.read_container(player_path.read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
from dsconv.player import PLAYER_EQUIPMENT
from dsconv.cutscene_actor import HEADER as DCA_HEADER, ACTOR as DCA_ACTOR, BONE as DCA_BONE, REMO_OBJECT_ROOTS, validate_tracks
from dsconv.cutscene_camera import validate_camera_tracks
if validate_camera_tracks((map_root / 'cutscene_180101.dcc').read_bytes())['track_ids'] != [10,20,22,24,26,30,40,50,60]:
    raise SystemExit('refusing incomplete bundle: original nine camera tracks missing')
bits = {m[7] for m in player.section("MATL", F.MATERIAL)}
if not {bit+1 for _,_,bit in PLAYER_EQUIPMENT} <= bits:
    raise SystemExit("refusing incomplete bundle: player loot attachment display bits missing")
blades = {h[-1].split(b'\0',1)[0] for h in player.section('HITV', F.CHAR_HIT_VOLUME)}
if not {b'WP_A_0204',b'WP_A_0200',b'WP_A_0201'} <= blades:
    raise SystemExit('refusing incomplete bundle: source sword hit volumes missing')
for root in REMO_OBJECT_ROOTS:
    d = (map_root / f'cutscene_180101_{root}.dca').read_bytes()
    validate_tracks(d)
    h = DCA_HEADER.unpack_from(d)
    if h[1] != 2:
        raise SystemExit(f'{root}: object companion version differs')
    model = root.split('_',1)[0]
    cd = F.read_container((map_root / 'objs' / model / f'{model}.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    names = {b[-1].split(b'\0',1)[0] for b in cd.section('BONE',F.CHAR_BONE)}
    for i in range(h[4]):
        row = DCA_ACTOR.unpack_from(d,DCA_HEADER.size+i*DCA_ACTOR.size)
        expected = {'o0500_0000':1811600,'o8540_0001':1811101,'o8540_0002':1811102,
                    'o8540_0003':1811103,'o8549_0000':0xffffffff}
        if row[-2].split(b'\0',1)[0].decode() != root or row[1] != expected[root]:
            raise SystemExit(f'{root}: object root mismatch')
        for j in range(row[7]):
            name = DCA_BONE.unpack_from(d,row[9]+j*DCA_BONE.size)[0].split(b'\0',1)[0]
            if name not in names:
                raise SystemExit(f'{root}: source bone {name!r} absent from model')
player_clips = player.section("ANIM", F.CHAR_ANIM)
by_id = {row[0]: row for row in player_clips}
if not {7501, 7585, 7586, 7587} <= by_id.keys():
    raise SystemExit("refusing incomplete bundle: Knight soul/Estus clips 7501/7585/7586/7587 absent")
if 533300 not in by_id:
    raise SystemExit("refusing incomplete bundle: source Broadsword heavy a53_3300 absent")
heavy_player=by_id[533300]
if not any(e[0]==1 and abs(e[1]-18/30)<1e-5 and abs(e[2]-22/30)<1e-5 and
           struct.unpack_from('<3i',e[5])==(0,0,100)
           for e in player.section('EVNT',F.TAE_EVENT)[heavy_player[7]:heavy_player[7]+heavy_player[8]]):
    raise SystemExit("refusing incomplete bundle: source Broadsword heavy attack event differs")
consume_soul = by_id[7501]
if not any(e[0] == 65 and abs(e[1] - 57 / 30) < 1e-5 for e in
           player.section("EVNT", F.TAE_EVENT)[consume_soul[7]:consume_soul[7] + consume_soul[8]]):
    raise SystemExit("refusing incomplete bundle: clip 7501 has no source ConsumeCurrentGoods at frame 57")
drink = by_id[7586]
drink_events = player.section("EVNT", F.TAE_EVENT)[drink[7]:drink[7] + drink[8]]
if not any(e[0] == 65 and abs(e[1] - 8 / 30) < 1e-5 for e in drink_events):
    raise SystemExit("refusing incomplete bundle: clip 7586 has no source ConsumeCurrentGoods at frame 8")
if not {25, 26} <= {r[7] for r in player.section("MATL", F.MATERIAL)}:
    raise SystemExit("refusing incomplete bundle: Knight equipment visibility masks absent")
hollow = F.read_container((map_root / "chars/c2500/c2500.dsa").read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
hollow_clips = {row[0]: row for row in hollow.section("ANIM", F.CHAR_ANIM)}
hollow_events = hollow.section("EVNT", F.TAE_EVENT)
missing_hollow = sorted(set(range(3000, 3009)) - hollow_clips.keys())
if missing_hollow:
    raise SystemExit(f"refusing incomplete bundle: sword Hollow is missing source clips {missing_hollow}")
torch_required={10000,10200,10201,10202,10203,10500,10701,10702,10703,12000,12004,12200,*range(13000,13007)}
if torch_required-hollow_clips.keys():
    raise SystemExit("refusing incomplete bundle: torch offset locomotion/reaction/attack clips absent")
heavy=F.read_container((map_root / "chars/c2550/c2550.dsa").read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
heavy_clips={row[0] for row in heavy.section("ANIM",F.CHAR_ANIM)}
if not {0,200,201,202,203,500,701,702,703,2000,2004,2200,3200,3210,3220,*range(13000,13006)}<=heavy_clips:
    raise SystemExit("refusing incomplete bundle: supported c2550 source clip set absent")
if not heavy.section("ATK1",F.CHAR_ATTACK) or not heavy.section("BDV1",F.CHAR_HIT_VOLUME):
    raise SystemExit("refusing incomplete bundle: c2550 original attack/body bindings absent")
for clip in (23000, 23001):
    row = hollow_clips.get(clip)
    if row is None or not any(e[0] == 2 and abs(e[1] - 53 / 30) < 1e-5 and
                             struct.unpack_from("<3i", e[5]) == (30, 0, 300)
                             for e in hollow_events[row[7]:row[7] + row[8]]):
        raise SystemExit(f"refusing incomplete bundle: archer clip {clip} lacks original bullet event")
if 30 not in {r[0] for r in hollow.section("DMY1", F.CHAR_DUMMY)}:
    raise SystemExit("refusing incomplete bundle: archer dummy 30 absent")
if not any(r[0] == 300 and r[2:4] == (25000, 1) for r in hollow.section("ATK1", F.CHAR_ATTACK)):
    raise SystemExit("refusing incomplete bundle: archer BehaviorParam bullet binding absent")
fog_clip = next((i for i, row in enumerate(player_clips) if row[0] == 7410), None)
if fog_clip is None:
    raise SystemExit("refusing incomplete bundle: c0000 is missing EMEVD player clip 7410")
motion_index = player.section("RMIX", F.CHAR_ROOT_MOTION)
motion = player.section("RMOT", F.ROOT_MOTION_SAMPLE)
if fog_clip >= len(motion_index):
    raise SystemExit("refusing incomplete bundle: c0000 clip 7410 has no root-motion index")
motion_first, motion_count = motion_index[fog_clip]
if motion_count < 2 or motion_first + motion_count > len(motion):
    raise SystemExit("refusing incomplete bundle: c0000 clip 7410 has no usable root motion")
boss = F.read_container(boss_path.read_bytes(), F.CHAR_MAGIC, F.CHAR_VERSION)
clips = {row[0]: row for row in boss.section("ANIM", F.CHAR_ANIM)}
required = {0, 200, 201, 202, 203, 602, 603, 604, 605, 2200, 2250,
            3000, 3001, 3002, 3003, 3004, 3005, 3006, 3007, 3008,
            3010, 3011, 3012, 3013, 3014, 3023, 9000, 9060}
missing = sorted(required - clips.keys())
if missing:
    raise SystemExit(f"refusing incomplete bundle: c2232 is missing source clips {missing}")

events = boss.section("EVNT", F.TAE_EVENT)
sound_pairs = set()
for anim in clips.values():
    first, count = anim[7], anim[8]
    for event in events[first:first + count]:
        if event[0] == 128:
            sound_pairs.add(struct.unpack_from("<II", event[5]))
sound_occurrences = sum(1 for anim in clips.values()
                        for event in events[anim[7]:anim[7] + anim[8]] if event[0] == 128)
# The expanded model additionally converts run 500, step 701 and 3020..3022.
# Match the source counts checked by tests/gameplay_feedback/test_feedback.cpp;
# preserve the original core's 127 cues and validate the added clips independently.
added_counts = {500: 2, 701: 7, 3020: 1, 3021: 1, 3022: 1}
added_occurrences = 0
for clip, expected in added_counts.items():
    if clip not in clips:
        continue
    anim = clips[clip]
    actual = sum(e[0] == 128 for e in events[anim[7]:anim[7] + anim[8]])
    if actual != expected:
        raise SystemExit(f"refusing bundle: c2232 source clip {clip} PlaySound count {actual} != {expected}")
    added_occurrences += actual
if sound_occurrences - added_occurrences != 127:
    raise SystemExit("refusing bundle: original c2232 core must retain 127 PlaySound occurrences")
bank = F.read_container(sound_path.read_bytes(), F.SOUND_MAGIC, F.SOUND_VERSION)
available = {(row[0], row[3]) for row in bank.section("SEVT", F.SOUND_EVENT)}
unresolved = sorted(sound_pairs - available)
if unresolved:
    raise SystemExit(f"refusing bundle with {len(unresolved)} unresolved c2232 TAE sounds: {unresolved}")
print(f"bundle validation: c0000 clip 7410 root samples={motion_count}, c2232 clips={len(clips)} required={len(required)}, "
      f"TAE sounds={sound_occurrences} (core=127, added={added_occurrences}), {len(sound_pairs)} unique pairs resolved")
PY

SOURCE_REV="$(git -C "$ROOT" rev-parse HEAD)"
PYTHONPATH="$ROOT/tools/asset_converter" "$PYTHON" - "$ROOT" "$GAME_DIR" "$STAGE/publish" "$OUT_PARENT" "$SOURCE_REV" <<'PY'
import hashlib
import json
import os
import sys
from pathlib import Path

root, game, publish, parent = map(Path, sys.argv[1:5])
source_rev = sys.argv[5]
asset_root = publish / "assets" / "DarkSouls3DS"

def digest(path: Path, algorithm: str = "sha256") -> str:
    h = hashlib.new(algorithm)
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()

outputs = []
sha1_files = {}
for path in sorted(p for p in asset_root.rglob("*") if p.is_file()):
    rel = path.relative_to(asset_root).as_posix()
    sha1 = digest(path, "sha1")
    sha1_files[rel] = sha1
    outputs.append({"path": rel, "size": path.stat().st_size, "sha256": digest(path), "sha1": sha1})
dataset_sha1 = hashlib.sha1("".join(f"{name} {sha1_files[name]}\n" for name in sorted(sha1_files)).encode()).hexdigest()

source_paths = set()
def add_tree(path: Path, predicate=lambda p: True):
    if path.is_file():
        if predicate(path): source_paths.add(path)
    elif path.is_dir():
        source_paths.update(p for p in path.rglob("*") if p.is_file() and predicate(p))

add_tree(game / "map" / "m18")
for pattern in ("c0000*", "c2232*", "c2239*", "c2500*", "c2550*"):
    source_paths.update(p for p in (game / "chr").glob(pattern) if p.is_file())
add_tree(game / "parts" / "Common_Body.tpf")
add_tree(game / "facegen" / "FaceGen.fgbnd")
add_tree(game / "param" / "GameParam" / "GameParam.parambnd.dcx")
add_tree(game / "paramdef" / "paramdef.paramdefbnd.dcx")
add_tree(game / "map" / "MapStudio", lambda p: p.suffix == ".msb")
add_tree(game / "script", lambda p: p.name.endswith(".luabnd.dcx"))
add_tree(game / "sound", lambda p: p.suffix.lower() in (".fev", ".fsb"))
add_tree(game / "msg" / "ENGLISH")
add_tree(game / "menu")
add_tree(game / "font")
add_tree(game / "event" / "m18_01_00_00.emevd.dcx")
add_tree(root / "data" / "gameplay" / "asylum" / "oscar.json")
add_tree(root / "tools" / "asset_converter", lambda p: p.suffix in (".py", ".json"))
for rel in ("scripts/convert_gameplay_assets.sh", "scripts/convert_oscar_dialogue.sh",
            "scripts/build_asylum_asset_bundle.sh", "tools/asset_converter/dsconv/ui/ui_asset_manifest.json"):
    add_tree(root / rel)
exe = game / "DarkSoulsRemastered.exe"
add_tree(exe)
inputs = []
for path in sorted(source_paths):
    try:
        rel = path.relative_to(game).as_posix()
    except ValueError:
        rel = "project/" + path.relative_to(root).as_posix()
    inputs.append({"path": rel, "size": path.stat().st_size, "sha256": digest(path)})

manifest = {
    "format": "DarkSouls3DS source-derived Asylum bundle v1",
    "data_set_sha1": dataset_sha1,
    "version_directory": dataset_sha1[:16],
    "source_revision": source_rev,
    "source_game_dir": str(game),
    "quality": "low",
    "map": "m18_01_00_00",
    "conversion_inputs": {
        "argv": ["convert.py", "--map", "m18_01_00_00", "--target", "old3ds", "--quality", "low",
                 "--object-collision", "--player", "knight", "--sound", "--characters", "c2232,c2500,c2550",
                 "--char-combat-variation", "c2550=25500", "--char-anims-for", "c2550=0,200,201,202,203,500,701,702,703,2000,2004,2200,3009,3200,3210,3220,9910,13000,13001,13002,13003,13004,13005",
                 "--char-combat", "c2232", "--char-combat-variation", "c2500=25000",
                 "--char-anims-for", "c2232=0,200,201,202,203,602,603,604,605,2200,2250,3000,3001,3002,3003,3004,3005,3006,3007,3008,3010,3011,3012,3013,3014,3023,9000,9060",
                 "--char-anims", "0,200,201,202,203,500,701,702,703,2000,2004,2200,3000,3001,3002,3003,3004,3005,3006,3007,3008,7000,7001,7110,9000,13000,13001,13002,13003,13004,13005,13006,23000,23001,10000,10200,10201,10202,10203,10500,10701,10702,10703,12000,12004,12200"],
        "game_files": inputs,
        "runtime_progression": "asylum_source_tables.h and data/gameplay/asylum/*.json are compiled/source inputs; no runtime JSON sidecar",
    },
    "file_count": len(outputs),
    "total_bytes": sum(x["size"] for x in outputs),
    "files": outputs,
}
(publish / "manifest.json").write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8")
target = parent / f"asylum-{dataset_sha1[:16]}"
if target.exists():
    raise SystemExit(f"refusing to overwrite existing immutable bundle: {target}")
os.rename(publish, target)
print(f"bundle: {target}")
print(f"version: {dataset_sha1[:16]} (SHA-1 {dataset_sha1})")
print(f"files: {len(outputs)}, bytes: {manifest['total_bytes']}")
print(f"manifest: {target / 'manifest.json'}")
PY
