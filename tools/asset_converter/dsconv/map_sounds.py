"""Sounds of any map: what its people, enemies, objects, props and event script play, and its ambience.

    python -m dsconv.map_sounds --game-dir <DSR> --map m10_00_00_00 --map-dir <converted map> --player <chars/c0000>
    python -m dsconv.map_sounds --game-dir <DSR> --map m10_01_00_00 --map-dir <converted map> --add

`sounds.dsb` holds every sound of the player's clips (all weapon packs), of the map's characters and objects, of its
breakable props and of its event script. Such a bank is too large for the console's linear memory, so it carries
SOUND_BANK_STREAMED: the runtime keeps its tables and reads a sample when something plays it (engine/audio/
sample_cache.h). SOUND_SAMPLE_KEEP marks one variant of each of the player's own actions, which are read ahead.
`ambience.dsb` is the MSB's ambient regions and its places with a short loop, whose waves are in the bank
(dsconv.ambience). Runs after breakable_pack and map_encounters.
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path

from . import ambience as AM
from . import formats as F
from . import sound as SD
from . import story_scene
from .gamedir import map_file

# Sounds without an animation event: the bomb's burst and throw, weapon coatings, the Homeward Bone.
PLAYER_CUES = {(1, 5300), (5, 6900), (5, 193), (5, 195), (5, 7300), (5, 21200), (5, 64406450)}
KEEP_BYTES = 160 * 1024
VOICE = 7                               # the sound type of a spoken line in a scene: v<id>
PLAY_SOUND = (2010, 2)      # EMEVD: anchor entity, sound type, sound id


def projects(map_id: str, models) -> list[str]:
    """FEV projects in lookup order: the area's, its characters', the player's and the common one."""
    area = [f"fdlc_{map_id[:3]}"] if map_id.startswith("m12_01") else []
    own = [f"{p}_{m}" for m in sorted(models) for p in ("frpg", "fdlc")]
    # The project of the area's streams holds gates and lifts too (KB 226): asked last, the others keep what they had.
    streams = [f"{p}_s{map_id[:3]}" for p in (("fdlc", "frpg") if area else ("frpg",))]
    return area + [f"frpg_{map_id[:3]}"] + own + ["frpg_c0000", "frpg_main"] + (["fdlc_main"] if area else []) + streams


def armor_material(game: Path) -> int:
    """defenseMaterial of the player's first body armour, which its armour sounds add to their id."""
    from . import player as P
    from .gameparam import scan_gameparam
    tables, _ = scan_gameparam(game)
    rows = tables["EquipParamProtector"].rows
    return next(int(rows[a]["defenseMaterial"]) for a in P.resolve_equipment(tables, P.DEFAULT_PLAYER)[0]
                if rows[a]["equipModelCategory"] == 2)


def script_sounds(events: Path) -> set[tuple[int, int]]:
    """(type, id) of every sound the map's event script plays."""
    if not events.is_file():
        return set()
    from .gameplay.map_events import calls
    c = F.read_container(events.read_bytes(), F.EVENT_MAGIC, F.EVENT_VERSION)
    played = (struct.unpack_from("<2i", args, 4) for kind, args in calls(c) if kind == PLAY_SOUND)
    objects = c.section("OBJC", F.EVENT_OBJECT)
    broken = (int(objects[row[0]][1].rstrip(b"\0")[1:5]) for row in c.section("OBRK", F.EVENT_BREAKABLE, required=False))
    return {(kind, sound) for kind, sound in played if kind >= 0 and sound > 0} | {(3, m * 100000) for m in broken}


def player_cues(player: Path) -> tuple[set, set]:
    """(sounds of the player's basic clips, every sound of the player: its clips and all its packs)."""
    own = SD.tae_sounds_of((player / "c0000.dsa").read_bytes())
    return own, PLAYER_CUES.union(*(SD.tae_sounds_of(p.read_bytes()) for p in sorted(player.glob("*.dsa"))))


def cues(map_dir: Path, player: Path) -> tuple[set, set, set]:
    """(sounds of the player's basic clips, every sound, character models)."""
    own, every = player_cues(player)
    for path in sorted([*map_dir.glob("chars/*/*.dsa"), *map_dir.glob("objs/*/*.dsa")]):
        every |= SD.tae_sounds_of(path.read_bytes())
    props = map_dir / "breakables.dbk"
    if props.is_file():
        data = props.read_bytes()
        rows = F.BREAKABLE_HEADER.unpack_from(data)[3]
        rows = (F.BREAKABLE_RECORD.unpack_from(data, F.BREAKABLE_HEADER.size + i * F.BREAKABLE_RECORD.size) for i in range(rows))
        every |= {(3, r[4]) for r in rows if r[4]}
    every |= script_sounds(map_dir / "events.dsq")
    models = {p.name for p in (map_dir / "chars").glob("*") if p.is_dir()} - {"c0000"}
    return own, every, models


def build(game: Path, map_id: str, map_dir: Path, player: Path, cache: Path | None = None) -> dict:
    from soulstruct.darksouls1r.maps import MSB

    from .validate import validate_ambience_bytes, validate_sound_bytes
    own, every, models = cues(map_dir, player)
    msb = MSB.from_path(game / map_file(map_id))
    area = map_id[:3]
    fevs = [f"frpg_{area}", f"frpg_s{area}", "frpg_main"]
    if map_id.startswith("m12_01"):
        fevs = ["fdlc_m12", "fdlc_sm12", *fevs, "fdlc_main"]
    ambience = map_dir / "ambience.dsb.new"
    places = AM.build_ambience(msb, game / "sound", fevs, ambience, cache, scripted=True)
    every |= {(AM.TYPE_PLACE, sound) for sound in places["place_sounds"]} | story_scene.scene_sounds(game, map_id)
    triangles = F.read_collision((map_dir / "collision.dsc").read_bytes()).section("CTRI", F.COLL_TRIANGLE)
    floors = {SD.floor_material(t[4]) for t in triangles} or {1}
    out = map_dir / "sounds.dsb.new"
    report = SD.build_sound_bank(game / "sound", projects(map_id, models) + story_scene.sound_projects(game, map_id), every, floors, armor_material(game), out,
                                 cache, SD.LONG_SECONDS, streamed=True, keep={c for c in own if c[0] != SD.TYPE_FLOOR},
                                 keep_bytes=KEEP_BYTES,
                                 explicit_names={c: f"v{c[1]:09d}" for c in every if c[0] == VOICE})
    report["ambience"] = places
    errors = validate_sound_bytes(out.read_bytes())["errors"] + validate_ambience_bytes(ambience.read_bytes())["errors"]
    if errors:
        raise ValueError(f"{map_id}: {errors[:5]}")
    for path in (out, ambience):
        path.replace(path.with_suffix(""))
    return dict(report, map=map_id, cues=len(every), characters=len(models), floors=sorted(floors))


def add_script_sounds(game: Path, map_id: str, map_dir: Path, cache: Path | None = None) -> dict:
    """`--add`: a map with a hand-written module keeps its bank and gets what its event script plays besides."""
    path, extra = map_dir / "sounds.dsb", map_dir / "sounds.dsb.new"
    played = script_sounds(map_dir / "events.dsq")
    report = SD.build_sound_bank(game / "sound", projects(map_id, ()), played, set(), armor_material(game), extra, cache)
    bank, added = SD.add_missing_bank_events(path.read_bytes(), extra.read_bytes())
    extra.write_bytes(bank)
    extra.replace(path)
    return dict(map=map_id, script=len(played), added=added["added_keys"], missing=report["missing"], bytes=len(bank))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--map-dir", type=Path, required=True)
    ap.add_argument("--player", type=Path, help="folder with c0000.dsa and the weapon packs (default: the map's own)")
    ap.add_argument("--cache", type=Path)
    ap.add_argument("--report", type=Path)
    ap.add_argument("--add", action="store_true", help="only add to a finished bank what the event script plays")
    a = ap.parse_args(argv)
    if a.add:
        print(json.dumps(add_script_sounds(a.game_dir, a.map, a.map_dir, a.cache)))
        return 0
    r = build(a.game_dir, a.map, a.map_dir, a.player or a.map_dir / "chars" / "c0000", a.cache)
    if a.report:
        a.report.write_text(json.dumps(r, indent=1))
    print(json.dumps({k: r[k] for k in ("map", "events", "samples", "adpcm_bytes", "missing_count", "kept_bytes")}
                     | {"ambience": {k: r["ambience"][k] for k in ("emitters", "streams", "data_bytes", "places", "missing")}}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
